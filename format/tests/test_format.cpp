#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "circuit_file_io.hpp"
#include "migrate.hpp"
#include "numeric.hpp"
#include "sexpr.hpp"

#include <algorithm>
#include <clocale>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>

using namespace cl;

TEST_CASE("S-expression round-trips through write then parse") {
	SNode n = SNode::list();
	n.add(SNode::sym("gate"));
	n.add(SNode::str("AA_AND2"));
	SNode at = SNode::list();
	at.add(SNode::sym("at"));
	at.add(SNode::sym("-8"));
	at.add(SNode::sym("0"));
	n.add(at);
	CHECK(parseSexpr(writeSexpr(n)) == n);
}

TEST_CASE("Strings with special characters survive (the old-format corruption is gone)") {
	// #, &, and < each silently destroyed data in the hand-rolled pseudo-XML;
	// quotes and backslashes need real escaping.
	for (const std::string &v :
	     { "Pin #3", "A & B", "a<b>c", "quote\"here", "back\\slash", "with spaces", "" }) {
		SNode round = parseSexpr(writeSexpr(SNode::str(v)));
		CHECK(round.kind == SNode::Kind::String);
		CHECK(round.text == v);
	}
}

TEST_CASE("CircuitFile round-trips through the v3 format") {
	CircuitFile cf;
	cf.generator = "CedarLogic test";

	Page pg;
	pg.index = 0;

	GateInstance toggle;
	toggle.uuid = "1001";
	toggle.libName = "AA_TOGGLE";
	toggle.at = { -8, 0 };
	toggle.params = { { "OUTPUT_NUM", "1" } };
	pg.gates.push_back(toggle);

	GateInstance andGate;
	andGate.uuid = "1002";
	andGate.libName = "AA_AND2";
	andGate.at = { 12, -4 };
	andGate.angle = 90;
	andGate.params = { { "INPUT_BITS", "2" } };
	pg.gates.push_back(andGate);

	WireInstance wire;
	wire.ids = { "2001" };
	WireSegment s0;
	s0.id = "0";
	s0.vertical = false;
	s0.begin = { -5, 0 };
	s0.end = { 3, 0 };
	s0.connects = { { "1001", "OUT_0" } };
	s0.intersections = { { 3, "1" } }; // meets segment 1 at x=3
	WireSegment s1;
	s1.id = "1";
	s1.vertical = true;
	s1.begin = { 3, 0 };
	s1.end = { 3, 1 };
	s1.connects = { { "1002", "IN_0" } };
	s1.intersections = { { 0, "0" } };
	wire.segments = { s0, s1 };
	pg.wires.push_back(wire);

	cf.pages.push_back(pg);

	std::string text = writeCircuitFile(cf);
	CircuitFile back = readCircuitFile(text);

	CHECK(back == cf);                          // model survives the round trip
	CHECK(writeCircuitFile(back) == text);      // and the text is stable
}

TEST_CASE("A gate type no library defines round-trips with its params untouched") {
	CircuitFile cf;
	Page pg;
	pg.index = 0;
	GateInstance mystery;
	mystery.uuid = "7";
	mystery.libName = "ZZ_NOT_IN_ANY_LIBRARY";
	mystery.at = { 3, -2 };
	mystery.angle = 270;
	mystery.params = { { "WIDGET_MODE", "fast" }, { "LABEL_TEXT", "kept as written" } };
	pg.gates.push_back(mystery);
	cf.pages.push_back(pg);

	const std::string text = writeCircuitFile(cf);
	const CircuitFile back = readCircuitFile(text);
	CHECK(back == cf);
	CHECK(writeCircuitFile(back) == text);
}

