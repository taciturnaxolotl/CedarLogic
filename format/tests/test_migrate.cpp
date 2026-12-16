#include <doctest/doctest.h>

#include "circuit_file_io.hpp"
#include "migrate.hpp"

using namespace cl;

static GateInstance gate(const std::string &uuid, const std::string &lib,
                         std::vector<Param> params = {}) {
	GateInstance g;
	g.uuid = uuid;
	g.libName = lib;
	g.params = std::move(params);
	return g;
}

// A one-segment wire landing a single pin of a gate — enough to exercise the
// connection-aware handlers.
static WireInstance wireOn(const std::string &gateUuid, const std::string &pin) {
	WireInstance w;
	w.ids = { "1" };
	WireSegment s;
	s.id = "0";
	s.connects = { { gateUuid, pin } };
	w.segments = { s };
	return w;
}

static const MigrationNotice *noticeFor(const std::vector<MigrationNotice> &ns,
                                        const std::string &uuid) {
	for (const MigrationNotice &n : ns)
		if (n.gateUuid == uuid) return &n;
	return nullptr;
}

TEST_CASE("Deprecated gates are renamed and reported; the silent alias stays quiet") {
	CircuitFile cf;
	Page pg;
	pg.gates = { gate("a", "AA_DFF"), gate("b", "BA_JKFF"), gate("c", "BA_JKFF_NT"),
	             gate("d", "AM_RAM_16x16_Single_Port"), gate("e", "AA_AND2") };
	cf.pages.push_back(pg);

	std::vector<MigrationNotice> ns = migrate(cf);

	// libNames rewritten in place
	CHECK(cf.pages[0].gates[0].libName == "AE_DFF_LOW");
	CHECK(cf.pages[0].gates[1].libName == "BE_JKFF_LOW");
	CHECK(cf.pages[0].gates[2].libName == "BE_JKFF_LOW_NT");
	CHECK(cf.pages[0].gates[3].libName == "AM_RAM_16x16");
	CHECK(cf.pages[0].gates[4].libName == "AA_AND2"); // untouched

	CHECK(ns.size() == 4); // the AND gate produced nothing

	// The three flip-flops are behavior-changing warnings; all auto-fixed.
	for (const char *uuid : { "a", "b", "c" }) {
		const MigrationNotice *n = noticeFor(ns, uuid);
		REQUIRE(n != nullptr);
		CHECK(n->severity == Severity::Warning);
		CHECK(n->autoFixed == true);
	}
	// The RAM rename is a silent info alias.
	const MigrationNotice *ram = noticeFor(ns, "d");
	REQUIRE(ram != nullptr);
	CHECK(ram->severity == Severity::Info);
	CHECK(ram->libName == "AM_RAM_16x16");
}

TEST_CASE("A 3-bit decoder with no wire on the doomed output is corrected silently") {
	// The core fixes the width regardless; the migration only speaks up on data
	// loss. Real circuits carry many such decoders, so the safe case must be quiet.
	CircuitFile cf;
	Page pg;
	pg.gates = { gate("dec", "BE_DECODER_3x8", { { "INPUT_BITS", "3", false } }) };
	pg.wires.push_back(wireOn("dec", "OUT_0")); // wired to a surviving output
	cf.pages.push_back(pg);

	CHECK(migrate(cf).empty());
}

TEST_CASE("A 3-bit decoder with a wire on OUT_8 warns and is not auto-fixed") {
	CircuitFile cf;
	Page pg;
	pg.gates = { gate("dec", "BE_DECODER_3x8", { { "INPUT_BITS", "3", false } }) };
	pg.wires.push_back(wireOn("dec", "OUT_8")); // this output vanishes after the fix
	cf.pages.push_back(pg);

	std::vector<MigrationNotice> ns = migrate(cf);
	REQUIRE(ns.size() == 1);
	CHECK(ns[0].severity == Severity::Warning);
	CHECK(ns[0].autoFixed == false);
	CHECK(ns[0].summary.find("OUT_8") != std::string::npos);
}

TEST_CASE("2x4 and 4x16 decoders are unaffected (buggy and fixed widths coincide)") {
	CircuitFile cf;
	Page pg;
	pg.gates = { gate("d2", "BA_DECODER_2x4", { { "INPUT_BITS", "2", false } }),
	             gate("d4", "BI_DECODER_4x16", { { "INPUT_BITS", "4", false } }) };
	cf.pages.push_back(pg);

	CHECK(migrate(cf).empty());
}

TEST_CASE("loadCircuit reads a legacy v1 file and returns migration notices") {
	const std::string v1 =
	    "<circuit><page 0>"
	    "<gate><ID>0</ID><type>AA_DFF</type><position>0,0</position>"
	    "<gparam>angle 0.0</gparam></gate>"
	    "<gate><ID>1</ID><type>BE_DECODER_3x8</type><position>10,0</position>"
	    "<lparam>INPUT_BITS 3</lparam></gate>"
	    "<wire><ID>5</ID><shape><hsegment><points>0,0,10,0</points>"
	    "<connection><GID>1</GID><name>OUT_8</name></connection>"
	    "</hsegment></shape></wire>"
	    "</page 0></circuit>";

	LoadResult r = loadCircuit(v1);
	CHECK(r.source == SourceFormat::XmlV1);
	CHECK(r.file.pages.size() == 1);
	CHECK(r.file.pages[0].gates[0].libName == "AE_DFF_LOW"); // migrated in place

	const MigrationNotice *dff = noticeFor(r.notices, "0");
	REQUIRE(dff != nullptr);
	CHECK(dff->severity == Severity::Warning);

	const MigrationNotice *dec = noticeFor(r.notices, "1");
	REQUIRE(dec != nullptr);
	CHECK(dec->severity == Severity::Warning); // OUT_8 is wired
	CHECK(dec->autoFixed == false);
}

