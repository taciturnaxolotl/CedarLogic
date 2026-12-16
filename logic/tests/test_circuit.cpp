// Behavioral tests for the shipping logic engine, driving the real Circuit API
// (newGate / connect / step / getWireState) end-to-end. These port the proven
// recipes from wasm/test_all_gates.mjs into C++ and extend them toward gate
// coverage, tri-state resolution, and edit-during-simulation cases.
//
// NOTE: this TU intentionally does NOT define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
// -- test.cpp provides main() for the test_logic executable.
#include <doctest/doctest.h>

#include "logic_circuit.h"
#include "logic_values.h"
#include <string>
#include <fstream>
#include <cstdio>

namespace {

// Step the circuit forward n times, discarding the changed-wire set.
void stepN(Circuit &c, int n) {
	for (int i = 0; i < n; i++) {
		ID_SET<IDType> changed;
		c.step(&changed);
	}
}

// Create a 1-bit DRIVER gate outputting `value` (0/1) and return its gate ID.
// Mirrors makeDriver() in the wasm harness.
IDType makeDriver(Circuit &c, int value) {
	IDType drv = c.newGate("DRIVER");
	c.setGateParameter(drv, "OUTPUT_BITS", "1");
	c.setGateParameter(drv, "OUTPUT_NUM", std::to_string(value));
	return drv;
}

// Pulse a DRIVER-driven clock line 0->1->0, settling `settle` steps per phase,
// so an edge-triggered gate sees exactly one deterministic rising edge.
void pulseClock(Circuit &c, IDType clockDriver, int settle = 3) {
	c.setGateParameter(clockDriver, "OUTPUT_NUM", "1"); stepN(c, settle);
	c.setGateParameter(clockDriver, "OUTPUT_NUM", "0"); stepN(c, settle);
}

// Build `type`(a, b) as a 2-input, 1-bit gate driven by two DRIVERs, settle the
// circuit, and return the output wire's state.
StateType eval2(const std::string &type, int a, int b) {
	Circuit c;
	IDType gate = c.newGate(type);
	c.setGateParameter(gate, "INPUT_BITS", "2");

	IDType d0 = makeDriver(c, a), d1 = makeDriver(c, b);
	IDType w0 = c.newWire(), w1 = c.newWire(), wOut = c.newWire();

	c.connectGateOutput(d0, "OUT_0", w0);
	c.connectGateOutput(d1, "OUT_0", w1);
	c.connectGateInput(gate, "IN_0", w0);
	c.connectGateInput(gate, "IN_1", w1);
	c.connectGateOutput(gate, "OUT", wOut);

	stepN(c, 5);
	return c.getWireState(wOut);
}

} // namespace

TEST_CASE("AND gate truth table") {
	CHECK(eval2("AND", 1, 1) == ONE);
	CHECK(eval2("AND", 1, 0) == ZERO);
	CHECK(eval2("AND", 0, 1) == ZERO);
	CHECK(eval2("AND", 0, 0) == ZERO);
}

TEST_CASE("OR gate truth table") {
	CHECK(eval2("OR", 1, 1) == ONE);
	CHECK(eval2("OR", 1, 0) == ONE);
	CHECK(eval2("OR", 0, 1) == ONE);
	CHECK(eval2("OR", 0, 0) == ZERO);
}

TEST_CASE("XOR gate truth table") {
	CHECK(eval2("XOR", 1, 1) == ZERO);
	CHECK(eval2("XOR", 1, 0) == ONE);
	CHECK(eval2("XOR", 0, 1) == ONE);
	CHECK(eval2("XOR", 0, 0) == ZERO);
}

TEST_CASE("EQUIVALENCE (XNOR) gate truth table") {
	CHECK(eval2("EQUIVALENCE", 1, 1) == ONE);
	CHECK(eval2("EQUIVALENCE", 1, 0) == ZERO);
	CHECK(eval2("EQUIVALENCE", 0, 1) == ZERO);
	CHECK(eval2("EQUIVALENCE", 0, 0) == ONE);
}

TEST_CASE("BUFFER passes its input through") {
	Circuit c;
	IDType buf = c.newGate("BUFFER");
	c.setGateParameter(buf, "INPUT_BITS", "1");
	IDType drv = makeDriver(c, 1);
	IDType wIn = c.newWire(), wOut = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wIn);
	c.connectGateInput(buf, "IN_0", wIn);
	c.connectGateOutput(buf, "OUT_0", wOut);
	stepN(c, 5);
	CHECK(c.getWireState(wOut) == ONE);
}

TEST_CASE("N-input AND requires all inputs high") {
	Circuit c;
	IDType gate = c.newGate("AND");
	c.setGateParameter(gate, "INPUT_BITS", "3");
	IDType wOut = c.newWire();
	c.connectGateOutput(gate, "OUT", wOut);

	// Drive IN_0..IN_2; hold IN_2 low first, then high.
	IDType d0 = makeDriver(c, 1), d1 = makeDriver(c, 1), d2 = makeDriver(c, 0);
	IDType w0 = c.newWire(), w1 = c.newWire(), w2 = c.newWire();
	c.connectGateOutput(d0, "OUT_0", w0);
	c.connectGateOutput(d1, "OUT_0", w1);
	c.connectGateOutput(d2, "OUT_0", w2);
	c.connectGateInput(gate, "IN_0", w0);
	c.connectGateInput(gate, "IN_1", w1);
	c.connectGateInput(gate, "IN_2", w2);
	stepN(c, 5);
	CHECK(c.getWireState(wOut) == ZERO); // one input low -> low

	c.setGateParameter(d2, "OUTPUT_NUM", "1"); // now all high
	stepN(c, 5);
	CHECK(c.getWireState(wOut) == ONE);
}

TEST_CASE("A wire with no driver sits at HI_Z") {
	Circuit c;
	IDType w = c.newWire();
	stepN(c, 2);
	CHECK(c.getWireState(w) == HI_Z);
}

TEST_CASE("Two drivers fighting on one wire resolve to CONFLICT") {
	Circuit c;
	IDType hi = makeDriver(c, 1), lo = makeDriver(c, 0);
	IDType w = c.newWire();
	c.connectGateOutput(hi, "OUT_0", w);
	c.connectGateOutput(lo, "OUT_0", w);
	stepN(c, 5);
	CHECK(c.getWireState(w) == CONFLICT);
}

TEST_CASE("CLOCK toggles over time") {
	Circuit c;
	IDType clk = c.newGate("CLOCK");
	c.setGateParameter(clk, "HALF_CYCLE", "2");
	IDType wOut = c.newWire();
	c.connectGateOutput(clk, "CLK", wOut);

	StateType prev = c.getWireState(wOut);
	int toggles = 0;
	for (int i = 0; i < 10; i++) {
		ID_SET<IDType> changed;
		c.step(&changed);
		StateType now = c.getWireState(wOut);
		if (now != prev) toggles++;
		prev = now;
	}
	CHECK(toggles >= 2);
}

TEST_CASE("JK flip-flop sets Q on J=1,K=0") {
	Circuit c;
	IDType jkff = c.newGate("JKFF");
	IDType clk = c.newGate("CLOCK");
	c.setGateParameter(clk, "HALF_CYCLE", "1");
	IDType wClk = c.newWire();
	c.connectGateOutput(clk, "CLK", wClk);
	c.connectGateInput(jkff, "clock", wClk);

	IDType drvJ = makeDriver(c, 1), drvK = makeDriver(c, 0);
	IDType wJ = c.newWire(), wK = c.newWire(), wQ = c.newWire();
	c.connectGateOutput(drvJ, "OUT_0", wJ);
	c.connectGateOutput(drvK, "OUT_0", wK);
	c.connectGateInput(jkff, "J", wJ);
	c.connectGateInput(jkff, "K", wK);
	c.connectGateOutput(jkff, "Q", wQ);
	stepN(c, 10);
	CHECK(c.getWireState(wQ) == ONE);
}

TEST_CASE("2:1 MUX selects the addressed input") {
	Circuit c;
	IDType mux = c.newGate("MUX");
	c.setGateParameter(mux, "INPUT_BITS", "2");
	IDType drvA = makeDriver(c, 0), drvB = makeDriver(c, 1), drvSel = makeDriver(c, 1);
	IDType wA = c.newWire(), wB = c.newWire(), wSel = c.newWire(), wOut = c.newWire();
	c.connectGateOutput(drvA, "OUT_0", wA);
	c.connectGateOutput(drvB, "OUT_0", wB);
	c.connectGateOutput(drvSel, "OUT_0", wSel);
	c.connectGateInput(mux, "IN_0", wA);
	c.connectGateInput(mux, "IN_1", wB);
	c.connectGateInput(mux, "SEL_0", wSel);
	c.connectGateOutput(mux, "OUT", wOut);
	stepN(c, 5);
	CHECK(c.getWireState(wOut) == ONE); // sel=1 -> IN_1 = 1
}