TEST_CASE("A param value with special characters round-trips through the file") {
	CircuitFile cf;
	Page pg;
	GateInstance g;
	g.uuid = "1";
	g.libName = "AA_LABEL";
	g.params = { { "text", "R1 & C2 (#3) \"load\"" } };
	pg.gates.push_back(g);
	cf.pages.push_back(pg);

	CircuitFile back = readCircuitFile(writeCircuitFile(cf));
	REQUIRE(back.pages.size() == 1);
	REQUIRE(back.pages[0].gates.size() == 1);
	CHECK(back.pages[0].gates[0].params[0].value == "R1 & C2 (#3) \"load\"");
}

TEST_CASE("Reading rejects an unsupported format version") {
	CHECK_THROWS(readCircuitFile("(cedarlogic (version 2) (generator \"old\"))"));
}

TEST_CASE("A version that cannot become an int is out of range, not undefined") {
	const std::string doc = "(cedarlogic (version 1e10) (generator \"t\"))";
	CHECK_THROWS_WITH_AS(readFormatVersion(doc), doctest::Contains("number out of range \"1e10\""),
	                     std::runtime_error);
	CHECK_THROWS_WITH_AS(readCircuitFile(doc), doctest::Contains("number out of range"),
	                     std::runtime_error);
	CHECK_THROWS_AS(readFormatVersion("(cedarlogic (version -1e10))"), std::runtime_error);
	CHECK(readFormatVersion("(cedarlogic (version 3.7))") == 3);
	CHECK(readFormatVersion("\xEF\xBB\xBF(cedarlogic (version 4))") == 4);
}

TEST_CASE("An id the editor could not count past is an error") {
	CHECK_NOTHROW(requireId("1073741823", "t"));
	CHECK_NOTHROW(requireId("0001073741823", "t"));
	for (const char *id : {"1073741824", "2147483648", "4294967296", "99999999999999999999999"})
		CHECK_THROWS_WITH_AS(requireId(id, "t"), doctest::Contains("identifier out of range"),
		                     std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    readCircuitFile("(cedarlogic (version 3) (generator \"t\") (page 0"
	                    " (gate \"AA_AND2\" (uuid \"2147483648\") (at 0 0) (angle 0))))"),
	    doctest::Contains("identifier out of range \"2147483648\" in (uuid ...)"), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    loadCircuit("<circuit><page 0><wire><ID>4294967296</ID><shape>"
	                "<hsegment><ID>0</ID><points>0,0,1,0</points></hsegment>"
	                "</shape></wire></page 0></circuit>"),
	    doctest::Contains("identifier out of range \"4294967296\" in <wire><ID>"), std::runtime_error);
}

TEST_CASE("Reading rejects a non-cedarlogic document") {
	CHECK_THROWS(readCircuitFile("(something (version 3))"));
}

TEST_CASE("Reading rejects malformed input") {
	CHECK_THROWS(readCircuitFile("(cedarlogic (version 3"));  // unbalanced
}

TEST_CASE("Malformed numbers report their context, not std::stod's") {
	const std::string doc =
	    "(cedarlogic (version 3) (generator \"t\")"
	    " (page 0 (gate \"AA_AND2\" (uuid \"1\") (at foo 0) (angle 0))))";
	CHECK_THROWS_WITH_AS(readCircuitFile(doc),
	                     doctest::Contains("malformed number \"foo\" in (at ...)"),
	                     std::runtime_error);
}

TEST_CASE("Trailing junk on a number is an error, not a prefix") {
	const std::string doc =
	    "(cedarlogic (version 3) (generator \"t\")"
	    " (page 0 (gate \"AA_AND2\" (uuid \"1\") (at 3abc 0) (angle 0))))";
	CHECK_THROWS_AS(readCircuitFile(doc), std::runtime_error);
}

