// Behavioral tests for event timing: every due event applied in its step, and zero-delay gates.
#include <doctest/doctest.h>

#include "logic_circuit.h"
#include "logic_values.h"
#include "test_helpers.h"
#include <string>
#include <vector>

TEST_CASE("a step applies every event due, however many") {
	// One driver fanning out to many buffers, all applied in a single step.
	Circuit c;
	IDType drv = makeDriver(c, 1);
	IDType w = c.newWire();
	c.connectGateOutput(drv, "OUT_0", w);
	const int fan = 12000;
	std::vector<IDType> outs;
	for (int i = 0; i < fan; i++) {
		IDType b = c.newGate("BUFFER");
		c.setGateParameter(b, "INPUT_BITS", "1");
		c.connectGateInput(b, "IN_0", w);
		IDType o = c.newWire();
		c.connectGateOutput(b, "OUT_0", o);
		outs.push_back(o);
	}
	stepN(c, 10);
	int ones = 0;
	for (IDType o : outs) if (c.getWireState(o) == ONE) ones++;
	CHECK(ones == fan);
}

// A one-step PULSE clocking a counter, in the step after a driver toggled `fan`
// unrelated inverters. Their events for that step were queued first, so past a
// 10,000-event cap the pulse's rise slipped into the next step, onto its own
// fall, and the counter never saw the edge.
TEST_CASE("a busy step still delivers a one-step pulse") {
	Circuit c;
	IDType noise = makeDriver(c, 0), wNoise = c.newWire();
	c.connectGateOutput(noise, "OUT_0", wNoise);
	const int fan = 10001;
	for (int i = 0; i < fan; i++) {
		IDType inv = c.newGate("BUFFER");
		c.setGateParameter(inv, "INPUT_BITS", "1");
		c.setGateOutputParameter(inv, "OUT_0", "INVERTED", "TRUE");
		c.connectGateInput(inv, "IN_0", wNoise);
		c.connectGateOutput(inv, "OUT_0", c.newWire());
	}
	IDType pulse = c.newGate("PULSE"), reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "4");
	c.setGateParameter(reg, "MAX_COUNT", "15");
	IDType wClk = c.newWire(), en = makeDriver(c, 1), wEn = c.newWire();
	c.connectGateOutput(pulse, "OUT_0", wClk);
	c.connectGateInput(reg, "clock", wClk);
	c.connectGateOutput(en, "OUT_0", wEn);
	c.connectGateInput(reg, "count_enable", wEn);
	stepN(c, 5);
	REQUIRE(c.getGateParameter(reg, "CURRENT_VALUE") == "0");

	c.setGateParameter(noise, "OUTPUT_NUM", "1");
	stepN(c, 1);
	c.setGateParameter(pulse, "PULSE", "1");
	stepN(c, 5);
	CHECK(c.getGateParameter(reg, "CURRENT_VALUE") == "1");
}

namespace {
// A 1-bit BUFFER, inverting if asked, with DEFAULT_DELAY `delay`, reading `in`; returns its output wire.
IDType buffer(Circuit &c, IDType in, int delay, bool invert = false) {
	IDType b = c.newGate("BUFFER"), out = c.newWire();
	c.setGateParameter(b, "INPUT_BITS", "1");
	c.setGateParameter(b, "DEFAULT_DELAY", std::to_string(delay));
	if (invert) c.setGateOutputParameter(b, "OUT_0", "INVERTED", "TRUE");
	c.connectGateInput(b, "IN_0", in);
	c.connectGateOutput(b, "OUT_0", out);
	return out;
}
} // namespace

// A zero-delay gate's answer was queued for the current time but only applied
// next step, so a chain of them took one step per stage.
TEST_CASE("a chain of zero-delay gates settles within one step") {
	Circuit c;
	IDType drv = makeDriver(c, 0), w = c.newWire();
	c.connectGateOutput(drv, "OUT_0", w);
	for (int i = 0; i < 5; i++) w = buffer(c, w, 0);
	stepN(c, 1);
	REQUIRE(c.getWireState(w) == ZERO);
	c.setGateParameter(drv, "OUTPUT_NUM", "1");
	stepN(c, 1);
	CHECK(c.getWireState(w) == ONE);
}

// A zero-delay JKFF with Q on its own asynchronous clear and nQ on its set
// never settles within a time. The step must still return, and the rest of
// the circuit must keep simulating around it.
TEST_CASE("a zero-delay loop does not stall the step") {
	Circuit c;
	IDType jk = c.newGate("JKFF"), q = c.newWire(), nq = c.newWire();
	c.setGateParameter(jk, "DEFAULT_DELAY", "0");
	c.connectGateOutput(jk, "Q", q);
	c.connectGateOutput(jk, "nQ", nq);
	c.connectGateInput(jk, "clear", q);
	c.connectGateInput(jk, "set", nq);
	IDType drv = makeDriver(c, 0), w = c.newWire();
	c.connectGateOutput(drv, "OUT_0", w);
	IDType out = buffer(c, w, 1);
	stepN(c, 3);
	CHECK(c.getWireState(out) == ZERO);
	c.setGateParameter(drv, "OUTPUT_NUM", "1");
	stepN(c, 2);
	CHECK(c.getWireState(out) == ONE);
	StateType loop = c.getWireState(q);
	CHECK((loop == ZERO || loop == ONE));
}

// Shortening a gate's delay while its last change was still in flight let the
// next, newer change land first; the older one then overwrote it, and since the
// gate believed it had sent the newer value it never corrected the wire.
TEST_CASE("a shorter delay never lets an older output change land last") {
	Circuit c;
	IDType drv = makeDriver(c, 0), w = c.newWire();
	c.connectGateOutput(drv, "OUT_0", w);
	IDType b = c.newGate("BUFFER"), out = c.newWire();
	c.setGateParameter(b, "INPUT_BITS", "1");
	c.setGateParameter(b, "DEFAULT_DELAY", "5");
	c.connectGateInput(b, "IN_0", w);
	c.connectGateOutput(b, "OUT_0", out);
	stepN(c, 10);
	REQUIRE(c.getWireState(out) == ZERO);

	c.setGateParameter(drv, "OUTPUT_NUM", "1");
	stepN(c, 1);
	c.setGateParameter(b, "DEFAULT_DELAY", "1");
	c.setGateParameter(drv, "OUTPUT_NUM", "0");
	stepN(c, 10);
	CHECK(c.getWireState(out) == ZERO);
}

// The TGATE schedules its own junction events, and had the same overtaking bug.
TEST_CASE("a shorter TGATE delay never lets an older junction change land last") {
	Circuit c;
	IDType drv = makeDriver(c, 1), ctrl = makeDriver(c, 0);
	IDType wIn = c.newWire(), wOut = c.newWire(), wCtrl = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wIn);
	c.connectGateOutput(ctrl, "OUT_0", wCtrl);
	IDType t = c.newGate("TGATE");
	c.setGateParameter(t, "DEFAULT_DELAY", "5");
	c.connectGateInput(t, "T_in", wIn);
	c.connectGateInput(t, "T_in2", wOut);
	c.connectGateInput(t, "T_ctrl", wCtrl);
	stepN(c, 10);
	REQUIRE(c.getWireState(wOut) == HI_Z);

	c.setGateParameter(ctrl, "OUTPUT_NUM", "1");
	stepN(c, 1);
	c.setGateParameter(t, "DEFAULT_DELAY", "1");
	c.setGateParameter(ctrl, "OUTPUT_NUM", "0");
	stepN(c, 10);
	CHECK(c.getWireState(wOut) == HI_Z);
}