TEST_CASE("2-bit ADDER computes sum and carry") {
	Circuit c;
	IDType add = c.newGate("ADDER");
	c.setGateParameter(add, "INPUT_BITS", "2");

	// A = 01 (1), B = 11 (3) -> sum = 4 -> OUT = 00, carry_out = 1.
	IDType a0 = makeDriver(c, 1), a1 = makeDriver(c, 0); // A = 01 = 1
	IDType b0 = makeDriver(c, 1), b1 = makeDriver(c, 1); // B = 11 = 3
	IDType cin = makeDriver(c, 0);
	IDType wA0 = c.newWire(), wA1 = c.newWire(), wB0 = c.newWire(), wB1 = c.newWire();
	IDType wCin = c.newWire(), wOut0 = c.newWire(), wOut1 = c.newWire(), wCout = c.newWire();

	c.connectGateOutput(a0, "OUT_0", wA0);
	c.connectGateOutput(a1, "OUT_0", wA1);
	c.connectGateOutput(b0, "OUT_0", wB0);
	c.connectGateOutput(b1, "OUT_0", wB1);
	c.connectGateOutput(cin, "OUT_0", wCin);
	c.connectGateInput(add, "IN_0", wA0);
	c.connectGateInput(add, "IN_1", wA1);
	c.connectGateInput(add, "IN_B_0", wB0);
	c.connectGateInput(add, "IN_B_1", wB1);
	c.connectGateInput(add, "carry_in", wCin);
	c.connectGateOutput(add, "OUT_0", wOut0);
	c.connectGateOutput(add, "OUT_1", wOut1);
	c.connectGateOutput(add, "carry_out", wCout);

	stepN(c, 5);
	CHECK(c.getWireState(wOut0) == ZERO); // 1 + 3 = 4 -> low 2 bits are 00
	CHECK(c.getWireState(wOut1) == ZERO);
	CHECK(c.getWireState(wCout) == ONE);  // carry out of a 2-bit add
}

TEST_CASE("2-bit COMPARE magnitude comparator") {
	// Build a comparator over 2-bit A (IN) and B (IN_B), read one output pin.
	// The cascade inputs (in_A_equal_B/greater/less) are left floating, which
	// the gate treats as "equal favored".
	auto cmpOut = [](int a, int b, const char *outPin) {
		Circuit c;
		IDType cmp = c.newGate("COMPARE");
		c.setGateParameter(cmp, "INPUT_BITS", "2");
		IDType dA0 = makeDriver(c, a & 1), dA1 = makeDriver(c, (a >> 1) & 1);
		IDType dB0 = makeDriver(c, b & 1), dB1 = makeDriver(c, (b >> 1) & 1);
		IDType wA0 = c.newWire(), wA1 = c.newWire(), wB0 = c.newWire(), wB1 = c.newWire(), wOut = c.newWire();
		c.connectGateOutput(dA0, "OUT_0", wA0);
		c.connectGateOutput(dA1, "OUT_0", wA1);
		c.connectGateOutput(dB0, "OUT_0", wB0);
		c.connectGateOutput(dB1, "OUT_0", wB1);
		c.connectGateInput(cmp, "IN_0", wA0);
		c.connectGateInput(cmp, "IN_1", wA1);
		c.connectGateInput(cmp, "IN_B_0", wB0);
		c.connectGateInput(cmp, "IN_B_1", wB1);
		c.connectGateOutput(cmp, outPin, wOut);
		stepN(c, 5);
		return c.getWireState(wOut);
	};
	CHECK(cmpOut(2, 1, "A_greater_B") == ONE); // 2 > 1
	CHECK(cmpOut(2, 1, "A_less_B") == ZERO);
	CHECK(cmpOut(2, 1, "A_equal_B") == ZERO);
	CHECK(cmpOut(1, 1, "A_equal_B") == ONE); // 1 == 1
	CHECK(cmpOut(0, 2, "A_less_B") == ONE);  // 0 < 2
}

TEST_CASE("2-to-4 DECODER activates the addressed output line") {
	// Enable pins (ENABLE/ENABLE_B/ENABLE_C) are left floating = enabled.
	Circuit c;
	IDType dec = c.newGate("DECODER");
	c.setGateParameter(dec, "INPUT_BITS", "2");
	IDType d0 = makeDriver(c, 0), d1 = makeDriver(c, 1); // IN = 10b = 2
	IDType wIn0 = c.newWire(), wIn1 = c.newWire();
	c.connectGateOutput(d0, "OUT_0", wIn0);
	c.connectGateOutput(d1, "OUT_0", wIn1);
	c.connectGateInput(dec, "IN_0", wIn0);
	c.connectGateInput(dec, "IN_1", wIn1);
	IDType wO0 = c.newWire(), wO1 = c.newWire(), wO2 = c.newWire(), wO3 = c.newWire();
	c.connectGateOutput(dec, "OUT_0", wO0);
	c.connectGateOutput(dec, "OUT_1", wO1);
	c.connectGateOutput(dec, "OUT_2", wO2);
	c.connectGateOutput(dec, "OUT_3", wO3);
	stepN(c, 5);
	CHECK(c.getWireState(wO2) == ONE); // address 2 selected
	CHECK(c.getWireState(wO0) == ZERO);
	CHECK(c.getWireState(wO1) == ZERO);
	CHECK(c.getWireState(wO3) == ZERO);
}

TEST_CASE("3-to-8 DECODER has exactly 8 outputs and selects the top one") {
	// Regression for the width fix: INPUT_BITS 3 must give 2^3 = 8 outputs
	// (OUT_0..OUT_7), not the old inBits^2 = 9. Address 7 (111b) selects OUT_7,
	// and OUT_8 must not exist.
	Circuit c;
	IDType dec = c.newGate("DECODER");
	c.setGateParameter(dec, "INPUT_BITS", "3");
	IDType d0 = makeDriver(c, 1), d1 = makeDriver(c, 1), d2 = makeDriver(c, 1); // IN = 111b = 7
	IDType wIn0 = c.newWire(), wIn1 = c.newWire(), wIn2 = c.newWire();
	c.connectGateOutput(d0, "OUT_0", wIn0);
	c.connectGateOutput(d1, "OUT_0", wIn1);
	c.connectGateOutput(d2, "OUT_0", wIn2);
	c.connectGateInput(dec, "IN_0", wIn0);
	c.connectGateInput(dec, "IN_1", wIn1);
	c.connectGateInput(dec, "IN_2", wIn2);
	IDType wO7 = c.newWire();
	c.connectGateOutput(dec, "OUT_7", wO7);
	stepN(c, 5);
	CHECK(c.getWireState(wO7) == ONE); // address 7 selected on the last real output

	// OUT_8 was the phantom output; connecting to it now fails (no such hotspot).
	IDType wO8 = c.newWire();
	c.connectGateOutput(dec, "OUT_8", wO8);
	stepN(c, 5);
	CHECK(c.getWireState(wO8) == HI_Z); // unconnected: never driven
}

TEST_CASE("PRI_ENCODER outputs the index of the highest set input") {
	Circuit c;
	IDType enc = c.newGate("PRI_ENCODER");
	c.setGateParameter(enc, "INPUT_BITS", "4"); // 4 inputs -> 2 output bits
	// Drive IN = 0100b: only bit 2 set -> encoded index 2 (binary 10), VALID.
	IDType d0 = makeDriver(c, 0), d1 = makeDriver(c, 0), d2 = makeDriver(c, 1), d3 = makeDriver(c, 0);
	IDType wI0 = c.newWire(), wI1 = c.newWire(), wI2 = c.newWire(), wI3 = c.newWire();
	c.connectGateOutput(d0, "OUT_0", wI0);
	c.connectGateOutput(d1, "OUT_0", wI1);
	c.connectGateOutput(d2, "OUT_0", wI2);
	c.connectGateOutput(d3, "OUT_0", wI3);
	c.connectGateInput(enc, "IN_0", wI0);
	c.connectGateInput(enc, "IN_1", wI1);
	c.connectGateInput(enc, "IN_2", wI2);
	c.connectGateInput(enc, "IN_3", wI3);
	IDType wO0 = c.newWire(), wO1 = c.newWire(), wValid = c.newWire();
	c.connectGateOutput(enc, "OUT_0", wO0);
	c.connectGateOutput(enc, "OUT_1", wO1);
	c.connectGateOutput(enc, "VALID", wValid);
	stepN(c, 5);
	CHECK(c.getWireState(wO0) == ZERO); // index 2 = binary 10
	CHECK(c.getWireState(wO1) == ONE);
	CHECK(c.getWireState(wValid) == ONE);
}