TEST_CASE("Numbers are plain decimal on every platform") {
	CHECK(parseDouble("1.5", "t") == 1.5);
	CHECK(parseDouble("+2", "t") == 2);
	CHECK(parseDouble(" -.5\r\n", "t") == -0.5);
	CHECK(parseDouble("3.", "t") == 3);
	CHECK(parseDouble("1e+15", "t") == 1e15);
	CHECK(parseDouble("0e-99999", "t") == 0);
	CHECK(parseLong(" +7 ", "t") == 7);
	for (const char *junk : {"0x10", "nan", "inf", "infinity", "", ".", "1e", "1e+", "1,5", "e5"})
		CHECK_THROWS_WITH_AS(parseDouble(junk, "t"), doctest::Contains("malformed number"),
		                     std::runtime_error);
	for (const char *junk : {"0x10", "1.0", "1e3", "-", ""})
		CHECK_THROWS_WITH_AS(parseLong(junk, "t"), doctest::Contains("malformed integer"),
		                     std::runtime_error);
	for (const char *outOfRange : {"1e99999", "-1e99999", "1e-99999", "1e-310"})
		CHECK_THROWS_WITH_AS(parseDouble(outOfRange, "t"), doctest::Contains("number out of range"),
		                     std::runtime_error);
	CHECK_THROWS_WITH_AS(parseLong("99999999999999999999", "t"),
	                     doctest::Contains("integer out of range"), std::runtime_error);
}

TEST_CASE("The writer refuses numbers the reader would refuse") {
	for (double v : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(),
	                 std::numeric_limits<double>::denorm_min()}) {
		CircuitFile cf;
		Page pg;
		GateInstance g;
		g.uuid = "1";
		g.libName = "AA_AND2";
		g.at = { v, 0 };
		pg.gates.push_back(g);
		cf.pages.push_back(pg);
		CHECK_THROWS_WITH_AS(writeCircuitFile(cf), doctest::Contains("out-of-range number"),
		                     std::runtime_error);
	}
	CircuitFile cf;
	cf.pages.push_back({});
	cf.pages[0].gates.push_back({});
	cf.pages[0].gates[0].angle = -std::numeric_limits<double>::infinity();
	CHECK_THROWS_WITH_AS(writeCircuitFile(cf), doctest::Contains("number \"-inf\""), std::runtime_error);
}

TEST_CASE("Numbers parse the same under a comma-decimal C locale") {
	const std::string saved = std::setlocale(LC_NUMERIC, nullptr);
	bool found = false;
	for (const char *name : {"de_DE.UTF-8", "de_DE", "fr_FR.UTF-8", "German"})
		if (std::setlocale(LC_NUMERIC, name) && *std::localeconv()->decimal_point == ',') {
			found = true;
			break;
		}
	if (!found) {
		std::setlocale(LC_NUMERIC, saved.c_str());
		if (std::getenv("CEDARLOGIC_REQUIRE_COMMA_LOCALE"))
			FAIL("no comma-decimal locale installed, but CEDARLOGIC_REQUIRE_COMMA_LOCALE is set");
		MESSAGE("no comma-decimal locale installed; skipping");
		return;
	}
	CHECK(parseDouble("1.5", "t") == 1.5);
	CHECK_THROWS_AS(parseDouble("1,5", "t"), std::runtime_error);
	CHECK(parseLong("-42", "t") == -42);
	std::setlocale(LC_NUMERIC, saved.c_str());
}

TEST_CASE("Nesting is capped so a hostile file cannot overflow the stack") {
	// Far past the 5 levels a well-formed v3 document reaches. Without the cap
	// this recurses once per paren and dies on the stack instead of throwing.
	std::string deep = "(cedarlogic";
	deep.append(100000, '(');
	CHECK_THROWS_WITH_AS(parseSexpr(deep), doctest::Contains("nesting too deep"),
	                     std::runtime_error);
}

