// Replays the real circuits in format/tests/fixtures through the engine, built
// the way the GUI loads a file (CircuitParse::applyCircuitFile), and compares
// every wire's state at every step with a checked-in golden trace.
//
// The run plays a fixed schedule on the circuit's own inputs (see Stimulus), so
// sequential logic moves rather than just settling.
//
// The goldens are logic/tests/goldens/<fixture>.trace: one line per wire, its id
// then its states over the run as runs of state*count (0, 1, Z = HI_Z,
// C = CONFLICT, U = UNKNOWN), e.g. "17 Z*1 0*24 1*375". A change in simulated
// behaviour shows up as a diff of the affected wires' lines.
// After an intended change, regenerate them and review the diff:
//
//     CEDARLOGIC_UPDATE_GOLDENS=1 ./test_logic -tc="real circuits*"
#include <doctest/doctest.h>

#include "logic_circuit.h"
#include "migrate.hpp"
#include "test_helpers.h"
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

const int kReplaySteps = 400;

// What a student would do to the circuit, fixed so the trace is repeatable: from
// step 22 the toggle switches (in file order) count in Gray code, one switch
// flipping every 10 steps (400 steps reach the low six switches), off the
// beat of the library clocks (half cycle 5) so a synchronous control waits; from
// step 20, every 25 steps every pulse button fires and every hex keypad advances.
struct Stimulus {
	std::vector<IDType> toggles, pulses, keypads;
	std::map<IDType, int> value;

	void add(const std::string &libName, IDType gate) {
		if (libName == "AA_TOGGLE") toggles.push_back(gate);
		else if (libName == "CC_PULSE") pulses.push_back(gate);
		else if (libName == "DD_KEYPAD_HEX") keypads.push_back(gate);
	}
	void apply(Circuit &c, int step) {
		if (step >= 22 && (step - 22) % 10 == 0) {
			const unsigned n = (step - 22) / 10 + 1, g = n ^ (n >> 1);
			for (size_t i = 0; i < toggles.size(); i++)
				c.setGateParameter(toggles[i], "OUTPUT_NUM", std::to_string(i < 32 ? (g >> i) & 1u : 0u));
		}
		if (step >= 20 && (step - 20) % 25 == 0) {
			for (IDType p : pulses) c.setGateParameter(p, "PULSE", "1");
			for (IDType k : keypads) c.setGateParameter(k, "OUTPUT_NUM", std::to_string(value[k] = (value[k] + 1) % 16));
		}
	}
};