TEST_CASE("REGISTER loads its input bus on a clock edge") {
	Circuit c;
	IDType reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "4");

	// Control lines: load=1, clear=0, set=0, count/shift disabled, clock enabled.
	auto drive = [&](const char *pin, int v) {
		IDType d = makeDriver(c, v), w = c.newWire();
		c.connectGateOutput(d, "OUT_0", w);
		c.connectGateInput(reg, pin, w);
	};
	drive("clear", 0);
	drive("set", 0);
	drive("load", 1);
	drive("count_enable", 0);
	drive("shift_enable", 0);
	drive("clock_enable", 1);

	// Data input bus IN = 0101b = 5.
	int data[4] = {1, 0, 1, 0};
	for (int i = 0; i < 4; i++) {
		IDType d = makeDriver(c, data[i]), w = c.newWire();
		c.connectGateOutput(d, "OUT_0", w);
		c.connectGateInput(reg, "IN_" + std::to_string(i), w);
	}

	// A clock to drive the load edge.
	IDType clk = c.newGate("CLOCK");
	c.setGateParameter(clk, "HALF_CYCLE", "1");
	IDType wClk = c.newWire();
	c.connectGateOutput(clk, "CLK", wClk);
	c.connectGateInput(reg, "clock", wClk);

	IDType wO0 = c.newWire(), wO1 = c.newWire(), wO2 = c.newWire(), wO3 = c.newWire();
	c.connectGateOutput(reg, "OUT_0", wO0);
	c.connectGateOutput(reg, "OUT_1", wO1);
	c.connectGateOutput(reg, "OUT_2", wO2);
	c.connectGateOutput(reg, "OUT_3", wO3);

	stepN(c, 12);
	CHECK(c.getWireState(wO0) == ONE);  // loaded value 0101b = 5
	CHECK(c.getWireState(wO1) == ZERO);
	CHECK(c.getWireState(wO2) == ONE);
	CHECK(c.getWireState(wO3) == ZERO);
}

TEST_CASE("RAM stores a value on write and reads it back") {
	Circuit c;
	IDType ram = c.newGate("RAM");
	c.setGateParameter(ram, "ADDRESS_BITS", "2");
	c.setGateParameter(ram, "DATA_BITS", "4");

	// ADDRESS = 01b = 1.
	IDType wEnable; // driver id for write_enable, toggled between phases
	{
		IDType da0 = makeDriver(c, 1), da1 = makeDriver(c, 0);
		IDType wa0 = c.newWire(), wa1 = c.newWire();
		c.connectGateOutput(da0, "OUT_0", wa0);
		c.connectGateOutput(da1, "OUT_0", wa1);
		c.connectGateInput(ram, "ADDRESS_0", wa0);
		c.connectGateInput(ram, "ADDRESS_1", wa1);
	}
	// DATA_IN = 1010b = 10.
	int data[4] = {0, 1, 0, 1};
	for (int i = 0; i < 4; i++) {
		IDType d = makeDriver(c, data[i]), w = c.newWire();
		c.connectGateOutput(d, "OUT_0", w);
		c.connectGateInput(ram, "DATA_IN_" + std::to_string(i), w);
	}
	// write_enable starts high (write mode).
	wEnable = makeDriver(c, 1);
	{
		IDType w = c.newWire();
		c.connectGateOutput(wEnable, "OUT_0", w);
		c.connectGateInput(ram, "write_enable", w);
	}
	// write_clock from a CLOCK to produce rising edges.
	IDType clk = c.newGate("CLOCK");
	c.setGateParameter(clk, "HALF_CYCLE", "1");
	IDType wClk = c.newWire();
	c.connectGateOutput(clk, "CLK", wClk);
	c.connectGateInput(ram, "write_clock", wClk);

	IDType o0 = c.newWire(), o1 = c.newWire(), o2 = c.newWire(), o3 = c.newWire();
	c.connectGateOutput(ram, "DATA_OUT_0", o0);
	c.connectGateOutput(ram, "DATA_OUT_1", o1);
	c.connectGateOutput(ram, "DATA_OUT_2", o2);
	c.connectGateOutput(ram, "DATA_OUT_3", o3);

	stepN(c, 8); // write phase: value latched on a write_clock rising edge

	// Switch to read mode: DATA_OUT should present memory[1] = 1010b.
	c.setGateParameter(wEnable, "OUTPUT_NUM", "0");
	stepN(c, 8);
	CHECK(c.getWireState(o0) == ZERO);
	CHECK(c.getWireState(o1) == ONE);
	CHECK(c.getWireState(o2) == ZERO);
	CHECK(c.getWireState(o3) == ONE);
}

TEST_CASE("PULSE holds its output high for a bounded number of steps") {
	Circuit c;
	IDType p = c.newGate("PULSE");
	IDType w = c.newWire();
	c.connectGateOutput(p, "OUT_0", w);
	c.setGateParameter(p, "PULSE", "3");

	int highCount = 0;
	bool returnedLow = false;
	for (int i = 0; i < 8; i++) {
		ID_SET<IDType> ch;
		c.step(&ch);
		StateType s = c.getWireState(w);
		if (s == ONE) highCount++;
		if (s == ZERO && highCount > 0) returnedLow = true;
	}
	CHECK(highCount >= 1);   // the pulse went high
	CHECK(highCount <= 4);   // for ~3 steps (allow +/-1 for propagation), not forever
	CHECK(returnedLow);      // and then dropped back low
}

TEST_CASE("NODE bridges its connected wires into one net") {
	// A NODE splices all its inputs onto one always-connected junction, so a
	// value driven onto one input wire appears on the others.
	Circuit c;
	IDType node = c.newGate("NODE");
	IDType drv = makeDriver(c, 1);
	IDType wA = c.newWire(), wB = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wA);
	c.connectGateInput(node, "N_in0", wA); // driven
	c.connectGateInput(node, "N_in1", wB); // undriven -> bridged to wA
	stepN(c, 5);
	CHECK(c.getWireState(wB) == ONE);
}

TEST_CASE("TGATE bridges its two data wires only when the control is high") {
	// Gate_T connects T_in/T_in2 to a junction that is enabled only while
	// T_ctrl == ONE, so the two data wires are bridged conditionally.
	auto bridgedState = [](int ctrl) {
		Circuit c;
		IDType tg = c.newGate("TGATE");
		IDType drv = makeDriver(c, 1);
		IDType dctrl = makeDriver(c, ctrl);
		IDType wA = c.newWire(), wB = c.newWire(), wC = c.newWire();
		c.connectGateOutput(drv, "OUT_0", wA);
		c.connectGateOutput(dctrl, "OUT_0", wC);
		c.connectGateInput(tg, "T_in", wA);
		c.connectGateInput(tg, "T_in2", wB);
		c.connectGateInput(tg, "T_ctrl", wC);
		stepN(c, 5);
		return c.getWireState(wB);
	};
	CHECK(bridgedState(1) == ONE);  // control high -> wB sees the driven value
	CHECK(bridgedState(0) == HI_Z); // control low  -> open, wB floats
}

TEST_CASE("JKFF toggles Q on each clock edge when J=K=1") {
	// Drive the clock by hand so edges are deterministic; J=K=1 flips Q on every
	// rising edge, starting from Q=0.
	Circuit c;
	IDType jk = c.newGate("JKFF");
	IDType dJ = makeDriver(c, 1), dK = makeDriver(c, 1), dClk = makeDriver(c, 0);
	IDType wJ = c.newWire(), wK = c.newWire(), wClk = c.newWire(), wQ = c.newWire();
	c.connectGateOutput(dJ, "OUT_0", wJ);
	c.connectGateOutput(dK, "OUT_0", wK);
	c.connectGateOutput(dClk, "OUT_0", wClk);
	c.connectGateInput(jk, "J", wJ);
	c.connectGateInput(jk, "K", wK);
	c.connectGateInput(jk, "clock", wClk);
	c.connectGateOutput(jk, "Q", wQ);

	stepN(c, 3);
	REQUIRE(c.getWireState(wQ) == ZERO); // starts reset
	pulseClock(c, dClk);
	CHECK(c.getWireState(wQ) == ONE);    // first edge: 0 -> 1
	pulseClock(c, dClk);
	CHECK(c.getWireState(wQ) == ZERO);   // second edge: 1 -> 0
	pulseClock(c, dClk);
	CHECK(c.getWireState(wQ) == ONE);    // third edge: 0 -> 1
}

TEST_CASE("JKFF async clear overrides set and forces Q low") {
	// clear and set default to asynchronous (no clock needed), and clear wins when
	// both are asserted.
	Circuit c;
	IDType jk = c.newGate("JKFF");
	IDType dSet = makeDriver(c, 1), dClear = makeDriver(c, 1);
	IDType wSet = c.newWire(), wClear = c.newWire(), wQ = c.newWire();
	c.connectGateOutput(dSet, "OUT_0", wSet);
	c.connectGateOutput(dClear, "OUT_0", wClear);
	c.connectGateInput(jk, "set", wSet);
	c.connectGateInput(jk, "clear", wClear);
	c.connectGateOutput(jk, "Q", wQ);
	stepN(c, 5);
	CHECK(c.getWireState(wQ) == ZERO); // clear beats set

	// Release clear: the still-asserted set now drives Q high, still async.
	c.setGateParameter(dClear, "OUTPUT_NUM", "0");
	stepN(c, 5);
	CHECK(c.getWireState(wQ) == ONE);
}