TEST_CASE("A real document stays well inside the nesting cap") {
	CircuitFile cf;
	cf.generator = "t";
	Page pg;
	GateInstance g;
	g.uuid = "1";
	g.libName = "AA_AND2";
	pg.gates.push_back(g);
	WireInstance w;
	w.ids = { "10" };
	WireSegment s;
	s.id = "0";
	s.connects.push_back({ "1", "OUT" });
	s.intersections.push_back({ 1.5, "1" });
	w.segments.push_back(s);
	pg.wires.push_back(w);
	cf.pages.push_back(pg);

	// Deepest v3 nesting is (cedarlogic (page (wire (seg (pts ...))))) = 5.
	const std::string text = writeCircuitFile(cf);
	int depth = 0, worst = 0;
	bool inString = false;
	for (size_t i = 0; i < text.size(); i++) {
		const char c = text[i];
		if (inString) {
			if (c == '\\') i++;
			else if (c == '"') inString = false;
		} else if (c == '"') inString = true;
		else if (c == '(') worst = std::max(worst, ++depth);
		else if (c == ')') depth--;
	}
	CHECK(worst == 5);
}

TEST_CASE("A leading UTF-8 byte order mark does not hide the format") {
	const std::string doc =
	    "(cedarlogic (version 3) (generator \"t\")"
	    " (page 0 (gate \"AA_AND2\" (uuid \"1\") (at 0 0) (angle 0))))";
	CHECK(detectFormat("\xEF\xBB\xBF" + doc) == SourceFormat::SexprV3);
	LoadResult r = loadCircuit("\xEF\xBB\xBF" + doc);
	REQUIRE(r.file.pages.size() == 1);
	CHECK(r.file.pages[0].gates.size() == 1);
}

TEST_CASE("Content after the document is an error, not something to ignore") {
	const std::string doc =
	    "(cedarlogic (version 3) (generator \"t\") (page 0))";
	CHECK_NOTHROW(readCircuitFile(doc));
	CHECK_NOTHROW(readCircuitFile(doc + "  \n\t "));   // trailing space is fine
	CHECK_THROWS_WITH_AS(readCircuitFile(doc + doc), doctest::Contains("trailing content"),
	                     std::runtime_error);
	CHECK_THROWS_AS(readCircuitFile(doc + " garbage"), std::runtime_error);
}

TEST_CASE("A segment orientation other than h or v is an error") {
	auto doc = [](const char *orient) {
		return std::string("(cedarlogic (version 3) (generator \"t\") (page 0 (wire (ids \"1\")"
		                   " (seg \"0\" ") + orient + " (pts 0 0 1 0)))))";
	};
	CHECK_NOTHROW(readCircuitFile(doc("h")));
	CHECK_NOTHROW(readCircuitFile(doc("v")));
	CHECK_THROWS_WITH_AS(readCircuitFile(doc("V")), doctest::Contains("is not h or v"),
	                     std::runtime_error);
	CHECK_THROWS_AS(readCircuitFile(doc("sideways")), std::runtime_error);
}

TEST_CASE("An id that is not a decimal integer is an error") {
	// Two such ids both convert to 0 downstream, so one object silently replaces
	// the other. Refusing the document is the only way the user hears about it.
	CHECK_THROWS_WITH_AS(
	    readCircuitFile("(cedarlogic (version 3) (generator \"t\") (page 0"
	                    " (gate \"AA_AND2\" (uuid \"alpha\") (at 0 0) (angle 0))))"),
	    doctest::Contains("not a decimal integer"), std::runtime_error);
	CHECK_THROWS_AS(
	    readCircuitFile("(cedarlogic (version 3) (generator \"t\") (page 0"
	                    " (wire (ids \"\") (seg \"0\" h (pts 0 0 1 0)))))"),
	    std::runtime_error);
	// A negative id is not a decimal integer: "-1" is the editor's "assign one" sentinel.
	CHECK_THROWS_WITH_AS(requireId("-1", "t"), doctest::Contains("not a decimal integer"),
	                     std::runtime_error);
	// A segment label may be absent. Legacy documents leave it out.
	CHECK_NOTHROW(loadCircuit("<circuit><page 0><wire><ID>5</ID><shape>"
	                          "<hsegment><points>0,0,1,0</points></hsegment>"
	                          "</shape></wire></page 0></circuit>"));
}
