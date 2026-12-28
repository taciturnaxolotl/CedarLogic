#include "TitleBlockConfig.h"

#include <algorithm>
#include <wx/arrstr.h>
#include <wx/confbase.h>

#include "Settings.h"

using cl::render::TitleBlockPlaceInfo;
using cl::render::TitleFieldId;
using cl::render::TitleFieldInfo;
using cl::render::titleBlockPlaces;
using cl::render::titleFieldInfos;

static const char* const CUSTOM_GROUP = "TitleBlockCustom";

static wxString customKey(size_t index, const char* what) {
	return wxString::Format("%s/%d/%s", CUSTOM_GROUP, (int)index, what);
}

void loadTitleBlockSettings(wxConfigBase& conf, TitleBlockSettings& settings) {
	// These hold what the user typed: "$HOME" must come back as "$HOME".
	const bool expanding = conf.IsExpandingEnvVars();
	conf.SetExpandEnvVars(false);

	conf.Read("TitleBlockInclude", &settings.include, true);
	const wxString place = conf.Read("TitleBlockPlace", "");
	for (const TitleBlockPlaceInfo& info : titleBlockPlaces())
		if (place == info.key) settings.place = info.place;
	settings.author = conf.Read("TitleBlockAuthor", "").utf8_string();
	for (const TitleFieldInfo& field : titleFieldInfos())
		conf.Read(wxString("TitleBlockShow") + field.key, &settings.shown[field.id], field.shownByDefault);

	settings.custom.clear();
	conf.Read("TitleBlockNextCustomId", &settings.nextCustomId, 1);
	// Not HasEntry(): in wx 3.2 that leaves the file at the wrong group when the entry
	// is missing, and every setting saved afterwards ends up in there.
	wxString name;
	for (size_t i = 0; conf.Read(customKey(i, "Name"), &name); i++) {
		CustomTitleField field;
		conf.Read(customKey(i, "Id"), &field.id, 0);
		field.name = name.utf8_string();
		field.value = conf.Read(customKey(i, "Value"), "").utf8_string();
		conf.Read(customKey(i, "PerPage"), &field.perPage, false);
		conf.Read(customKey(i, "Shown"), &field.shown, true);
		if (field.id <= 0) field.id = settings.nextCustomId;   // a hand-edited file
		settings.nextCustomId = std::max(settings.nextCustomId, field.id + 1);
		settings.custom.push_back(field);
	}

	// Built-in attributes by key, custom ones by id.
	settings.order.clear();
	for (const wxString& key : wxSplit(conf.Read("TitleBlockOrder", ""), ',')) {
		long id;
		if (key.ToLong(&id)) settings.order.push_back({ TitleFieldId::Custom, (int)id });
		for (const TitleFieldInfo& field : titleFieldInfos())
			if (key == field.key) settings.order.push_back({ field.id, 0 });
	}

	conf.SetExpandEnvVars(expanding);
}

void saveTitleBlockSettings(wxConfigBase& conf, const TitleBlockSettings& settings) {
	conf.Write("TitleBlockInclude", settings.include);
	for (const TitleBlockPlaceInfo& info : titleBlockPlaces())
		if (settings.place == info.place) conf.Write("TitleBlockPlace", info.key);
	conf.Write("TitleBlockAuthor", wxString::FromUTF8(settings.author));
	for (const TitleFieldInfo& field : titleFieldInfos())
		conf.Write(wxString("TitleBlockShow") + field.key, settings.isShown(field.id));

	wxArrayString order;
	for (const TitleBlockSettings::FieldRef& ref : settings.orderedFields())
		order.Add(ref.customId ? wxString::Format("%d", ref.customId)
		                       : wxString(cl::render::titleFieldInfo(ref.id).key));
	conf.Write("TitleBlockOrder", wxJoin(order, ','));

	conf.DeleteGroup(CUSTOM_GROUP);   // or deleted fields would come back
	conf.Write("TitleBlockNextCustomId", settings.nextCustomId);
	for (size_t i = 0; i < settings.custom.size(); i++) {
		const CustomTitleField& field = settings.custom[i];
		conf.Write(customKey(i, "Id"), field.id);
		conf.Write(customKey(i, "Name"), wxString::FromUTF8(field.name));
		conf.Write(customKey(i, "Value"), wxString::FromUTF8(field.value));
		conf.Write(customKey(i, "PerPage"), field.perPage);
		conf.Write(customKey(i, "Shown"), field.shown);
	}
}

// The settings that are simply on or off, by their key in the file.
struct ExportSwitch {
	const char* key;
	bool ExportSettings::*value;
};
static const ExportSwitch EXPORT_SWITCHES[] = {
	{ "ExportAskWhere", &ExportSettings::askWhere },
	{ "ExportGrid", &ExportSettings::grid },
	{ "ExportConnections", &ExportSettings::connections },
	{ "ExportColor", &ExportSettings::color },
	{ "ExportBold", &ExportSettings::bold },
	{ "ExportWarnAuthor", &ExportSettings::warnAuthor },
	{ "ExportWarnStatus", &ExportSettings::warnStatus },
	{ "ExportWarnNotes", &ExportSettings::warnNotes },
};

void loadExportSettings(wxConfigBase& conf, ExportSettings& settings) {
	const bool expanding = conf.IsExpandingEnvVars();
	conf.SetExpandEnvVars(false);   // a folder's name may have a $ or % in it

	const ExportSettings defaults;
	for (const ExportSwitch& item : EXPORT_SWITCHES)
		conf.Read(item.key, &(settings.*item.value), defaults.*item.value);
	settings.folder = conf.Read("ExportFolder", "").utf8_string();
	settings.askedFolder = conf.Read("ExportAskedFolder", "").utf8_string();
	settings.format = conf.Read("ExportFormat", "").utf8_string();
	if (settings.format != "svg" && settings.format != "bmp") settings.format = defaults.format;
	conf.Read("ExportResolution", &settings.resolution, defaults.resolution);
	if (settings.resolution != 2 && settings.resolution != 6) settings.resolution = defaults.resolution;

	conf.SetExpandEnvVars(expanding);
}

void saveExportSettings(wxConfigBase& conf, const ExportSettings& settings) {
	for (const ExportSwitch& item : EXPORT_SWITCHES) conf.Write(item.key, settings.*item.value);
	conf.Write("ExportFolder", wxString::FromUTF8(settings.folder));
	conf.Write("ExportAskedFolder", wxString::FromUTF8(settings.askedFolder));
	conf.Write("ExportFormat", wxString::FromUTF8(settings.format));
	conf.Write("ExportResolution", settings.resolution);
}
