/*****************************************************************************
   Project: CEDAR Logic Simulator

   Settings: loading, saving and the process-wide accessor. See Settings.h.
*****************************************************************************/

#include "Settings.h"
#include <algorithm>
#include "wx/fileconf.h"
#include "wx/utils.h"

// Every saved setting, once: its key, its field and its default.
template <class F>
static void eachSetting(F f) {
	using S = ApplicationSettings;
	f("LastDirectory", &S::lastDir, std::string());
	f("FrameWidth", &S::mainFrameWidth, 600);
	f("FrameHeight", &S::mainFrameHeight, 600);
	f("FrameLeft", &S::mainFrameLeft, 20);
	f("FrameTop", &S::mainFrameTop, 20);
	f("TimeStep", &S::timePerStep, 25);   // ms
	f("RefreshRate", &S::refreshRate, 16);   // ms (~60 FPS)
	f("AutosaveSeconds", &S::autosaveSeconds, 180);
	f("WireConnRadius", &S::wireConnRadius, 0.18f);
	f("PinHitZone", &S::pinHitZone, 5.0f);
	f("WireHitZone", &S::wireHitZone, 5.0f);
	f("WireConnVisible", &S::wireConnVisible, true);
	f("GridlineVisible", &S::gridlineVisible, true);
	f("RightClickRotate", &S::rightClickRotate, true);
}

template <class T>
static void readValue(wxFileConfig &conf, const char *key, T &value, const T &def) {
	conf.Read(key, &value, def);
}

static void readValue(wxFileConfig &conf, const char *key, std::string &value, const std::string &def) {
	value = conf.Read(key, wxString(def)).ToStdString();
}

template <class T>
static void writeValue(wxFileConfig &conf, const char *key, const T &value) {
	conf.Write(key, value);
}

static void writeValue(wxFileConfig &conf, const char *key, const std::string &value) {
	conf.Write(key, wxString(value));
}

void Settings::load() {
	wxFileConfig conf("CedarLogic", "", configPath);
	ApplicationSettings &s = appSettings;
	eachSetting([&](const char *key, auto field, auto def) { readValue(conf, key, s.*field, def); });
	if (s.lastDir.empty()) s.lastDir = wxGetHomeDir().ToStdString();

	// The ranges the step slider and SettingsDialog allow; a hand-edited 0 step divides by zero.
	s.timePerStep = std::min(std::max(s.timePerStep, 1), 500);
	s.wireConnRadius = std::min(std::max(s.wireConnRadius, 0.05f), 1.0f);
	s.pinHitZone = std::min(std::max(s.pinHitZone, 2.0f), 20.0f);
	s.wireHitZone = std::min(std::max(s.wireHitZone, 2.0f), 20.0f);
	saved = s;
}

void Settings::save() {
	// Read afresh, so what another window has saved since is kept.
	wxFileConfig conf("CedarLogic", "", configPath);
	eachSetting([&](const char *key, auto field, auto) {
		if (appSettings.*field != saved.*field) writeValue(conf, key, appSettings.*field);
	});
	if (conf.Flush()) saved = appSettings;
}

Settings& appConfig() {
	static Settings instance;
	return instance;
}
