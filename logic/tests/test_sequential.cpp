// Behavioral tests for the edge-triggered gates (REGISTER, JKFF).
#include <doctest/doctest.h>

#include "logic_circuit.h"
#include "logic_values.h"
#include "test_helpers.h"
#include <map>
#include <string>

namespace {

// A gate under test with each named input on its own DRIVER.
struct Bench {
	Circuit c;
	IDType gate;
	std::map<std::string, IDType> drivers;

	explicit Bench(const std::string &type) : gate(c.newGate(type)) {}
	IDType drive(const std::string &pin, int v) {
		IDType d = makeDriver(c, v), w = c.newWire();
		c.connectGateOutput(d, "OUT_0", w);
		c.connectGateInput(gate, pin, w);
		return drivers[pin] = d;
	}
	void set(const std::string &pin, int v) {
		c.setGateParameter(drivers[pin], "OUTPUT_NUM", std::to_string(v));
		stepN(c, 3);
	}
	void param(const std::string &name, const std::string &value) {
		c.setGateParameter(gate, name, value);
		stepN(c, 3);
	}
	void pulses(int n) { for (int i = 0; i < n; i++) pulseClock(c, drivers["clock"]); }
	IDType output(const std::string &pin) {
		IDType w = c.newWire();
		c.connectGateOutput(gate, pin, w);
		return w;
	}
};

// A REGISTER with every control pin driven low, the clock enabled, and IN on
// one multi-bit DRIVER; count_up and shift_left float, so it counts up and shifts left.
struct Register : Bench {
	unsigned bits;
	std::vector<IDType> outs;
	IDType carry;

	// `preset` is set before the first step, as a saved register is on file open.
	explicit Register(unsigned bits = 4, unsigned long preset = 0) : Bench("REGISTER"), bits(bits) {
		c.setGateParameter(gate, "INPUT_BITS", std::to_string(bits));
		c.setGateParameter(gate, "MAX_COUNT", std::to_string((1UL << bits) - 1));
		c.setGateParameter(gate, "CURRENT_VALUE", std::to_string(preset));
		for (const char *pin : { "clear", "set", "load", "count_enable", "shift_enable", "clock" }) drive(pin, 0);
		drive("clock_enable", 1);
		IDType in = drivers["IN"] = c.newGate("DRIVER");
		c.setGateParameter(in, "OUTPUT_BITS", std::to_string(bits));
		for (unsigned i = 0; i < bits; i++) {
			IDType w = c.newWire();
			c.connectGateOutput(in, "OUT_" + std::to_string(i), w);
			c.connectGateInput(gate, "IN_" + std::to_string(i), w);
			outs.push_back(output("OUT_" + std::to_string(i)));
		}
		carry = output("carry_out");
		stepN(c, 3);
	}
	// The value on the output pins.
	unsigned long out() {
		unsigned long v = 0;
		for (unsigned i = 0; i < bits; i++) if (c.getWireState(outs[i]) == ONE) v |= 1UL << i;
		return v;
	}
	std::string value() { return c.getGateParameter(gate, "CURRENT_VALUE"); }
	void load(int v) {
		set("IN", v); set("load", 1); pulses(1); set("load", 0);
	}
};

// A JKFF with J, K, set, clear and clock all driven low.
struct JK : Bench {
	IDType q;
	JK() : Bench("JKFF") {
		for (const char *pin : { "J", "K", "set", "clear", "clock" }) drive(pin, 0);
		q = output("Q");
		stepN(c, 3);
	}
	StateType Q() { return c.getWireState(q); }
};

} // namespace

TEST_CASE("REGISTER loads its input bus on a clock edge") {
	Register r;
	r.set("IN", 5);
	r.set("load", 1);
	CHECK(r.out() == 0);
	r.pulses(1);
	CHECK(r.out() == 5);
}

TEST_CASE("REGISTER counts up on clock edges when count_enable is high") {
	Register r;
	r.set("count_enable", 1);
	REQUIRE(r.out() == 0);
	r.pulses(1); CHECK(r.out() == 1);
	r.pulses(1); CHECK(r.out() == 2);
	r.pulses(1); CHECK(r.out() == 3);
}