TEST_CASE("REGISTER counts up on clock edges when count_enable is high") {
	// count_enable routes rising edges to an increment; count_up floats high so it
	// favors counting up. MAX_COUNT sets the wrap point (15 for 4 bits).
	Circuit c;
	IDType reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "4");
	c.setGateParameter(reg, "MAX_COUNT", "15");

	auto drive = [&](const char *pin, int v) {
		IDType d = makeDriver(c, v), w = c.newWire();
		c.connectGateOutput(d, "OUT_0", w);
		c.connectGateInput(reg, pin, w);
	};
	drive("clear", 0);
	drive("set", 0);
	drive("load", 0);
	drive("count_enable", 1);
	drive("shift_enable", 0);
	drive("clock_enable", 1);

	IDType dClk = makeDriver(c, 0), wClk = c.newWire();
	c.connectGateOutput(dClk, "OUT_0", wClk);
	c.connectGateInput(reg, "clock", wClk);

	IDType o0 = c.newWire(), o1 = c.newWire(), o2 = c.newWire(), o3 = c.newWire();
	c.connectGateOutput(reg, "OUT_0", o0);
	c.connectGateOutput(reg, "OUT_1", o1);
	c.connectGateOutput(reg, "OUT_2", o2);
	c.connectGateOutput(reg, "OUT_3", o3);

	// Read the 4-bit output as an integer.
	auto value = [&]() {
		return (c.getWireState(o0) == ONE ? 1 : 0) +
		       (c.getWireState(o1) == ONE ? 2 : 0) +
		       (c.getWireState(o2) == ONE ? 4 : 0) +
		       (c.getWireState(o3) == ONE ? 8 : 0);
	};
	stepN(c, 3);
	REQUIRE(value() == 0);
	pulseClock(c, dClk); CHECK(value() == 1);
	pulseClock(c, dClk); CHECK(value() == 2);
	pulseClock(c, dClk); CHECK(value() == 3);
}

TEST_CASE("FROM/TO named junctions bridge only wires that share an ID") {
	// A FROM on "netA" is driven high; a TO tagged `toId` reads the result. When
	// the IDs match, the two wires splice onto one net (this is how cross-circuit
	// labels teleport a signal); when they differ, the TO stays isolated and its
	// wire floats. Both register as the "JUNCTION" logic gate, and the pin name
	// is irrelevant -- the junction, not the input, carries the value.
	auto toWireState = [](const char *toId) {
		Circuit c;
		IDType from = c.newGate("FROM"), to = c.newGate("TO");
		c.setGateParameter(from, "JUNCTION_ID", "netA");
		c.setGateParameter(to, "JUNCTION_ID", toId);

		IDType drv = makeDriver(c, 1);
		IDType wSrc = c.newWire(), wDst = c.newWire();
		c.connectGateOutput(drv, "OUT_0", wSrc);
		c.connectGateInput(from, "IN", wSrc); // driven side
		c.connectGateInput(to, "IN", wDst);   // reads the bridged value (or not)
		stepN(c, 5);
		return c.getWireState(wDst);
	};
	CHECK(toWireState("netA") == ONE);  // same ID -> bridged
	CHECK(toWireState("netB") == HI_Z); // different ID -> isolated, floats
}

TEST_CASE("BUS_END bridges each bus line independently") {
	// BUS_END owns one internal junction per bus line, bridging IN_i to OUT_i.
	// Lines are independent: driving line 0 must not leak onto line 1.
	Circuit c;
	IDType bus = c.newGate("BUS_END");
	c.setGateParameter(bus, "INPUT_BITS", "2");

	IDType d0 = makeDriver(c, 1), d1 = makeDriver(c, 0);
	IDType in0 = c.newWire(), in1 = c.newWire(), out0 = c.newWire(), out1 = c.newWire();
	c.connectGateOutput(d0, "OUT_0", in0);
	c.connectGateOutput(d1, "OUT_0", in1);
	c.connectGateInput(bus, "IN_0", in0);
	c.connectGateInput(bus, "IN_1", in1);
	c.connectGateInput(bus, "OUT_0", out0);
	c.connectGateInput(bus, "OUT_1", out1);
	stepN(c, 5);
	CHECK(c.getWireState(out0) == ONE);  // line 0: IN_0 -> OUT_0
	CHECK(c.getWireState(out1) == ZERO); // line 1 independent of line 0
}

TEST_CASE("REGISTER shifts its value right on a clock edge") {
	// Preset the register and shift right one bit per edge: 0100 -> 0010 -> 0001.
	// shift_left driven low selects a right shift; carry_in low shifts in zeros.
	Circuit c;
	IDType reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "4");
	c.setGateParameter(reg, "CURRENT_VALUE", "4"); // 0100b

	auto drive = [&](const char *pin, int v) {
		IDType d = makeDriver(c, v), w = c.newWire();
		c.connectGateOutput(d, "OUT_0", w);
		c.connectGateInput(reg, pin, w);
	};
	drive("clear", 0);
	drive("set", 0);
	drive("load", 0);
	drive("count_enable", 0);
	drive("shift_enable", 1);
	drive("shift_left", 0); // 0 -> shift right
	drive("carry_in", 0);
	drive("clock_enable", 1);

	IDType dClk = makeDriver(c, 0), wClk = c.newWire();
	c.connectGateOutput(dClk, "OUT_0", wClk);
	c.connectGateInput(reg, "clock", wClk);

	IDType o0 = c.newWire(), o1 = c.newWire(), o2 = c.newWire(), o3 = c.newWire();
	c.connectGateOutput(reg, "OUT_0", o0);
	c.connectGateOutput(reg, "OUT_1", o1);
	c.connectGateOutput(reg, "OUT_2", o2);
	c.connectGateOutput(reg, "OUT_3", o3);
	auto value = [&]() {
		return (c.getWireState(o0) == ONE ? 1 : 0) + (c.getWireState(o1) == ONE ? 2 : 0) +
		       (c.getWireState(o2) == ONE ? 4 : 0) + (c.getWireState(o3) == ONE ? 8 : 0);
	};
	stepN(c, 3);
	REQUIRE(value() == 4);
	pulseClock(c, dClk); CHECK(value() == 2);
	pulseClock(c, dClk); CHECK(value() == 1);
	pulseClock(c, dClk); CHECK(value() == 0);
}

TEST_CASE("REGISTER synchronous clear zeroes the value on a clock edge") {
	// clear defaults to synchronous, so a preset value survives until the next
	// rising edge, then goes to 0.
	Circuit c;
	IDType reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "4");
	c.setGateParameter(reg, "CURRENT_VALUE", "5"); // 0101b

	auto drive = [&](const char *pin, int v) {
		IDType d = makeDriver(c, v), w = c.newWire();
		c.connectGateOutput(d, "OUT_0", w);
		c.connectGateInput(reg, pin, w);
	};
	drive("clear", 1);
	drive("set", 0);
	drive("load", 0);
	drive("count_enable", 0);
	drive("shift_enable", 0);
	drive("clock_enable", 1);

	IDType dClk = makeDriver(c, 0), wClk = c.newWire();
	c.connectGateOutput(dClk, "OUT_0", wClk);
	c.connectGateInput(reg, "clock", wClk);

	IDType o0 = c.newWire(), o1 = c.newWire(), o2 = c.newWire(), o3 = c.newWire();
	c.connectGateOutput(reg, "OUT_0", o0);
	c.connectGateOutput(reg, "OUT_1", o1);
	c.connectGateOutput(reg, "OUT_2", o2);
	c.connectGateOutput(reg, "OUT_3", o3);
	auto value = [&]() {
		return (c.getWireState(o0) == ONE ? 1 : 0) + (c.getWireState(o1) == ONE ? 2 : 0) +
		       (c.getWireState(o2) == ONE ? 4 : 0) + (c.getWireState(o3) == ONE ? 8 : 0);
	};
	stepN(c, 3);
	REQUIRE(value() == 5); // clear asserted but no edge yet -> value holds
	pulseClock(c, dClk);
	CHECK(value() == 0);   // edge applies the clear
}

