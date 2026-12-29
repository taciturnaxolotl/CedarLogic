// Behavioral tests for the RAM gate and its memory file import.
#include <doctest/doctest.h>

#include "logic_circuit.h"
#include "logic_values.h"
#include "test_helpers.h"
#include <cstdio>
#include <fstream>
#include <string>

namespace {
struct RamProbe : Circuit {
	struct Peek : Gate_RAM {
		static size_t words(Gate *g) { return (static_cast<Gate_RAM *>(g)->*(&Peek::memory)).size(); }
	};
	size_t words(IDType id) { return Peek::words(getGate(id).get()); }
};
} // namespace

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
		// unsigned long is 32 bits on Windows, so this address doesn't exist there.
		if (sizeof(unsigned long) > 4)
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