TEST_CASE("REGISTER shifts its value right on a clock edge") {
	// shift_left driven low selects a right shift; carry_in low shifts in zeros.
	Register r;
	r.load(4);
	r.drive("shift_left", 0);
	r.drive("carry_in", 0);
	r.set("shift_enable", 1);
	REQUIRE(r.out() == 4);
	r.pulses(1); CHECK(r.out() == 2);
	r.pulses(1); CHECK(r.out() == 1);
	r.pulses(1); CHECK(r.out() == 0);
}

TEST_CASE("REGISTER synchronous clear zeroes the value on a clock edge") {
	// clear defaults to synchronous, so the value survives until the next rising edge.
	Register r(4, 5);
	REQUIRE(r.out() == 5);
	r.set("clear", 1);
	REQUIRE(r.out() == 5);
	r.pulses(1);
	CHECK(r.out() == 0);
}

TEST_CASE("A REGISTER wired as a D flip-flop presets and resets asynchronously") {
	// The library's D flip-flops (AE_DFF_LOW and friends) are a 1-bit REGISTER
	// with these params and only these pins wired; clock_enable and the rest float.
	// SYNC_LOAD stays true -- D is captured on the edge -- while set and clear are
	// asynchronous, and the two settings must not be read off each other: folding
	// them together is what made preset/reset wait for a clock edge once (issue #34).
	Bench ff("REGISTER");
	ff.c.setGateParameter(ff.gate, "INPUT_BITS", "1");
	ff.c.setGateParameter(ff.gate, "NO_HOLD", "true");
	ff.c.setGateParameter(ff.gate, "SYNC_LOAD", "true");
	ff.c.setGateParameter(ff.gate, "SYNC_SET", "false");
	ff.c.setGateParameter(ff.gate, "SYNC_CLEAR", "false");
	for (const char *pin : { "IN_0", "clock", "set", "clear" }) ff.drive(pin, 0);
	IDType q = ff.output("OUT_0");
	stepN(ff.c, 3);
	REQUIRE(ff.c.getWireState(q) == ZERO);

	// Preset with the clock parked low: Q goes high with no edge in sight.
	ff.set("set", 1);
	CHECK(ff.c.getWireState(q) == ONE);
	ff.set("set", 0);
	CHECK(ff.c.getWireState(q) == ONE); // releasing preset leaves Q where it was

	// Reset, likewise with no clock edge.
	ff.set("clear", 1);
	CHECK(ff.c.getWireState(q) == ZERO);
	ff.set("clear", 0);

	// D is still synchronous: it only reaches Q on the rising edge.
	ff.set("IN_0", 1);
	CHECK(ff.c.getWireState(q) == ZERO);
	ff.pulses(1);
	CHECK(ff.c.getWireState(q) == ONE);
}

// A CLOCK has a rising edge once per period, so a counter on it gains exactly one per period.
TEST_CASE("a CLOCK gate drives a counter one count per period") {
	Bench r("REGISTER");
	r.c.setGateParameter(r.gate, "INPUT_BITS", "8");
	r.c.setGateParameter(r.gate, "MAX_COUNT", "255");
	r.drive("count_enable", 1);
	IDType clk = r.c.newGate("CLOCK"), w = r.c.newWire();
	r.c.setGateParameter(clk, "HALF_CYCLE", "3");
	r.c.connectGateOutput(clk, "CLK", w);
	r.c.connectGateInput(r.gate, "clock", w);
	stepN(r.c, 10);
	unsigned long before = std::stoul(r.c.getGateParameter(r.gate, "CURRENT_VALUE"));
	CHECK(before > 0);
	stepN(r.c, 5 * 6);
	CHECK(std::stoul(r.c.getGateParameter(r.gate, "CURRENT_VALUE")) == before + 5);
}

