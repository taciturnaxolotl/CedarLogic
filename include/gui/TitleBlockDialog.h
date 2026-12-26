#pragma once

#include <map>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/textctrl.h>

#include "Settings.h"

// What an exported image's title block shows, and the details that stay the same from
// one export to the next. What belongs to one circuit is asked for when exporting.
class TitleBlockDialog : public wxDialog {
public:
	TitleBlockDialog(wxWindow* parent, const TitleBlockSettings& settings);

	// The settings it opened with, plus the user's changes.
	TitleBlockSettings getSettings() const;

private:
	TitleBlockSettings original;
	wxTextCtrl* authorCtrl;
	wxChoice* layoutCtrl;
	std::map<cl::render::TitleFieldId, wxCheckBox*> fieldCtrls;
};
