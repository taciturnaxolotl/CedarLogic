/*****************************************************************************
   Project: CEDAR Logic Simulator

   Settings: user/application settings and derived timing.

   Extracted from the MainApp God-singleton (Workstream C). Reach it through the
   free accessor appConfig() instead of wxGetApp(). ApplicationSettings lived on
   MainApp.h; it moves here so the settings are a cohesive unit and MainApp.h
   pulls it back in via this header.
*****************************************************************************/

#pragma once

#include <string>
#include <utility>

struct ApplicationSettings {
	std::string lastDir;
	int mainFrameWidth;
	int mainFrameHeight;
	int mainFrameLeft;
	int mainFrameTop;
	int timePerStep;       // simulated milliseconds per step
	int refreshRate;
	int autosaveSeconds;   // 0 disables autosave entirely
	float wireConnRadius;
	float pinHitZone;    // screen pixels around the mouse that reach a pin
	float wireHitZone;   // screen pixels around the mouse that reach a wire
	bool wireConnVisible;
	bool gridlineVisible;
	bool rightClickRotate;
};

class Settings {
public:
	// An empty path means the user's own config file.
	explicit Settings(std::string configPath = "") : configPath(std::move(configPath)) {}

	void load();
	void save();   // writes only what changed since the last load or save

	ApplicationSettings appSettings{};
	// Directory the on-disk resources load from (may differ from cwd). Only the
	// help book lives there now; see EmbeddedRes.h for the rest.
	std::string resourcesDir;

private:
	std::string configPath;
	ApplicationSettings saved{};
};

// The process-wide settings. Lives for the whole run; constructed on first use.
Settings& appConfig();
