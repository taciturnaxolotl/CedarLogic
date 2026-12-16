// Circuit-driving helpers shared by the behavioral test files.
#pragma once

#include "logic_circuit.h"
#include "XMLParser.h"
#include <fstream>
#include <map>
#include <string>
#include <vector>

// Step the circuit forward n times, discarding the changed-wire set.
inline void stepN(Circuit &c, int n) {
	for (int i = 0; i < n; i++) {
		ID_SET<IDType> changed;
		c.step(&changed);
	}
}

// Create a 1-bit DRIVER gate outputting `value` (0/1) and return its gate ID.
// Mirrors makeDriver() in the wasm harness.
inline IDType makeDriver(Circuit &c, int value) {
	IDType drv = c.newGate("DRIVER");
	c.setGateParameter(drv, "OUTPUT_BITS", "1");
	c.setGateParameter(drv, "OUTPUT_NUM", std::to_string(value));
	return drv;
}

// Pulse a DRIVER-driven clock line 0->1->0, settling `settle` steps per phase,
// so an edge-triggered gate sees exactly one deterministic rising edge.
inline void pulseClock(Circuit &c, IDType clockDriver, int settle = 3) {
	c.setGateParameter(clockDriver, "OUTPUT_NUM", "1"); stepN(c, settle);
	c.setGateParameter(clockDriver, "OUTPUT_NUM", "0"); stepN(c, settle);
}

// A pin of a library gate, with the hotspot params the GUI sends the core for it.
struct LibraryPin {
	std::string name, enableInput;
	bool input = false, inverted = false;
};

// One <gate> of the shipped library: its logic params and its dialog ranges, keyed by param name, and its pins.
struct LibraryGate {
	std::string name, logicType;
	std::map<std::string, std::string> logicParams, dialogRanges;
	std::vector<LibraryPin> pins;
};

inline std::string trimmed(const std::string &s) {
	size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// Walks the children of the tag just opened, handing each (tag, value) to visit before its own children.
template <class Visit>
void walkXml(XMLParser &xml, Visit &&visit) {
	for (std::string tag = xml.readTag(); !tag.empty(); tag = xml.readTag()) {
		visit(tag, trimmed(xml.readTagValue(tag)));
		walkXml(xml, visit);
		xml.readCloseTag();
	}
}

// Read the gate library through the same XMLParser the GUI loads it with.
inline std::vector<LibraryGate> readGateLibrary(const char *path) {
	std::ifstream in(path);
	XMLParser xml(&in);
	std::vector<LibraryGate> gates;
	std::string varname;
	walkXml(xml, [&](const std::string &tag, const std::string &value) {
		if (tag == "gate") {
			gates.emplace_back();
			varname.clear();
		}
		if (gates.empty()) return;
		LibraryGate &g = gates.back();
		if (tag == "name" && g.name.empty()) g.name = value;
		else if (tag == "input" || tag == "output") {
			g.pins.emplace_back();
			g.pins.back().input = tag == "input";
		}
		else if (tag == "name" && !g.pins.empty() && g.pins.back().name.empty()) g.pins.back().name = value;
		else if (tag == "inverted" && !g.pins.empty()) g.pins.back().inverted = value == "true";
		else if (tag == "enable_input" && !g.pins.empty()) g.pins.back().enableInput = value;
		else if (tag == "logic_type") g.logicType = value;
		else if (tag == "logic_param") g.logicParams[value.substr(0, value.find(' '))] = trimmed(value.substr(value.find(' ') + 1));
		else if (tag == "varname") varname = value.compare(0, 6, "LOGIC ") == 0 ? value.substr(6) : std::string();
		else if (tag == "range" && !varname.empty()) g.dialogRanges[varname] = value;
	});
	return gates;
}