TEST_CASE("JKFF synchronous clear waits for a clock edge") {
	// With SYNC_CLEAR, asserting clear does nothing until the next rising edge.
	Circuit c;
	IDType jk = c.newGate("JKFF");
	c.setGateParameter(jk, "SYNC_CLEAR", "true");

	IDType dJ = makeDriver(c, 1), dK = makeDriver(c, 0), dClk = makeDriver(c, 0), dClear = makeDriver(c, 0);
	IDType wJ = c.newWire(), wK = c.newWire(), wClk = c.newWire(), wClear = c.newWire(), wQ = c.newWire();
	c.connectGateOutput(dJ, "OUT_0", wJ);       c.connectGateInput(jk, "J", wJ);
	c.connectGateOutput(dK, "OUT_0", wK);       c.connectGateInput(jk, "K", wK);
	c.connectGateOutput(dClk, "OUT_0", wClk);   c.connectGateInput(jk, "clock", wClk);
	c.connectGateOutput(dClear, "OUT_0", wClear); c.connectGateInput(jk, "clear", wClear);
	c.connectGateOutput(jk, "Q", wQ);

	stepN(c, 3);
	pulseClock(c, dClk);
	REQUIRE(c.getWireState(wQ) == ONE); // J=1,K=0 set Q on the edge

	c.setGateParameter(dClear, "OUTPUT_NUM", "1");
	stepN(c, 5);
	CHECK(c.getWireState(wQ) == ONE);   // clear asserted, but no edge -> Q holds
	pulseClock(c, dClk);
	CHECK(c.getWireState(wQ) == ZERO);  // edge applies the sync clear
}

TEST_CASE("JKFF synchronous set waits for a clock edge") {
	// With SYNC_SET, asserting set does nothing until the next rising edge.
	Circuit c;
	IDType jk = c.newGate("JKFF");
	c.setGateParameter(jk, "SYNC_SET", "true");

	IDType dSet = makeDriver(c, 0), dClk = makeDriver(c, 0);
	IDType wSet = c.newWire(), wClk = c.newWire(), wQ = c.newWire();
	c.connectGateOutput(dSet, "OUT_0", wSet); c.connectGateInput(jk, "set", wSet);
	c.connectGateOutput(dClk, "OUT_0", wClk); c.connectGateInput(jk, "clock", wClk);
	c.connectGateOutput(jk, "Q", wQ);

	stepN(c, 3);
	REQUIRE(c.getWireState(wQ) == ZERO); // starts reset
	c.setGateParameter(dSet, "OUTPUT_NUM", "1");
	stepN(c, 5);
	CHECK(c.getWireState(wQ) == ZERO);   // set asserted, but no edge -> Q holds
	pulseClock(c, dClk);
	CHECK(c.getWireState(wQ) == ONE);    // edge applies the sync set
}

TEST_CASE("A REGISTER wired as a D flip-flop presets and resets asynchronously") {
	// The library's D flip-flops (AE_DFF_LOW and friends) are a 1-bit REGISTER
	// with these five params. SYNC_LOAD stays true -- D is captured on the edge --
	// while set and clear are asynchronous, and the two settings must not be read
	// off each other: folding them together is what made preset/reset wait for a
	// clock edge once (issue #34).
	Circuit c;
	IDType ff = c.newGate("REGISTER");
	c.setGateParameter(ff, "INPUT_BITS", "1");
	c.setGateParameter(ff, "NO_HOLD", "true");
	c.setGateParameter(ff, "SYNC_LOAD", "true");
	c.setGateParameter(ff, "SYNC_SET", "false");
	c.setGateParameter(ff, "SYNC_CLEAR", "false");

	IDType dD = makeDriver(c, 0), dClk = makeDriver(c, 0);
	IDType dSet = makeDriver(c, 0), dClear = makeDriver(c, 0);
	IDType wD = c.newWire(), wClk = c.newWire(), wSet = c.newWire(),
	       wClear = c.newWire(), wQ = c.newWire();
	c.connectGateOutput(dD, "OUT_0", wD);         c.connectGateInput(ff, "IN_0", wD);
	c.connectGateOutput(dClk, "OUT_0", wClk);     c.connectGateInput(ff, "clock", wClk);
	c.connectGateOutput(dSet, "OUT_0", wSet);     c.connectGateInput(ff, "set", wSet);
	c.connectGateOutput(dClear, "OUT_0", wClear); c.connectGateInput(ff, "clear", wClear);
	c.connectGateOutput(ff, "OUT_0", wQ);

	stepN(c, 5);
	REQUIRE(c.getWireState(wQ) == ZERO);

	// Preset with the clock parked low: Q goes high with no edge in sight.
	c.setGateParameter(dSet, "OUTPUT_NUM", "1");
	stepN(c, 5);
	CHECK(c.getWireState(wQ) == ONE);
	c.setGateParameter(dSet, "OUTPUT_NUM", "0");
	stepN(c, 5);
	CHECK(c.getWireState(wQ) == ONE); // releasing preset leaves Q where it was

	// Reset, likewise with no clock edge.
	c.setGateParameter(dClear, "OUTPUT_NUM", "1");
	stepN(c, 5);
	CHECK(c.getWireState(wQ) == ZERO);
	c.setGateParameter(dClear, "OUTPUT_NUM", "0");
	stepN(c, 5);

	// D is still synchronous: it only reaches Q on the rising edge.
	c.setGateParameter(dD, "OUTPUT_NUM", "1");
	stepN(c, 5);
	CHECK(c.getWireState(wQ) == ZERO);
	pulseClock(c, dClk);
	CHECK(c.getWireState(wQ) == ONE);
}

TEST_CASE("System time advances one unit per step") {
	Circuit c;
	CHECK(c.getSystemTime() == 0);
	stepN(c, 1);
	CHECK(c.getSystemTime() == 1);
	stepN(c, 9);
	CHECK(c.getSystemTime() == 10);
}

TEST_CASE("Deleting a gate mid-circuit is safe and stops driving") {
	Circuit c;
	IDType gate = c.newGate("AND");
	c.setGateParameter(gate, "INPUT_BITS", "2");
	IDType d0 = makeDriver(c, 1), d1 = makeDriver(c, 1);
	IDType w0 = c.newWire(), w1 = c.newWire(), wOut = c.newWire();
	c.connectGateOutput(d0, "OUT_0", w0);
	c.connectGateOutput(d1, "OUT_0", w1);
	c.connectGateInput(gate, "IN_0", w0);
	c.connectGateInput(gate, "IN_1", w1);
	c.connectGateOutput(gate, "OUT", wOut);
	stepN(c, 5);
	REQUIRE(c.getWireState(wOut) == ONE);

	c.deleteGate(gate);
	stepN(c, 5);
	CHECK(c.getWireState(wOut) == HI_Z); // no driver left on the output wire
}

TEST_CASE("Deleting a wire mid-circuit is safe") {
	// Tear a bridged wire out the way the GUI does (disconnect its endpoint,
	// then delete it) and keep stepping -- nothing may touch the freed wire.
	Circuit c;
	IDType node = c.newGate("NODE");
	IDType drv = makeDriver(c, 1);
	IDType wA = c.newWire(), wB = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wA);
	c.connectGateInput(node, "N_in0", wA);
	c.connectGateInput(node, "N_in1", wB);
	stepN(c, 5);
	REQUIRE(c.getWireState(wB) == ONE);

	c.disconnectGateInput(node, "N_in1");
	c.deleteWire(wB);
	stepN(c, 5);
	CHECK(c.getWireState(wA) == ONE); // surviving driven wire unaffected, no crash
}

TEST_CASE("Deleting a NODE mid-circuit is safe and stops bridging") {
	// Gate_NODE owns a junction it creates in its ctor and frees in its dtor;
	// deleting the gate must tear that junction down cleanly and drop the bridge.
	Circuit c;
	IDType node = c.newGate("NODE");
	IDType drv = makeDriver(c, 1);
	IDType wA = c.newWire(), wB = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wA);
	c.connectGateInput(node, "N_in0", wA);
	c.connectGateInput(node, "N_in1", wB);
	stepN(c, 5);
	REQUIRE(c.getWireState(wB) == ONE);

	c.deleteGate(node);
	stepN(c, 5);
	CHECK(c.getWireState(wB) == HI_Z); // bridge gone -> wB floats, no crash
}

TEST_CASE("Deleting a BUS_END mid-circuit is safe") {
	// BUS_END creates one junction per bus line; deleting it must free all of
	// them without leaving a dangling junction the next step would touch.
	Circuit c;
	IDType bus = c.newGate("BUS_END");
	c.setGateParameter(bus, "INPUT_BITS", "2");
	IDType d0 = makeDriver(c, 1), d1 = makeDriver(c, 1);
	IDType in0 = c.newWire(), in1 = c.newWire(), out0 = c.newWire(), out1 = c.newWire();
	c.connectGateOutput(d0, "OUT_0", in0);
	c.connectGateOutput(d1, "OUT_0", in1);
	c.connectGateInput(bus, "IN_0", in0);
	c.connectGateInput(bus, "IN_1", in1);
	c.connectGateInput(bus, "OUT_0", out0);
	c.connectGateInput(bus, "OUT_1", out1);
	stepN(c, 5);
	REQUIRE(c.getWireState(out0) == ONE);

	c.deleteGate(bus);
	stepN(c, 5);
	CHECK(c.getWireState(out0) == HI_Z); // both lines' junctions gone, no crash
}

