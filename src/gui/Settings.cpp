/*****************************************************************************
   Project: CEDAR Logic Simulator

   Settings: process-wide settings accessor. See Settings.h.
*****************************************************************************/

#include "Settings.h"

#include <algorithm>

Settings& appConfig() {
	static Settings instance;
	return instance;
}

std::vector<TitleBlockSettings::FieldRef> TitleBlockSettings::orderedFields() const {
	std::vector<FieldRef> all;
	for (const cl::render::TitleFieldInfo& info : cl::render::titleFieldInfos())
		all.push_back({ info.id, 0 });
	for (const CustomTitleField& field : custom)
		all.push_back({ cl::render::TitleFieldId::Custom, field.id });

	std::vector<FieldRef> result;
	auto addOnce = [&result](const FieldRef& ref) {
		if (std::find(result.begin(), result.end(), ref) == result.end()) result.push_back(ref);
	};
	for (const FieldRef& ref : order)
		if (std::find(all.begin(), all.end(), ref) != all.end()) addOnce(ref);   // not a deleted one
	for (const FieldRef& ref : all) addOnce(ref);
	return result;
}