TEST_CASE("re-sending INPUT_BITS to a wired register keeps its outputs") {
	// REGISTER declares its output bus from INPUT_BITS, so a resend used to
	// forget the output wire and the last value sent on it.
	Register r(1);
	r.param("NO_HOLD", "true");
	r.set("IN", 1);
	r.pulses(1);
	REQUIRE(r.out() == 1);

	r.param("INPUT_BITS", "1");
	r.set("IN", 0);
	r.pulses(1);
	CHECK(r.out() == 0);
}

// A circuit loads as one batch: gate, clock driver, wires, all before the
// first step. The flip-flop is then first run while its clock wire is still
// floating, and the driver's level lands a moment later. That arrival used to
// count as a rising edge, so a saved counter advanced by one every time the
// file was opened with its clock toggle left on.
TEST_CASE("a clock already high at load is not an edge") {
	Circuit c;
	IDType reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "4");
	c.setGateParameter(reg, "MAX_COUNT", "15");
	c.setGateParameter(reg, "CURRENT_VALUE", "5");
	IDType clk = makeDriver(c, 1), en = makeDriver(c, 1);
	IDType wClk = c.newWire(), wEn = c.newWire();
	c.connectGateOutput(clk, "OUT_0", wClk);
	c.connectGateOutput(en, "OUT_0", wEn);
	c.connectGateInput(reg, "clock", wClk);
	c.connectGateInput(reg, "count_enable", wEn);
	stepN(c, 5);
	CHECK(c.getGateParameter(reg, "CURRENT_VALUE") == "5");

	// The clock is still high, so the first pulse only brings it low; the
	// second is the first real edge.
	pulseClock(c, clk);
	CHECK(c.getGateParameter(reg, "CURRENT_VALUE") == "5");
	pulseClock(c, clk);
	CHECK(c.getGateParameter(reg, "CURRENT_VALUE") == "6");
}

TEST_CASE("a register tells the GUI when it latched an unknown value") {
	// The pins still come out ZERO, so a state machine does not drown in
	// unknowns, but the flag the GUI uses to draw the digits blue must be set.
	Circuit c;
	IDType reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "1");
	c.setGateParameter(reg, "NO_HOLD", "true");
	c.setGateParameter(reg, "SYNC_LOAD", "true");
	IDType clk = makeDriver(c, 0);
	IDType wD = c.newWire(), wClk = c.newWire(), wQ = c.newWire();   // wD has no driver
	c.connectGateOutput(clk, "OUT_0", wClk);
	c.connectGateInput(reg, "IN_0", wD);
	c.connectGateInput(reg, "clock", wClk);
	c.connectGateOutput(reg, "OUT_0", wQ);
	stepN(c, 3);
	c.clearParamUpdateList();
	pulseClock(c, clk);

	CHECK(c.getWireState(wQ) == ZERO);
	CHECK(c.getGateParameter(reg, "UNKNOWN_OUTPUTS") == "true");
	bool told = false;
	for (const changedParam &p : c.getParamUpdateList()) {
		if (p.gateID == reg && p.paramName == "UNKNOWN_OUTPUTS") told = true;
	}
	CHECK(told);
}

// MAX_COUNT is free text; at ULONG_MAX, maxCount + 1 wrapped to zero and the
// up-count divided by it (SIGFPE on x86).
TEST_CASE("REGISTER counts up with MAX_COUNT at ULONG_MAX") {
	Register r;
	r.param("MAX_COUNT", "18446744073709551615");
	r.set("count_enable", 1);
	r.pulses(3);
	CHECK(r.value() == "3");
}

// A CURRENT_VALUE wider than the register kept its high bits, and a right
// shift then brought them into view.
TEST_CASE("REGISTER drops CURRENT_VALUE bits beyond its width") {
	SUBCASE("value wider than the register") {
		Register r;
		r.param("CURRENT_VALUE", "255");
		CHECK(r.value() == "15");
		r.drive("shift_left", 0);
		r.set("shift_enable", 1);
		r.pulses(1);
		CHECK(r.out() == 7);
	}
	SUBCASE("value sent before INPUT_BITS, as saved files order them") {
		Bench r("REGISTER");
		r.c.setGateParameter(r.gate, "CURRENT_VALUE", "11");
		r.c.setGateParameter(r.gate, "INPUT_BITS", "4");
		IDType bit3 = r.output("OUT_3");
		stepN(r.c, 3);
		CHECK(r.c.getGateParameter(r.gate, "CURRENT_VALUE") == "11");
		CHECK(r.c.getWireState(bit3) == ONE);
	}
	SUBCASE("INPUT_BITS shrunk under a held value") {
		Register r(8, 200);
		REQUIRE(r.value() == "200");
		r.param("INPUT_BITS", "4");
		r.drive("shift_left", 0);
		r.set("shift_enable", 1);
		r.pulses(1);
		CHECK(r.value() == "4");
	}
}

