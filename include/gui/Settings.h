/*****************************************************************************
   Project: CEDAR Logic Simulator

   Settings: user/application settings and derived timing.

   Extracted from the MainApp God-singleton (Workstream C). Reach it through the
   free accessor appConfig() instead of wxGetApp(). ApplicationSettings lived on
   MainApp.h; it moves here so the settings are a cohesive unit and MainApp.h
   pulls it back in via this header.
*****************************************************************************/

#pragma once

#include <map>
#include <string>
#include <vector>

#include "ExportFiles.h"
#include "render/TitleBlock.h"

struct ApplicationSettings {
	std::string helpFile;
	std::string lastDir;
	int mainFrameWidth;
	int mainFrameHeight;
	int mainFrameLeft;
	int mainFrameTop;
	int timePerStep;
	int refreshRate;
	int autosaveSeconds;   // 0 disables autosave entirely
	float wireConnRadius;
	float pinHitZone;    // screen pixels around the mouse that reach a pin
	float wireHitZone;   // screen pixels around the mouse that reach a wire
	bool wireConnVisible;
	bool gridlineVisible;
	bool rightClickRotate;
};

// A title block field the user made up, such as "Course". The text is UTF-8.
struct CustomTitleField {
	int id = 0;             // never reused, so a page's own value cannot reach another field
	std::string name;
	std::string value;      // filled in for every circuit
	bool perPage = false;   // true: each page can hold its own value instead
	bool shown = true;
};

// How exported images are signed. The text is UTF-8.
struct TitleBlockSettings {
	bool include = true;   // the export dialog's last choice
	cl::render::TitleBlockPlace place = cl::render::TitleBlockPlace::Auto;
	std::string author;
	std::map<cl::render::TitleFieldId, bool> shown;   // only what the user has decided
	std::vector<CustomTitleField> custom;
	int nextCustomId = 1;

	// One attribute: a built-in one, or the custom one with this id.
	struct FieldRef {
		cl::render::TitleFieldId id;
		int customId;
		bool operator==(const FieldRef& o) const { return id == o.id && customId == o.customId; }
	};
	std::vector<FieldRef> order;   // may be missing some; use orderedFields()

	// Every attribute, in the user's order. New ones come last.
	std::vector<FieldRef> orderedFields() const;
	const CustomTitleField* findCustom(int id) const {
		for (const CustomTitleField& field : custom)
			if (field.id == id) return &field;
		return nullptr;
	}

	bool isShown(cl::render::TitleFieldId id) const {
		const auto it = shown.find(id);
		return it != shown.end() ? it->second : cl::render::titleFieldInfo(id).shownByDefault;
	}
};

class Settings {
public:
	ApplicationSettings appSettings;
	TitleBlockSettings titleBlock;
	ExportSettings exporting;
	// Milliseconds of simulated time per step (derived from appSettings.timePerStep).
	unsigned long timeStepMod = 0;
	// Directory the on-disk resources load from (may differ from cwd). Only the
	// help book lives there now; see EmbeddedRes.h for the rest.
	std::string resourcesDir;
};

// The process-wide settings. Lives for the whole run; constructed on first use.
Settings& appConfig();