TEST_CASE("A junction ref-counts duplicate wire connections") {
	// wireList is a multiset: a wire joined twice must be disconnected twice
	// before it truly leaves the junction's net.
	Circuit c;
	IDType j = c.newJunction(); // enabled by default
	IDType drv = makeDriver(c, 1);
	IDType wA = c.newWire(), wB = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wA);
	c.connectJunction(j, wA);
	c.connectJunction(j, wB);
	c.connectJunction(j, wB); // wB joined twice
	stepN(c, 5);
	REQUIRE(c.getWireState(wB) == ONE); // bridged to the driven wire

	c.disconnectJunction(j, wB); // one ref dropped -> still connected
	stepN(c, 5);
	CHECK(c.getWireState(wB) == ONE);

	c.disconnectJunction(j, wB); // second ref dropped -> off the net
	stepN(c, 5);
	CHECK(c.getWireState(wB) == HI_Z);
}

TEST_CASE("Deleting a junction directly is safe and unbridges its wires") {
	Circuit c;
	IDType j = c.newJunction();
	IDType drv = makeDriver(c, 1);
	IDType wA = c.newWire(), wB = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wA);
	c.connectJunction(j, wA);
	c.connectJunction(j, wB);
	stepN(c, 5);
	REQUIRE(c.getWireState(wB) == ONE);

	c.deleteJunction(j);
	stepN(c, 5);
	CHECK(c.getWireState(wB) == HI_Z); // bridge removed, no crash
}

TEST_CASE("Every declared gate param round-trips through set/getParameter") {
	// Each gate's paramSchema() must match its real setParameter/getParameter.
	Circuit c;
	for (const auto &entry : gateRegistry()) {
		GATE_PTR g = entry.second.create(&c);
		for (const ParamDescriptor &p : g->paramSchema()) {
			if (p.kind == ParamKind::FILE) continue;   // setting one reads or writes a file
			std::string v;
			switch (p.kind) {
			case ParamKind::INT:  v = "5"; break;
			case ParamKind::BITS: v = "3"; break;
			case ParamKind::BOOL: v = "true"; break;
			default:              v = "x"; break;
			}
			g->setParameter(p.name, v);
			INFO("gate " << entry.first << " param " << p.name);
			CHECK(g->getParameter(p.name) == v);
		}
	}
}

// ---------------------------------------------------------------------------
// Regression: a gate id that outlives its gate must not crash the simulation.
//
// Reported as a 0xC0000005 access violation on Windows, root-caused by hand
// disassembling the shipped 3.0.2 binary: Gate::updateGate ran with `this`
// null, faulting on the write to ourCircuit. The cause was gateList[id] --
// std::map::operator[] default-constructs a null shared_ptr for a missing key,
// inserts it, and hands it back to be dereferenced on the spot.
//
// These drive the public API into the states that produce a dangling id, and
// assert only that the engine keeps running. Before the fix each one faults.
// ---------------------------------------------------------------------------

TEST_CASE("deleting a gate mid-simulation does not crash the next step") {
	Circuit c;
	IDType drv = makeDriver(c, 1);
	IDType gate = c.newGate("AND");
	c.setGateParameter(gate, "INPUT_BITS", "2");
	c.connectGateOutput(drv, "OUT_0", 900);
	c.connectGateInput(gate, "IN_0", 900);
	stepN(c, 5);

	// Deleting touches gateUpdateList, gateList and the event queue in one go.
	c.deleteGate(gate);
	stepN(c, 5);   // used to dereference the deleted gate's id
	CHECK(true);
}

TEST_CASE("connecting to a gate that was never created is refused, not fatal") {
	Circuit c;
	// newGate reports failure for a type the registry does not know, rather
	// than handing back an id that names nothing.
	IDType bogus = c.newGate("NOT_A_REAL_GATE_TYPE");
	CHECK(bogus == ID_NONE);

	// The GUI can still ask to wire up an id the core never accepted.
	c.connectGateInput(12345, "IN_0", 901);
	c.connectGateOutput(12345, "OUT_0", 902);
	stepN(c, 5);
	CHECK(true);
}

TEST_CASE("a re-used gate id is refused rather than silently aliased") {
	Circuit c;
	IDType first = c.newGate("AND", 77);
	CHECK(first == 77);
	CHECK(c.newGate("OR", 77) == ID_NONE);
	stepN(c, 2);
}

TEST_CASE("deleting a gate that is queued for update leaves no dangling id") {
	Circuit c;
	IDType gate = c.newGate("AND");
	// setGateParameter puts the gate on gateUpdateList; deleting before the
	// next step is what strands the id.
	c.setGateParameter(gate, "INPUT_BITS", "2");
	c.deleteGate(gate);
	stepN(c, 3);
	CHECK(true);
}

TEST_CASE("no wire keeps a reference to a deleted gate") {
	// The invariant behind the crash: an id reaches the simulation through a
	// wire's output list, so a wire outliving a gate it names is the real
	// defect. deleteGate sweeps the wires rather than trusting the gate to
	// remember every wire it was ever on.
	Circuit c;
	IDType drv = makeDriver(c, 1);
	IDType a = c.newGate("AND");
	IDType b = c.newGate("AND");
	c.setGateParameter(a, "INPUT_BITS", "2");
	c.setGateParameter(b, "INPUT_BITS", "2");

	// One wire driving two gates, so the wire's output list holds both.
	c.connectGateOutput(drv, "OUT_0", 500);
	c.connectGateInput(a, "IN_0", 500);
	c.connectGateInput(b, "IN_0", 500);
	stepN(c, 3);

	c.deleteGate(a);

	// The wire must no longer name the deleted gate, and the survivor must be
	// untouched. Reading the wire's state is enough to walk its lists.
	stepN(c, 3);
	CHECK(c.getWireState(500) == ONE);

	c.deleteGate(b);
	c.deleteGate(drv);
	stepN(c, 3);
}

// The GUI re-sends a gate's whole parameter set on undo, including the ones
// that declare its pins, so declaring a pin that already exists must be a
// no-op. It used to reset the pin's wire, which cut the gate off from the
// circuit with no warning: the wires kept updating it, it kept reading
// nothing, and only reopening the file put it back.
TEST_CASE("re-sending INPUT_BITS to a wired gate keeps it wired") {
	Circuit c;
	IDType gate = c.newGate("OR");
	c.setGateParameter(gate, "INPUT_BITS", "2");
	IDType d0 = makeDriver(c, 0), d1 = makeDriver(c, 0);
	IDType w0 = c.newWire(), w1 = c.newWire(), wOut = c.newWire();
	c.connectGateOutput(d0, "OUT_0", w0);
	c.connectGateOutput(d1, "OUT_0", w1);
	c.connectGateInput(gate, "IN_0", w0);
	c.connectGateInput(gate, "IN_1", w1);
	c.connectGateOutput(gate, "OUT", wOut);
	stepN(c, 5);
	REQUIRE(c.getWireState(wOut) == ZERO);

	c.setGateParameter(gate, "INPUT_BITS", "2");
	c.setGateParameter(d0, "OUTPUT_NUM", "1");
	stepN(c, 5);
	CHECK(c.getWireState(wOut) == ONE);
}

TEST_CASE("re-sending INPUT_BITS to a wired register keeps its outputs") {
	// REGISTER declares its output bus from INPUT_BITS too, so the same resend
	// used to forget the output wire and the last value sent on it.
	Circuit c;
	IDType reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "1");
	c.setGateParameter(reg, "NO_HOLD", "true");
	c.setGateParameter(reg, "SYNC_LOAD", "true");
	IDType d = makeDriver(c, 1), clk = makeDriver(c, 0);
	IDType wD = c.newWire(), wClk = c.newWire(), wQ = c.newWire();
	c.connectGateOutput(d, "OUT_0", wD);
	c.connectGateOutput(clk, "OUT_0", wClk);
	c.connectGateInput(reg, "IN_0", wD);
	c.connectGateInput(reg, "clock", wClk);
	c.connectGateOutput(reg, "OUT_0", wQ);
	stepN(c, 3);
	pulseClock(c, clk);
	REQUIRE(c.getWireState(wQ) == ONE);

	c.setGateParameter(reg, "INPUT_BITS", "1");
	c.setGateParameter(d, "OUTPUT_NUM", "0");
	stepN(c, 3);
	pulseClock(c, clk);
	CHECK(c.getWireState(wQ) == ZERO);
}

TEST_CASE("moving a gate output to another wire releases the old wire") {
	// The old wire kept the output as a driver, frozen at the last value it
	// was sent, so it would show that value for the rest of the session.
	Circuit c;
	IDType drv = makeDriver(c, 1);
	IDType wA = c.newWire(), wB = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wA);
	stepN(c, 3);
	REQUIRE(c.getWireState(wA) == ONE);

	c.connectGateOutput(drv, "OUT_0", wB);
	stepN(c, 3);
	CHECK(c.getWireState(wA) == HI_Z);
	CHECK(c.getWireState(wB) == ONE);
}