// The new value was stored, but only a capture re-drove the pins.
TEST_CASE("REGISTER re-drives its pins when CURRENT_VALUE is edited") {
	Register r;
	r.load(3);
	REQUIRE(r.out() == 3);
	r.param("CURRENT_VALUE", "9");
	CHECK(r.out() == 9);
}

TEST_CASE("REGISTER reports CURRENT_VALUE masked to its width at once") {
	Bench r("REGISTER");
	r.c.setGateParameter(r.gate, "INPUT_BITS", "4");
	r.c.setGateParameter(r.gate, "CURRENT_VALUE", "255");
	CHECK(r.c.getGateParameter(r.gate, "CURRENT_VALUE") == "15");
}

// The first run re-drove the stored value, which holds no unknowns, and that
// cleared a saved UNKNOWN_OUTPUTS, so a reloaded register lost its blue digits.
TEST_CASE("a loaded UNKNOWN_OUTPUTS survives until a real capture") {
	Bench r("REGISTER");
	r.c.setGateParameter(r.gate, "INPUT_BITS", "1");
	r.c.setGateParameter(r.gate, "NO_HOLD", "true");
	r.c.setGateParameter(r.gate, "CURRENT_VALUE", "0");
	r.c.setGateParameter(r.gate, "UNKNOWN_OUTPUTS", "true");
	r.drive("IN_0", 1);
	r.drive("clock", 0);
	stepN(r.c, 3);
	CHECK(r.c.getGateParameter(r.gate, "UNKNOWN_OUTPUTS") == "true");
	r.pulses(1);
	CHECK(r.c.getGateParameter(r.gate, "UNKNOWN_OUTPUTS") == "false");
}

// A gate is only evaluated when an input changes or a param asks for it, so one
// wired on its outputs alone, with only width params, never ran: its wires sat at HI_Z.
TEST_CASE("a new gate wired only on its outputs drives them") {
	SUBCASE("REGISTER") {
		Bench r("REGISTER");
		r.c.setGateParameter(r.gate, "INPUT_BITS", "2");
		IDType o0 = r.output("OUT_0"), inv0 = r.output("OUTINV_0");
		stepN(r.c, 3);
		CHECK(r.c.getWireState(o0) == ZERO);
		CHECK(r.c.getWireState(inv0) == ONE);
	}
	SUBCASE("JKFF") {
		Bench ff("JKFF");
		IDType q = ff.output("Q"), nq = ff.output("nQ");
		stepN(ff.c, 3);
		CHECK(ff.c.getWireState(q) == ZERO);
		CHECK(ff.c.getWireState(nq) == ONE);
	}
	SUBCASE("RAM") {
		Bench ram("RAM");
		ram.c.setGateParameter(ram.gate, "ADDRESS_BITS", "1");
		ram.c.setGateParameter(ram.gate, "DATA_BITS", "2");
		IDType d0 = ram.output("DATA_OUT_0"), d1 = ram.output("DATA_OUT_1");
		stepN(ram.c, 3);
		CHECK(ram.c.getWireState(d0) == ZERO);
		CHECK(ram.c.getWireState(d1) == ZERO);
	}
}

