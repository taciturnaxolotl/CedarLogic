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

#include "test_helpers.h"

namespace {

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

// One wire driven by two sources, each 'X' (a buffer reading a floating input,
// so actively UNKNOWN), 'Z' (a tri-state buffer disabled), '0' or '1'.
// An UNKNOWN driver used to lose to a known one, hiding a possible fight.
TEST_CASE("a wire resolves its drivers in four-state order") {
	auto resolve = [](char a, char b) {
		Circuit c;
		IDType w = c.newWire();
		for (char kind : { a, b }) {
			if (kind == '0' || kind == '1') {
				c.connectGateOutput(makeDriver(c, kind - '0'), "OUT_0", w);
				continue;
			}
			IDType buf = c.newGate("BUFFER");
			c.setGateParameter(buf, "INPUT_BITS", "1");
			if (kind == 'Z') {
				IDType en = makeDriver(c, 0), wEn = c.newWire(), in = makeDriver(c, 1), wIn = c.newWire();
				c.connectGateOutput(en, "OUT_0", wEn);
				c.connectGateOutput(in, "OUT_0", wIn);
				c.setGateOutputParameter(buf, "OUT_0", "E_INPUT", "ENABLE_0");
				c.connectGateInput(buf, "ENABLE_0", wEn);
				c.connectGateInput(buf, "IN_0", wIn);
			}
			c.connectGateOutput(buf, "OUT_0", w);
		}
		stepN(c, 5);
		return c.getWireState(w);
	};
	CHECK(resolve('X', '0') == UNKNOWN);
	CHECK(resolve('X', '1') == UNKNOWN);
	CHECK(resolve('Z', '0') == ZERO);
	CHECK(resolve('Z', '1') == ONE);
	CHECK(resolve('0', '1') == CONFLICT);
	CHECK(resolve('Z', 'Z') == HI_Z);
	CHECK(resolve('X', 'Z') == UNKNOWN);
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

// At 32 bits the sum was taken in unsigned long, which is 32 bits on Windows,
// so a carry made only by carry_in was lost (the old fix-up ignored carry_in).
TEST_CASE("a 32-bit ADDER carries out of 0xFFFFFFFF + 0 + carry_in") {
	Circuit c;
	IDType add = c.newGate("ADDER");
	c.setGateParameter(add, "INPUT_BITS", "32");
	IDType a = c.newGate("DRIVER"), b = c.newGate("DRIVER"), cin = makeDriver(c, 1);
	c.setGateParameter(a, "OUTPUT_BITS", "32");
	c.setGateParameter(a, "OUTPUT_NUM", "4294967295");
	c.setGateParameter(b, "OUTPUT_BITS", "32");
	c.setGateParameter(b, "OUTPUT_NUM", "0");
	for (int i = 0; i < 32; i++) {
		IDType wa = c.newWire(), wb = c.newWire();
		c.connectGateOutput(a, "OUT_" + std::to_string(i), wa);
		c.connectGateInput(add, "IN_" + std::to_string(i), wa);
		c.connectGateOutput(b, "OUT_" + std::to_string(i), wb);
		c.connectGateInput(add, "IN_B_" + std::to_string(i), wb);
	}
	IDType wCin = c.newWire(), wCout = c.newWire(), wTop = c.newWire();
	c.connectGateOutput(cin, "OUT_0", wCin);
	c.connectGateInput(add, "carry_in", wCin);
	c.connectGateOutput(add, "carry_out", wCout);
	c.connectGateOutput(add, "OUT_31", wTop);
	stepN(c, 5);
	CHECK(c.getWireState(wTop) == ZERO);
	CHECK(c.getWireState(wCout) == ONE);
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

// A new junction gate starts with an empty name before joining "NONE", and
// leaving that never-joined empty name took a use off a real net named "",
// deleting it under the gates that were on it.
TEST_CASE("a new junction gate leaves an empty-named net alone") {
	Circuit c;
	IDType from = c.newGate("FROM");
	c.setGateParameter(from, "JUNCTION_ID", "");
	IDType drv = makeDriver(c, 1), wSrc = c.newWire(), wDst = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wSrc);
	c.connectGateInput(from, "IN", wSrc);
	stepN(c, 3);

	IDType to = c.newGate("TO");
	c.setGateParameter(to, "JUNCTION_ID", "");
	c.connectGateInput(to, "IN", wDst);
	stepN(c, 5);
	CHECK(c.getWireState(wDst) == ONE);

	// Both gates count as users: removing one must leave the other's net in place.
	IDType other = c.newGate("TO"), wOther = c.newWire();
	c.setGateParameter(other, "JUNCTION_ID", "");
	c.connectGateInput(other, "IN", wOther);
	c.deleteGate(to);
	stepN(c, 5);
	CHECK(c.getWireState(wOther) == ONE);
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

// Re-sending the current name must be a no-op, not a leave that deletes the
// net (its only user) before rejoining a fresh, unlinked one.
TEST_CASE("re-sending a junction's own name keeps its net") {
	Circuit c;
	IDType node = c.newGate("FROM");
	c.setGateParameter(node, "JUNCTION_ID", "A");
	IDType drv = makeDriver(c, 1), wSrc = c.newWire(), w = c.newWire();
	c.connectGateOutput(drv, "OUT_0", wSrc);
	c.connectGateInput(node, "IN_0", wSrc);
	c.connectGateInput(node, "IN_1", w);
	stepN(c, 3);
	REQUIRE(c.getWireState(w) == ONE);
	c.setGateParameter(node, "JUNCTION_ID", "A");
	stepN(c, 3);
	CHECK(c.getWireState(w) == ONE);
}

// The schema is what typed validation would check a gate's params against, so
// every param the shipped library sends must be in it, or validation would
// refuse the library's own flip-flops. Read straight from the library file.
TEST_CASE("every logic param in the gate library is in its gate's schema") {
	Circuit c;
	int checked = 0;
	for (const LibraryGate &g : readGateLibrary(GATEDEFS_PATH)) {
		if (g.logicType.empty()) continue;
		auto reg = gateRegistry().find(g.logicType);
		REQUIRE_MESSAGE(reg != gateRegistry().end(), "unknown logic type " << g.logicType);
		vector<ParamDescriptor> schema = reg->second.create(&c)->paramSchema();
		for (const auto &param : g.logicParams) {
			bool listed = false;
			for (const ParamDescriptor &d : schema)
				if (d.name == param.first) listed = true;
			INFO("logic type " << g.logicType << " param " << param.first);
			CHECK(listed);
			checked++;
		}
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
