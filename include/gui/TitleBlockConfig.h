#pragma once

class wxConfigBase;
struct ExportSettings;
struct TitleBlockSettings;

// Read and write the export and title block settings in the app's config file.
void loadTitleBlockSettings(wxConfigBase& conf, TitleBlockSettings& settings);
void saveTitleBlockSettings(wxConfigBase& conf, const TitleBlockSettings& settings);
void loadExportSettings(wxConfigBase& conf, ExportSettings& settings);
void saveExportSettings(wxConfigBase& conf, const ExportSettings& settings);