// Polled gates already run every step; queuing a new one for its first
// evaluation too ran it twice in step one, flipping a CLOCK's phase and
// shortening a PULSE.
TEST_CASE("a new polled gate runs once on its first step") {
	Circuit c;
	auto trace = [&](IDType w) {
		std::string seen;
		for (int i = 0; i < 6; i++) {
			stepN(c, 1);
			seen += c.getWireState(w) == ONE ? '1' : '0';
		}
		return seen;
	};
	SUBCASE("CLOCK") {
		IDType clk = c.newGate("CLOCK"), w = c.newWire();
		c.setGateParameter(clk, "HALF_CYCLE", "3");
		c.connectGateOutput(clk, "CLK", w);
		CHECK(trace(w) == "111000");
	}
	SUBCASE("PULSE") {
		IDType pulse = c.newGate("PULSE"), w = c.newWire();
		c.setGateParameter(pulse, "PULSE", "3");
		c.connectGateOutput(pulse, "OUT_0", w);
		CHECK(trace(w) == "111000");
	}
	// An input makes it one of the gates the first step's settling re-evaluates.
	SUBCASE("CLOCK with a wired enable") {
		IDType clk = c.newGate("CLOCK"), w = c.newWire(), en = makeDriver(c, 1), wEn = c.newWire();
		c.setGateParameter(clk, "HALF_CYCLE", "3");
		c.setGateOutputParameter(clk, "CLK", "E_INPUT", "ENABLE_0");
		c.connectGateOutput(en, "OUT_0", wEn);
		c.connectGateInput(clk, "ENABLE_0", wEn);
		c.connectGateOutput(clk, "CLK", w);
		CHECK(trace(w) == "111000");
	}	// Wiring a running CLOCK queues it for an update, which ran it a second time that step.
	SUBCASE("CLOCK wired mid-run") {
		IDType clk = c.newGate("CLOCK"), w = c.newWire(), en = makeDriver(c, 1), wEn = c.newWire();
		c.setGateParameter(clk, "HALF_CYCLE", "3");
		c.connectGateOutput(clk, "CLK", w);
		c.connectGateOutput(en, "OUT_0", wEn);
		std::string seen = trace(w);
		c.setGateOutputParameter(clk, "CLK", "E_INPUT", "ENABLE_0");
		c.connectGateInput(clk, "ENABLE_0", wEn);
		seen += trace(w);
		CHECK(seen == "111000111000");
	}
	SUBCASE("PULSE with a wired enable") {
		IDType pulse = c.newGate("PULSE"), w = c.newWire(), en = makeDriver(c, 1), wEn = c.newWire();
		c.setGateParameter(pulse, "PULSE", "3");
		c.setGateOutputParameter(pulse, "OUT_0", "E_INPUT", "ENABLE_0");
		c.connectGateOutput(en, "OUT_0", wEn);
		c.connectGateInput(pulse, "ENABLE_0", wEn);
		c.connectGateOutput(pulse, "OUT_0", w);
		CHECK(trace(w) == "111000");
	}
}

// GND -> NOT -> 1-bit DECODER, whose OUT_1 is a clock that is high once the
// circuit has settled. On the way there it goes Z, 0, 1, as the decoder first
// runs with its input floating; that last rise was taken as a clock edge.
struct DerivedClock {
	Circuit c;
	IDType gnd = makeDriver(c, 0), clock = c.newWire();
	DerivedClock() {
		IDType inv = c.newGate("BUFFER"), dec = c.newGate("DECODER");
		c.setGateParameter(inv, "INPUT_BITS", "1");
		c.setGateOutputParameter(inv, "OUT_0", "INVERTED", "TRUE");
		c.setGateParameter(dec, "INPUT_BITS", "1");
		IDType a = c.newWire(), b = c.newWire();
		c.connectGateOutput(gnd, "OUT_0", a);
		c.connectGateInput(inv, "IN_0", a);
		c.connectGateOutput(inv, "OUT_0", b);
		c.connectGateInput(dec, "IN_0", b);
		c.connectGateOutput(dec, "OUT_1", clock);
	}
	IDType drive(int v) {
		IDType d = makeDriver(c, v), w = c.newWire();
		c.connectGateOutput(d, "OUT_0", w);
		return w;
	}
};

