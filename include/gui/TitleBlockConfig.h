#pragma once

class wxConfigBase;
struct TitleBlockSettings;

// Read and write the title block settings in the app's config file.
void loadTitleBlockSettings(wxConfigBase& conf, TitleBlockSettings& settings);
void saveTitleBlockSettings(wxConfigBase& conf, const TitleBlockSettings& settings);
