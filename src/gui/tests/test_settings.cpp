// Settings against a real config file on disk.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "Settings.h"
#include <wx/fileconf.h>
#include <wx/filename.h>
#include <wx/init.h>

namespace {

struct TempConfig {
	wxInitializer wx;
	std::string path = wxFileName::CreateTempFileName("cedarsettings").ToStdString();
	~TempConfig() { wxRemoveFile(path); }

	Settings open() const {
		Settings s(path);
		s.load();
		return s;
	}
};

}  // namespace

TEST_CASE("an empty config gives the defaults") {
	TempConfig config;
	const Settings s = config.open();
	CHECK(s.appSettings.timePerStep == 25);
	CHECK(s.appSettings.wireConnRadius == doctest::Approx(0.18f));
	CHECK(s.appSettings.gridlineVisible);
	CHECK_FALSE(s.appSettings.lastDir.empty());
}

TEST_CASE("each kind of setting survives a save") {
	TempConfig config;
	Settings s = config.open();
	s.appSettings.lastDir = "/some/where else";
	s.appSettings.timePerStep = 40;
	s.appSettings.wireConnRadius = 0.5f;
	s.appSettings.rightClickRotate = false;
	s.save();

	const Settings again = config.open();
	CHECK(again.appSettings.lastDir == "/some/where else");
	CHECK(again.appSettings.timePerStep == 40);
	CHECK(again.appSettings.wireConnRadius == doctest::Approx(0.5f));
	CHECK_FALSE(again.appSettings.rightClickRotate);
}

TEST_CASE("a second window does not put back what the first one changed") {
	TempConfig config;
	Settings a = config.open();
	Settings b = config.open();
	a.appSettings.gridlineVisible = false;
	a.save();
	b.appSettings.mainFrameWidth = 900;
	b.save();

	const Settings after = config.open();
	CHECK_FALSE(after.appSettings.gridlineVisible);
	CHECK(after.appSettings.mainFrameWidth == 900);
}

TEST_CASE("a setting can be changed back to what was loaded") {
	TempConfig config;
	Settings s = config.open();
	s.appSettings.gridlineVisible = false;
	s.save();
	s.appSettings.gridlineVisible = true;
	s.save();
	CHECK(config.open().appSettings.gridlineVisible);
}

TEST_CASE("a hand-edited step of zero is raised to one") {
	TempConfig config;
	{
		wxFileConfig conf("CedarLogic", "", config.path);
		conf.Write("TimeStep", 0);
	}
	CHECK(config.open().appSettings.timePerStep == 1);
}