TEST_CASE("a clock derived from constants does not clock a counter at load") {
	DerivedClock d;
	IDType reg = d.c.newGate("REGISTER");
	d.c.setGateParameter(reg, "INPUT_BITS", "4");
	d.c.setGateParameter(reg, "MAX_COUNT", "15");
	d.c.setGateParameter(reg, "CURRENT_VALUE", "5");
	d.c.connectGateInput(reg, "count_enable", d.drive(1));
	d.c.connectGateInput(reg, "clock", d.clock);
	stepN(d.c, 10);
	CHECK(d.c.getWireState(d.clock) == ONE);
	CHECK(d.c.getGateParameter(reg, "CURRENT_VALUE") == "5");

	// A real edge straight after the settling step still counts.
	d.c.setGateParameter(d.gnd, "OUTPUT_NUM", "1");
	stepN(d.c, 3);
	REQUIRE(d.c.getWireState(d.clock) == ZERO);
	d.c.setGateParameter(d.gnd, "OUTPUT_NUM", "0");
	stepN(d.c, 3);
	CHECK(d.c.getGateParameter(reg, "CURRENT_VALUE") == "6");
}

TEST_CASE("a clock derived from constants does not write a RAM at load") {
	DerivedClock d;
	IDType ram = d.c.newGate("RAM");
	d.c.setGateParameter(ram, "ADDRESS_BITS", "1");
	d.c.setGateParameter(ram, "DATA_BITS", "1");
	d.c.connectGateInput(ram, "write_enable", d.drive(1));
	d.c.connectGateInput(ram, "ADDRESS_0", d.drive(0));
	d.c.connectGateInput(ram, "DATA_IN_0", d.drive(1));
	d.c.connectGateInput(ram, "write_clock", d.clock);
	stepN(d.c, 10);
	REQUIRE(d.c.getWireState(d.clock) == ONE);
	CHECK(d.c.getGateParameter(ram, "Address:0") == "0");

	d.c.setGateParameter(d.gnd, "OUTPUT_NUM", "1");
	stepN(d.c, 3);
	d.c.setGateParameter(d.gnd, "OUTPUT_NUM", "0");
	stepN(d.c, 3);
	CHECK(d.c.getGateParameter(ram, "Address:0") == "1");
}

// A JKFF whose Q drives its own asynchronous clear and nQ its set never settles,
// so settling stops at its wave cap and hands the flip-flop to normal stepping,
// where it toggles once per gate delay.
TEST_CASE("a circuit that never settles still steps and oscillates at its own rate") {
	auto trace = [](int delay) {
		Circuit c;
		IDType jk = c.newGate("JKFF"), q = c.newWire(), nq = c.newWire();
		c.setGateParameter(jk, "DEFAULT_DELAY", std::to_string(delay));
		c.connectGateOutput(jk, "Q", q);
		c.connectGateOutput(jk, "nQ", nq);
		c.connectGateInput(jk, "clear", q);
		c.connectGateInput(jk, "set", nq);
		std::string seen;
		for (int i = 0; i < 12; i++) {
			stepN(c, 1);
			seen += c.getWireState(q) == ONE ? '1' : '0';
		}
		return seen;
	};
	CHECK(trace(1) == "010101010101");
	CHECK(trace(2) == "001100110011");
}

// Settling must not stand in for an asynchronous control: one asserted by the
// constants still acts at load.
TEST_CASE("an asynchronous clear from constants applies at load") {
	DerivedClock d;
	IDType reg = d.c.newGate("REGISTER");
	d.c.setGateParameter(reg, "INPUT_BITS", "4");
	d.c.setGateParameter(reg, "CURRENT_VALUE", "5");
	d.c.setGateParameter(reg, "SYNC_CLEAR", "false");
	d.c.connectGateInput(reg, "clear", d.clock);
	stepN(d.c, 3);
	CHECK(d.c.getGateParameter(reg, "CURRENT_VALUE") == "0");
}

// MAX_COUNT returned false from setParameter, so the carry was not recomputed.
TEST_CASE("REGISTER recomputes carry out when MAX_COUNT changes") {
	Register r;
	r.set("count_enable", 1);
	r.pulses(9);
	REQUIRE(r.value() == "9");
	REQUIRE(r.c.getWireState(r.carry) == ZERO);
	r.param("MAX_COUNT", "9");
	CHECK(r.c.getWireState(r.carry) == ONE);
	r.param("MAX_COUNT", "15");
	CHECK(r.c.getWireState(r.carry) == ZERO);
}