TEST_CASE("loadCircuit passes a v3 document through without migrating") {
	// Minimal valid v3 doc with a decoder that would trip the legacy handler if run.
	const std::string v3 =
	    "(cedarlogic (version 3) (generator \"t\")"
	    " (page 0 (gate \"BE_DECODER_3x8\" (uuid \"7\") (at 0 0) (angle 0)"
	    " (lparam \"INPUT_BITS\" \"3\"))))";
	LoadResult r = loadCircuit(v3);
	CHECK(r.source == SourceFormat::SexprV3);
	CHECK(r.notices.empty());
}

// A label param carrying `label`, in a minimal v3 document.
static std::string loadedLabel(const std::string &label) {
	const std::string v3 =
	    "(cedarlogic (version 3) (generator \"t\")"
	    " (page 0 (gate \"AA_LABEL\" (uuid \"1\") (at 0 0) (angle 0)"
	    " (gparam \"LABEL_TEXT\" \"" + label + "\"))))";
	return loadCircuit(v3).file.pages.at(0).gates.at(0).params.at(0).value;
}

TEST_CASE("Labels saved as Windows-1252 are read back as UTF-8") {
	CHECK(loadedLabel("plain") == "plain");
	CHECK(loadedLabel("caf\xC3\xA9 \xE2\x82\xAC") == "caf\xC3\xA9 \xE2\x82\xAC"); // valid UTF-8 untouched
	CHECK(loadedLabel("caf\xE9") == "caf\xC3\xA9");                                 // 0xE9 -> U+00E9
	CHECK(loadedLabel("\x80\x99\x9F") == "\xE2\x82\xAC\xE2\x84\xA2\xC5\xB8");      // euro, trade mark, Y diaeresis
	CHECK(loadedLabel("\x81") == "\xC2\x81");                                          // unassigned byte keeps its code point
	CHECK(loadedLabel("\xC3\x28") == "\xC3\x83(");                                     // broken UTF-8 is 1252 too
	CHECK(loadedLabel("\xED\xA0\x80") == "\xC3\xAD\xC2\xA0\xE2\x82\xAC");             // a surrogate is not valid UTF-8

	const std::string v1 =
	    "<circuit><page 0><gate><ID>0</ID><type>AA_LABEL</type><position>0,0</position>"
	    "<gparam>LABEL_TEXT Stra\xDF" "e</gparam></gate></page 0></circuit>";
	const LoadResult r = loadCircuit(v1);
	bool found = false;
	for (const Param &p : r.file.pages.at(0).gates.at(0).params)
		if (p.name == "LABEL_TEXT") { found = true; CHECK(p.value == "Stra\xC3\x9F" "e"); }
	CHECK(found);
}

TEST_CASE("An absurd INPUT_BITS does not reach the shift") {
	// 1 << 31 is undefined behavior, and in practice went negative and flagged
	// nearly every output. INPUT_BITS comes straight from the file, unbounded.
	const std::string v3 =
	    "(cedarlogic (version 3) (generator \"t\")"
	    " (page 0 (gate \"BE_DECODER_3x8\" (uuid \"1\") (at 0 0) (angle 0)"
	    " (lparam \"INPUT_BITS\" \"31\"))))";
	CircuitFile cf = readCircuitFile(v3);
	CHECK(migrate(cf).empty());

	CircuitFile huge = readCircuitFile(
	    "(cedarlogic (version 3) (generator \"t\")"
	    " (page 0 (gate \"BE_DECODER_3x8\" (uuid \"1\") (at 0 0) (angle 0)"
	    " (lparam \"INPUT_BITS\" \"999999\"))))");
	CHECK(migrate(huge).empty());
}

TEST_CASE("isNewerMajor compares only the leading major") {
	CHECK(isNewerMajor("9.0.0", "3.1.0"));
	CHECK_FALSE(isNewerMajor("2.4.3", "3.1.0"));
	CHECK_FALSE(isNewerMajor("3.9.9", "3.1.0 | Dec 15 2026 10:00:00"));
	CHECK(isNewerMajor("4.0.0 | 2026-12-15 10:00:00", "3.1.0 | Dec 15 2026 10:00:00"));
	CHECK_FALSE(isNewerMajor("", "3.1.0"));
}

TEST_CASE("isFromNewerVersion catches newer legacy and v3 files, and nothing else") {
	const std::string v3 = "(cedarlogic (version 3) (generator \"t\") (page 0 (gate \"AA_LABEL\""
	                       " (uuid \"1\") (at 0 0) (angle 0) (param \"LABEL_TEXT\""
	                       " \"<version>9.0.0</version>\"))))";
	CHECK_FALSE(isFromNewerVersion(v3, "3.1.0"));
	CHECK(isFromNewerVersion("(cedarlogic (version 4) (generator \"t\"))", "3.1.0"));
	CHECK(isFromNewerVersion("\xEF\xBB\xBF(cedarlogic (version 4) (generator \"t\"))", "3.1.0"));
	auto v2At = [](const std::string &ver) {
		return "<circuit></circuit>\n<throw_away></throw_away>\n<version>" + ver +
		       "</version>\n<circuit></circuit>";
	};
	CHECK(isFromNewerVersion(v2At("9.0.0 | 2030-01-01"), "3.1.0"));
	CHECK_FALSE(isFromNewerVersion(v2At("2.4.3"), "3.1.0"));
	CHECK_FALSE(isFromNewerVersion("<circuit></circuit>", "3.1.0"));
	CHECK_FALSE(isFromNewerVersion("(cedarlogic (version 4", "3.1.0")); // unreadable: loadCircuit reports it
}