TEST_CASE("moving a gate input to another wire stops it following the old one") {
	Circuit c;
	IDType buf = c.newGate("BUFFER");
	c.setGateParameter(buf, "INPUT_BITS", "1");
	IDType dA = makeDriver(c, 1), dB = makeDriver(c, 0);
	IDType wA = c.newWire(), wB = c.newWire(), wOut = c.newWire();
	c.connectGateOutput(dA, "OUT_0", wA);
	c.connectGateOutput(dB, "OUT_0", wB);
	c.connectGateInput(buf, "IN_0", wA);
	c.connectGateOutput(buf, "OUT_0", wOut);
	stepN(c, 3);
	REQUIRE(c.getWireState(wOut) == ONE);

	c.connectGateInput(buf, "IN_0", wB);
	stepN(c, 3);
	CHECK(c.getWireState(wOut) == ZERO);
	c.setGateParameter(dA, "OUTPUT_NUM", "0");
	c.setGateParameter(dA, "OUTPUT_NUM", "1");
	stepN(c, 3);
	CHECK(c.getWireState(wOut) == ZERO);
}

TEST_CASE("connecting to an existing wire reports that wire's id") {
	Circuit c;
	IDType drv = makeDriver(c, 1);
	IDType w = c.newWire(42);   // not 0, which is what a miss used to return
	CHECK(c.connectGateOutput(drv, "OUT_0", w) == w);
	IDType buf = c.newGate("BUFFER");
	c.setGateParameter(buf, "INPUT_BITS", "1");
	CHECK(c.connectGateInput(buf, "IN_0", w) == w);
	CHECK(c.connectGateInput(buf, "ENABLE_0", 777) == 777);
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

// A gate starts out believing its output is HI_Z, and that is what a wire
// attached to it must hold. The wire used to start at UNKNOWN, and an output
// whose first value was HI_Z (a disabled tri-state buffer) saw nothing to
// send, so a bus with such a buffer on it read UNKNOWN whenever every other
// driver let go. Loading the file afresh happened to avoid it.
TEST_CASE("a never-driven output leaves its wire at HI_Z") {
	Circuit c;
	IDType bus = c.newWire();
	IDType a = makeDriver(c, 1);
	c.connectGateOutput(a, "OUT_0", bus);
	stepN(c, 3);
	REQUIRE(c.getWireState(bus) == ONE);

	// A tri-state buffer added to the running circuit, its enable already low.
	IDType en = makeDriver(c, 0), in = makeDriver(c, 1);
	IDType wEn = c.newWire(), wIn = c.newWire();
	c.connectGateOutput(en, "OUT_0", wEn);
	c.connectGateOutput(in, "OUT_0", wIn);
	stepN(c, 3);
	IDType buf = c.newGate("BUFFER");
	c.setGateParameter(buf, "INPUT_BITS", "1");
	c.setGateOutputParameter(buf, "OUT_0", "E_INPUT", "ENABLE_0");
	c.connectGateInput(buf, "ENABLE_0", wEn);
	c.connectGateInput(buf, "IN_0", wIn);
	c.connectGateOutput(buf, "OUT_0", bus);
	stepN(c, 3);
	CHECK(c.getWireState(bus) == ONE);

	c.deleteGate(a);
	stepN(c, 3);
	CHECK(c.getWireState(bus) == HI_Z);
}

TEST_CASE("events past the per-step cap are applied later, not lost") {
	// One driver fanning out to more buffers than one step will process.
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

TEST_CASE("connecting a junction pin to the wire it already holds does not double-link it") {
	Circuit c;
	IDType node = c.newGate("NODE");
	IDType drv = makeDriver(c, 1);
	IDType w1 = c.newWire(), w2 = c.newWire();
	c.connectGateOutput(drv, "OUT_0", w1);
	c.connectGateInput(node, "N_in0", w1);
	c.connectGateInput(node, "N_in1", w2);
	c.connectGateInput(node, "N_in1", w2);   // again, as a re-sent connect would
	stepN(c, 3);
	REQUIRE(c.getWireState(w2) == ONE);

	c.disconnectGateInput(node, "N_in1");
	stepN(c, 3);
	CHECK(c.getWireState(w2) == HI_Z);
}

TEST_CASE("renaming a FROM carries a wire on two of its pins to the new net") {
	Circuit c;
	IDType from = c.newGate("FROM"), to = c.newGate("TO");
	c.setGateParameter(from, "JUNCTION_ID", "A");
	c.setGateParameter(to, "JUNCTION_ID", "A");
	IDType drv = makeDriver(c, 1);
	IDType wSrc = c.newWire(), w = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wSrc);
	c.connectGateInput(to, "IN_0", wSrc);
	c.connectGateInput(from, "IN_0", w);
	c.connectGateInput(from, "IN_1", w);
	stepN(c, 3);
	REQUIRE(c.getWireState(w) == ONE);

	c.setGateParameter(from, "JUNCTION_ID", "B");
	stepN(c, 3);
	CHECK(c.getWireState(w) == HI_Z);
}

// The schema is what typed validation would check a gate's params against, so
// every param the shipped library sends must be in it, or validation would
// refuse the library's own flip-flops. Read straight from the library file.
TEST_CASE("every logic param in the gate library is in its gate's schema") {
	std::ifstream in(GATEDEFS_PATH);
	REQUIRE(in.is_open());
	Circuit c;
	std::string line, logicType;
	int checked = 0;
	auto between = [](const std::string &s, const char *open, const char *close) {
		size_t a = s.find(open);
		if (a == std::string::npos) return std::string();
		a += std::string(open).size();
		size_t b = s.find(close, a);
		return b == std::string::npos ? std::string() : s.substr(a, b - a);
	};
	while (std::getline(in, line)) {
		if (line.find("<gate>") != std::string::npos) logicType.clear();
		std::string t = between(line, "<logic_type>", "</logic_type>");
		if (!t.empty()) logicType = t;
		std::string p = between(line, "<logic_param>", "</logic_param>");
		if (p.empty() || logicType.empty()) continue;
		std::string name = p.substr(0, p.find(' '));
		auto reg = gateRegistry().find(logicType);
		REQUIRE_MESSAGE(reg != gateRegistry().end(), "unknown logic type " << logicType);
		bool listed = false;
		for (const ParamDescriptor &d : reg->second.create(&c)->paramSchema())
			if (d.name == name) listed = true;
		INFO("logic type " << logicType << " param " << name);
		CHECK(listed);
		checked++;
	}
	CHECK(checked > 100);
}

// Widths arrive from .cdl files as text. "-1" through operator>> became
// ULONG_MAX and hung the load declaring pins; so did any huge value.
TEST_CASE("width params clamp instead of hanging") {
	Circuit c;
	IDType andG = c.newGate("AND");
	c.setGateParameter(andG, "INPUT_BITS", "-1");
	CHECK(c.getGateParameter(andG, "INPUT_BITS") == "0");
	c.setGateParameter(andG, "INPUT_BITS", "4294967296");
	CHECK(c.getGateParameter(andG, "INPUT_BITS") == "32");
	c.setGateParameter(andG, "INPUT_BITS", "abc");
	CHECK(c.getGateParameter(andG, "INPUT_BITS") == "0");

	IDType dec = c.newGate("DECODER");
	c.setGateParameter(dec, "INPUT_BITS", "64");
	CHECK(c.getGateParameter(dec, "INPUT_BITS") == "12");

	IDType ram = c.newGate("RAM");
	c.setGateParameter(ram, "DATA_BITS", "-3");
	CHECK(c.getGateParameter(ram, "DATA_BITS") == "0");
	c.setGateParameter(ram, "ADDRESS_BITS", "99999999999");
	CHECK(c.getGateParameter(ram, "ADDRESS_BITS") == "32");

	IDType drv = c.newGate("DRIVER");
	c.setGateParameter(drv, "OUTPUT_BITS", "-1");
	CHECK(c.getGateParameter(drv, "OUTPUT_BITS") == "0");
}

// A gate can be evaluated before its width arrives, or a file can say 0.
// These read index -1 (ADDER, REGISTER shift) or turned log(0) into an
// integer (PRI_ENCODER). Under ASan/UBSan the old code fails here.
TEST_CASE("zero-width gates survive evaluation") {
	struct Poke { const char *type; std::vector<const char *> pins; };
	for (const Poke &p : std::vector<Poke>{
	         { "ADDER", { "carry_in" } },
	         { "PRI_ENCODER", { "ENABLE" } },
	         { "DECODER", { "ENABLE" } },
	         { "COMPARE", { "in_A_equal_B" } },
	         { "REGISTER", { "shift_enable", "carry_in", "clock" } } }) {
		INFO(p.type);
		Circuit c;
		IDType g = c.newGate(p.type);
		c.setGateParameter(g, "INPUT_BITS", "0");
		IDType hi = makeDriver(c, 1), clk = makeDriver(c, 0);
		IDType wHi = c.newWire(), wClk = c.newWire();
		c.connectGateOutput(hi, "OUT_0", wHi);
		c.connectGateOutput(clk, "OUT_0", wClk);
		for (const char *pin : p.pins)
			c.connectGateInput(g, pin, std::string(pin) == "clock" ? wClk : wHi);
		stepN(c, 3);
		pulseClock(c, clk);
		CHECK(c.getGateParameter(g, "INPUT_BITS") == "0");
	}
}

// XNOR is inverted parity at any width, so a one-input one is a NOT gate
// instead of a read past the end of its inputs.
TEST_CASE("EQUIVALENCE is inverted parity at any width") {
	auto xnor = [](std::vector<int> in) {
		Circuit c;
		IDType g = c.newGate("EQUIVALENCE");
		c.setGateParameter(g, "INPUT_BITS", std::to_string(in.size()));
		IDType wOut = c.newWire();
		c.connectGateOutput(g, "OUT", wOut);
		for (size_t i = 0; i < in.size(); i++) {
			IDType d = makeDriver(c, in[i]), w = c.newWire();
			c.connectGateOutput(d, "OUT_0", w);
			c.connectGateInput(g, "IN_" + std::to_string(i), w);
		}
		stepN(c, 5);
		return c.getWireState(wOut);
	};
	CHECK(xnor({ 1 }) == ZERO);
	CHECK(xnor({ 0 }) == ONE);
	CHECK(xnor({ 1, 1, 1 }) == ZERO);
	CHECK(xnor({ 1, 1, 0 }) == ONE);
}

// MAX_COUNT is free text; at ULONG_MAX, maxCount + 1 wrapped to zero and the
// up-count divided by it (SIGFPE on x86).
TEST_CASE("REGISTER counts up with MAX_COUNT at ULONG_MAX") {
	Circuit c;
	IDType reg = c.newGate("REGISTER");
	c.setGateParameter(reg, "INPUT_BITS", "4");
	c.setGateParameter(reg, "MAX_COUNT", "18446744073709551615");
	IDType en = makeDriver(c, 1), clk = makeDriver(c, 0);
	IDType wEn = c.newWire(), wClk = c.newWire();
	c.connectGateOutput(en, "OUT_0", wEn);
	c.connectGateOutput(clk, "OUT_0", wClk);
	c.connectGateInput(reg, "count_enable", wEn);
	c.connectGateInput(reg, "clock", wClk);
	stepN(c, 3);
	for (int i = 0; i < 3; i++) pulseClock(c, clk);
	CHECK(c.getGateParameter(reg, "CURRENT_VALUE") == "3");
}

namespace {
struct RamProbe : Circuit {
	struct Peek : Gate_RAM {
		static size_t words(Gate *g) { return (static_cast<Gate_RAM *>(g)->*(&Peek::memory)).size(); }
	};
	size_t words(IDType id) { return Peek::words(getGate(id).get()); }
};
} // namespace

// Reading used memory[], which made an entry for every address read, so a
// counter sweeping the address bus grew memory without bound, and every
// entry was saved with the circuit.
TEST_CASE("RAM reads do not create memory entries") {
	RamProbe c;
	IDType ram = c.newGate("RAM");
	c.setGateParameter(ram, "ADDRESS_BITS", "3");
	c.setGateParameter(ram, "DATA_BITS", "4");
	IDType we = makeDriver(c, 0), wWe = c.newWire();
	c.connectGateOutput(we, "OUT_0", wWe);
	c.connectGateInput(ram, "write_enable", wWe);
	IDType addr = c.newGate("DRIVER");
	c.setGateParameter(addr, "OUTPUT_BITS", "3");
	for (int i = 0; i < 3; i++) {
		IDType w = c.newWire();
		c.connectGateOutput(addr, "OUT_" + std::to_string(i), w);
		c.connectGateInput(ram, "ADDRESS_" + std::to_string(i), w);
	}
	for (int a = 0; a < 8; a++) {
		c.setGateParameter(addr, "OUTPUT_NUM", std::to_string(a));
		stepN(c, 3);
		CHECK(c.getGateParameter(ram, "Address:" + std::to_string(a)) == "0");
	}
	CHECK(c.words(ram) == 0);
}

namespace {
// Load `hex` into a fresh 8-bit RAM whose address 0 already holds 5, and return the RAM.
IDType loadIntelHex(Circuit &c, const std::string &hex) {
	IDType ram = c.newGate("RAM");
	c.setGateParameter(ram, "ADDRESS_BITS", "17");
	c.setGateParameter(ram, "DATA_BITS", "8");
	c.setGateParameter(ram, "Address:0", "5");
	const char *path = "intel_hex_test.hex";
	{ std::ofstream(path) << hex; }
	c.setGateParameter(ram, "READ_FILE", path);
	std::remove(path);
	return ram;
}
} // namespace

// The importer ignored checksums, stopped at any record but data/EOF after
// clearing memory, and read garbage digits from truncated records.
TEST_CASE("Intel HEX import validates the whole file before loading") {
	Circuit c;
	SUBCASE("data records load, CRLF and blank lines tolerated") {
		IDType ram = loadIntelHex(c, ":02000200ABCD84\r\n\r\n:00000001FF\r\n");
		CHECK(c.getGateParameter(ram, "Address:0") == "0");
		CHECK(c.getGateParameter(ram, "Address:2") == "171");
		CHECK(c.getGateParameter(ram, "Address:3") == "205");
	}
	SUBCASE("extended linear address offsets later data") {
		IDType ram = loadIntelHex(c, ":020000040000FA\n:01000000AB54\n:020000040001F9\n:01000100CD31\n:00000001FF\n");
		CHECK(c.getGateParameter(ram, "Address:0") == "171");
		CHECK(c.getGateParameter(ram, "Address:65537") == "205");
	}
	SUBCASE("extended segment address offsets later data") {
		IDType ram = loadIntelHex(c, ":020000021000EC\n:01000000AB54\n:00000001FF\n");
		CHECK(c.getGateParameter(ram, "Address:65536") == "171");
	}
	SUBCASE("segment offsets wrap within the 64K segment") {
		IDType ram = loadIntelHex(c, ":020000021000EC\n:02FFFF00ABCD88\n:00000001FF\n");
		CHECK(c.getGateParameter(ram, "Address:131071") == "171");
		CHECK(c.getGateParameter(ram, "Address:65536") == "205");
		CHECK(c.getGateParameter(ram, "Address:131072") == "0");
	}
	SUBCASE("linear addresses wrap at 4G") {
		IDType ram = loadIntelHex(c, ":02000004FFFFFC\n:02FFFF00ABCD88\n:00000001FF\n");
		CHECK(c.getGateParameter(ram, "Address:4294967295") == "171");
		CHECK(c.getGateParameter(ram, "Address:0") == "205");
		CHECK(c.getGateParameter(ram, "Address:4294967296") == "0");
	}
	SUBCASE("start address records are ignored") {
		IDType ram = loadIntelHex(c, ":0400000500001234B1\n:01000000AB54\n:00000001FF\n");
		CHECK(c.getGateParameter(ram, "Address:0") == "171");
	}
	auto rejected = [&](const std::string &hex) {
		IDType ram = loadIntelHex(c, hex);
		return c.getGateParameter(ram, "Address:0") == "5" && c.getGateParameter(ram, "Address:1") == "0";
	};
	SUBCASE("bad checksum") { CHECK(rejected(":01000000AB00\n:00000001FF\n")); }
	SUBCASE("truncated record") { CHECK(rejected(":02000000A\n:00000001FF\n")); }
	SUBCASE("file ends inside a record") { CHECK(rejected(":02000000A")); }
	SUBCASE("non-hex digit") { CHECK(rejected(":01000000AG54\n:00000001FF\n")); }
	SUBCASE("length disagrees with data") { CHECK(rejected(":02000000AB53\n:00000001FF\n")); }
	SUBCASE("missing EOF record") { CHECK(rejected(":02000000ABCD86\n")); }
	SUBCASE("error after valid data commits nothing") { CHECK(rejected(":02000000ABCD86\n:01000000AB00\n:00000001FF\n")); }
	SUBCASE("unsupported record type") { CHECK(rejected(":02000000ABCD86\n:00000006FA\n:00000001FF\n")); }
	SUBCASE("missing colon") { CHECK(rejected("01000000AB54\n:00000001FF\n")); }
	SUBCASE("EOF record with payload") { CHECK(rejected(":0100000100FE\n")); }
	SUBCASE("start address record without address") { CHECK(rejected(":00000003FD\n:00000001FF\n")); }
	SUBCASE("extended address with nonzero offset") { CHECK(rejected(":020001040001F8\n:00000001FF\n")); }
	SUBCASE("records after EOF") { CHECK(rejected(":00000001FF\n:01000000AB00\n")); }
	SUBCASE("duplicate EOF") { CHECK(rejected(":00000001FF\n:00000001FF\n")); }
}