// The SYNC_* params returned false, so an asserted control switched to
// asynchronous waited for some unrelated input change before acting.
TEST_CASE("REGISTER acts at once when an asserted control becomes asynchronous") {
	Register r;
	r.load(3);
	r.set("IN", 6);
	REQUIRE(r.out() == 3);
	SUBCASE("clear") {
		r.set("clear", 1);
		REQUIRE(r.out() == 3);
		r.param("SYNC_CLEAR", "false");
		CHECK(r.out() == 0);
	}
	SUBCASE("set") {
		r.param("SYNC_SET", "true");
		r.set("set", 1);
		REQUIRE(r.out() == 3);
		r.param("SYNC_SET", "false");
		CHECK(r.out() == 15);
	}
	SUBCASE("load") {
		r.set("load", 1);
		REQUIRE(r.out() == 3);
		r.param("SYNC_LOAD", "false");
		CHECK(r.out() == 6);
	}
	SUBCASE("no hold") {
		r.param("NO_HOLD", "true");
		REQUIRE(r.out() == 3);
		r.param("SYNC_LOAD", "false");
		CHECK(r.out() == 6);
	}
}

// A MAX_COUNT wider than the register counted into values it cannot show and
// never raised carry at the register's real top.
TEST_CASE("REGISTER clamps MAX_COUNT to what its width can hold") {
	Register r;
	r.param("MAX_COUNT", "16");
	r.set("count_enable", 1);
	SUBCASE("up") {
		r.pulses(15);
		REQUIRE(r.out() == 15);
		CHECK(r.c.getWireState(r.carry) == ONE);
		r.pulses(1);
		CHECK(r.out() == 0);
	}
	SUBCASE("down") {
		r.drive("count_up", 0);
		stepN(r.c, 3);
		r.pulses(1);
		CHECK(r.out() == 15);
	}
	CHECK(r.c.getGateParameter(r.gate, "MAX_COUNT") == "16");
}

// AM_REGISTER16's dialog allowed 65536, a value 16 bits cannot hold.
TEST_CASE("library counter dialogs cap MAX_COUNT at the register width") {
	int checked = 0;
	for (const LibraryGate &g : readGateLibrary(GATEDEFS_PATH)) {
		auto range = g.dialogRanges.find("MAX_COUNT");
		if (range == g.dialogRanges.end()) continue;
		unsigned long bits = std::stoul(g.logicParams.at("INPUT_BITS"));
		INFO(g.name << " range " << range->second);
		CHECK(std::stoul(range->second.substr(range->second.find(',') + 1)) <= (1UL << bits) - 1);
		checked++;
	}
	CHECK(checked == 4);
}

// An asserted synchronous control used to swallow a lower-priority
// asynchronous one, holding it off until a clock edge that might never come.
TEST_CASE("REGISTER applies an asserted asynchronous control ahead of a waiting synchronous one") {
	Register r;
	r.load(3);
	r.set("IN", 6);
	r.set("clear", 1); // synchronous by default
	SUBCASE("async set") {
		r.param("SYNC_SET", "false");
		r.set("set", 1);
		CHECK(r.out() == 15);
	}
	SUBCASE("async load") {
		r.param("SYNC_LOAD", "false");
		r.set("load", 1);
		CHECK(r.out() == 6);
	}
	SUBCASE("async set still beats sync clear on an edge") {
		r.param("SYNC_SET", "false");
		r.set("set", 1);
		r.pulses(1);
		CHECK(r.out() == 15);
	}
}

TEST_CASE("REGISTER keeps clear ahead of set when both are the same kind") {
	Register r;
	r.load(3);
	SUBCASE("asynchronous") {
		r.param("SYNC_CLEAR", "false");
		r.param("SYNC_SET", "false");
		r.set("set", 1);
		r.set("clear", 1);
		CHECK(r.out() == 0);
	}
	SUBCASE("synchronous") {
		r.set("set", 1);
		r.set("clear", 1);
		REQUIRE(r.out() == 3);
		r.pulses(1);
		CHECK(r.out() == 0);
	}
}

