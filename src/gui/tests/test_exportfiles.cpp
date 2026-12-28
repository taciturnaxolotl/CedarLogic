#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <set>

#include "ExportFiles.h"

using cl::render::TitleBlock;
using cl::render::TitleFieldId;

typedef std::vector<TitleFieldId> Ids;

TEST_CASE("a name has the title, the author and the page, when there are any") {
	CHECK(exportName("Lab 4.cdl", "Ada Jones", 2) == "Lab 4 - Ada Jones - Page 2");
	CHECK(exportName("Lab 4.CDL ", "Ada Jones", 0) == "Lab 4 - Ada Jones");
	CHECK(exportName("Lab 4.1", "", 3) == "Lab 4.1 - Page 3");
	CHECK(exportName("", "", 0) == "Circuit");
	CHECK(exportName(".cdl", "", 0) == ".cdl");
}

TEST_CASE("a name has nothing in it that a file name cannot") {
	CHECK(exportName("a/b\\c:d*e?f\"g<h>i|j", "", 0) == "a-b-c-d-e-f-g-h-i-j");
	CHECK(exportName("two\n lines\t", "", 0) == "two lines");
	CHECK(exportName("..\\..\\up", "", 0) == "..-..-up");
	CHECK(exportName("Lab 4...", " . ", 0) == "Lab 4");
	CHECK(exportName("con", "", 0) == "_con");
	CHECK(exportName("Lpt1.old", "", 0) == "_Lpt1.old");
	CHECK(exportName("con", "Ada", 0) == "con - Ada");
	CHECK(exportName("Console", "", 0) == "Console");
}

TEST_CASE("a long name is cut short, on a whole character") {
	const std::string name = exportName(std::string(300, 'x'), std::string(300, 'y'), 12);
	CHECK(name.size() < 170);
	CHECK(name.substr(name.size() - 7) == "Page 12");
	std::string accents = "x";
	for (int i = 0; i < 60; i++) accents += "\xC3\xA9";
	const std::string cut = exportName(accents, "", 0);
	CHECK(cut.size() == 79);   // a whole one would be 81
	CHECK((unsigned char)cut.back() == 0xA9);
}

TEST_CASE("a name that is taken gets a number") {
	std::set<std::string> files;
	auto next = [&files]() {
		const std::string name = unusedName("Lab 4", [&files](const std::string& n) { return files.count(n) > 0; });
		files.insert(name);
		return name;
	};
	CHECK(next() == "Lab 4");
	CHECK(next() == "Lab 4 (2)");
	CHECK(next() == "Lab 4 (3)");
	files.erase("Lab 4 (2)");
	CHECK(next() == "Lab 4 (2)");
}

TEST_CASE("only what is turned on, blank and wanted is missing") {
	TitleBlock block;
	block.enabled = true;
	block.add(TitleFieldId::Author, "");
	block.add(TitleFieldId::Status, "");
	block.add(TitleFieldId::Notes, "");
	block.add(TitleFieldId::Date, "");
	ExportSettings settings;
	CHECK(missingDetails(block, false, settings) == Ids{ TitleFieldId::Author, TitleFieldId::Status });
	CHECK(missingDetails(block, true, settings) ==
	      Ids{ TitleFieldId::Author, TitleFieldId::Status, TitleFieldId::Notes });

	settings.warnStatus = false;
	CHECK(missingDetails(block, true, settings) == Ids{ TitleFieldId::Author, TitleFieldId::Notes });
	block.setShown(TitleFieldId::Notes, false);
	CHECK(missingDetails(block, true, settings) == Ids{ TitleFieldId::Author });
	block.fields[0].value = "Ada";
	CHECK(missingDetails(block, true, settings).empty());

	block.fields[0].value = "";
	block.enabled = false;
	CHECK(missingDetails(block, true, settings).empty());
}