std::string slurp(const std::string &path) {
	std::ifstream in(path, std::ios::binary);
	std::ostringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

// Every wire's states over the run, keyed by wire id.
using Trace = std::map<IDType, std::string>;

// Build `cf` into a fresh core as the GUI would, then step it and record every wire.
Trace replay(const cl::CircuitFile &cf, const std::map<std::string, LibraryGate> &library) {
	Circuit c;
	std::set<IDType> wires;
	Stimulus stimulus;
	for (const cl::Page &page : cf.pages) {
		// A pin carries one wire; the first wire on a page to claim it wins.
		std::map<std::string, std::vector<std::pair<std::string, std::vector<IDType>>>> pinsByGate;
		std::set<std::pair<std::string, std::string>> claimed;
		for (const cl::WireInstance &w : page.wires) {
			std::vector<IDType> ids;
			for (const std::string &id : w.ids) ids.push_back(std::strtoull(id.c_str(), nullptr, 10));
			std::set<std::pair<std::string, std::string>> mine;
			for (const cl::WireSegment &s : w.segments) {
				for (const cl::WireConn &conn : s.connects) {
					std::pair<std::string, std::string> pin(conn.gateUuid, conn.pin);
					if (mine.count(pin) || !claimed.insert(pin).second) continue;
					mine.insert(pin);
					pinsByGate[conn.gateUuid].push_back(std::make_pair(conn.pin, ids));
				}
			}
		}

		for (const cl::GateInstance &g : page.gates) {
			auto lib = library.find(g.libName);
			if (lib == library.end() || lib->second.logicType.empty()) continue;
			IDType id = std::strtoull(g.uuid.c_str(), nullptr, 10);
			if (c.newGate(lib->second.logicType, id) != id) continue;
			stimulus.add(g.libName, id);
			for (const auto &p : lib->second.logicParams) c.setGateParameter(id, p.first, p.second);
			for (const cl::Param &p : g.params) if (!p.gui) c.setGateParameter(id, p.name, p.value);
			for (const LibraryPin &pin : lib->second.pins) {
				if (pin.input && pin.inverted) c.setGateInputParameter(id, pin.name, "INVERTED", "TRUE");
				if (!pin.input && pin.inverted) c.setGateOutputParameter(id, pin.name, "INVERTED", "TRUE");
				if (!pin.input && !pin.enableInput.empty()) c.setGateOutputParameter(id, pin.name, "E_INPUT", pin.enableInput);
			}
			for (const auto &conn : pinsByGate[g.uuid]) {
				const LibraryPin *pin = nullptr;
				for (const LibraryPin &p : lib->second.pins) if (p.name == conn.first) pin = &p;
				if (pin == nullptr) continue;
				const std::vector<IDType> &ids = conn.second;
				REQUIRE_MESSAGE(ids.size() == 1, "bus wire on gate " << g.uuid << " pin " << pin->name
				                << ": bus wiring (line i on pin_i) is not modelled by this replay yet");
				if (pin->input) c.connectGateInput(id, pin->name, ids[0]);
				else c.connectGateOutput(id, pin->name, ids[0]);
				wires.insert(ids[0]);
			}
		}
	}

	Trace trace;
	for (int step = 0; step < kReplaySteps; step++) {
		stimulus.apply(c, step);
		stepN(c, 1);
		for (IDType w : wires) trace[w] += "01ZCU"[c.getWireState(w)];
	}
	return trace;
}

// "0001111" -> "0*3 1*4"
std::string runs(const std::string &states) {
	std::ostringstream out;
	for (size_t i = 0; i < states.size();) {
		size_t j = states.find_first_not_of(states[i], i);
		if (j == std::string::npos) j = states.size();
		out << (i ? " " : "") << states[i] << '*' << (j - i);
		i = j;
	}
	return out.str();
}

std::string format(const Trace &trace) {
	std::ostringstream out;
	for (const auto &w : trace) out << w.first << ' ' << runs(w.second) << '\n';
	return out.str();
}

Trace parse(const std::string &text) {
	Trace trace;
	std::istringstream lines(text);
	std::string line;
	while (std::getline(lines, line)) {
		std::istringstream in(line);
		IDType id;
		if (!(in >> id)) continue;
		std::string run, &states = trace[id];
		while (in >> run) states.append(std::stoul(run.substr(2)), run[0]);
	}
	return trace;
}

} // namespace

TEST_CASE("real circuits replay to their golden wire traces") {
	std::map<std::string, LibraryGate> library;
	for (const LibraryGate &g : readGateLibrary(GATEDEFS_PATH)) library[g.name] = g;
	const bool update = std::getenv("CEDARLOGIC_UPDATE_GOLDENS") != nullptr;

	for (const std::string name : { "Broadcast.cdl", "Lab5.cdl", "Routing Backwards.cdl", "jmSGTZM.cdl", "lab6.cdl" }) {
		CAPTURE(name);
		std::string text = slurp(std::string(FIXTURES_DIR) + "/" + name);
		REQUIRE(!text.empty());
		Trace actual = replay(cl::loadCircuit(text).file, library);
		REQUIRE(!actual.empty());
		const std::string goldenPath = std::string(GOLDENS_DIR) + "/" + name + ".trace";
		if (update) {
			std::ofstream(goldenPath, std::ios::binary) << format(actual);
			MESSAGE("wrote " << goldenPath);
			continue;
		}

		std::string golden = slurp(goldenPath);
		REQUIRE_MESSAGE(!golden.empty(), "missing golden " << goldenPath << "; set CEDARLOGIC_UPDATE_GOLDENS=1");
		Trace expected = parse(golden);
		int shown = 0, differing = 0;
		std::set<IDType> ids;
		for (const auto &w : expected) ids.insert(w.first);
		for (const auto &w : actual) ids.insert(w.first);
		for (IDType id : ids) {
			std::string want = expected.count(id) ? expected[id] : "(no wire)";
			std::string got = actual.count(id) ? actual[id] : "(no wire)";
			if (want == got) continue;
			differing++;
			if (shown++ < 10) MESSAGE("wire " << id << "\n  expected " << runs(want) << "\n  actual   " << runs(got));
		}
		CHECK_MESSAGE(differing == 0, differing << " of " << ids.size() << " wires differ from " << goldenPath);
	}
}