// Count and shift read the raw clock edge, so clock_enable=0 did not stop them.
TEST_CASE("REGISTER count and shift wait while clock_enable is low") {
	Register r;
	r.load(4);
	r.set("clock_enable", 0);
	SUBCASE("count") {
		r.set("count_enable", 1);
		r.pulses(2);
		CHECK(r.out() == 4);
		r.set("clock_enable", 1);
		r.pulses(1);
		CHECK(r.out() == 5);
	}
	SUBCASE("shift") {
		r.set("shift_enable", 1);
		r.pulses(2);
		CHECK(r.out() == 4);
		r.set("clock_enable", 1);
		r.pulses(1);
		CHECK(r.out() == 8);
	}
}

TEST_CASE("JKFF sets Q on J=1,K=0") {
	JK ff;
	ff.set("J", 1);
	REQUIRE(ff.Q() == ZERO);
	ff.pulses(1);
	CHECK(ff.Q() == ONE);
}

TEST_CASE("JKFF resets Q on J=0,K=1 and holds on J=K=0") {
	JK ff;
	ff.set("J", 1);
	ff.pulses(1);
	REQUIRE(ff.Q() == ONE);
	ff.set("J", 0);
	ff.set("K", 1);
	CHECK(ff.Q() == ONE);
	ff.pulses(1);
	CHECK(ff.Q() == ZERO);
	ff.set("K", 0);
	ff.pulses(1);
	CHECK(ff.Q() == ZERO);
}

TEST_CASE("JKFF toggles Q on each clock edge when J=K=1") {
	JK ff;
	ff.set("J", 1);
	ff.set("K", 1);
	REQUIRE(ff.Q() == ZERO);
	ff.pulses(1); CHECK(ff.Q() == ONE);
	ff.pulses(1); CHECK(ff.Q() == ZERO);
	ff.pulses(1); CHECK(ff.Q() == ONE);
}

TEST_CASE("JKFF async clear overrides set and forces Q low") {
	// clear and set default to asynchronous, and clear wins when both are asserted.
	JK ff;
	ff.set("set", 1);
	ff.set("clear", 1);
	CHECK(ff.Q() == ZERO);
	ff.set("clear", 0);
	CHECK(ff.Q() == ONE);
}

TEST_CASE("JKFF synchronous clear waits for a clock edge") {
	JK ff;
	ff.param("SYNC_CLEAR", "true");
	ff.set("J", 1);
	ff.pulses(1);
	REQUIRE(ff.Q() == ONE);
	ff.set("clear", 1);
	CHECK(ff.Q() == ONE);
	ff.pulses(1);
	CHECK(ff.Q() == ZERO);
}

TEST_CASE("JKFF synchronous set waits for a clock edge") {
	JK ff;
	ff.param("SYNC_SET", "true");
	ff.set("set", 1);
	CHECK(ff.Q() == ZERO);
	ff.pulses(1);
	CHECK(ff.Q() == ONE);
}

TEST_CASE("JKFF applies an asserted asynchronous set ahead of a waiting synchronous clear") {
	JK ff;
	ff.param("SYNC_CLEAR", "true");
	ff.set("clear", 1);
	ff.set("set", 1);
	CHECK(ff.Q() == ONE);
}

TEST_CASE("JKFF acts at once when an asserted control becomes asynchronous") {
	JK ff;
	ff.param("SYNC_SET", "true");
	ff.param("SYNC_CLEAR", "true");
	ff.set("set", 1);
	REQUIRE(ff.Q() == ZERO);
	ff.param("SYNC_SET", "false");
	CHECK(ff.Q() == ONE);

	ff.set("set", 0);
	ff.set("clear", 1);
	REQUIRE(ff.Q() == ONE);
	ff.param("SYNC_CLEAR", "false");
	CHECK(ff.Q() == ZERO);
}
