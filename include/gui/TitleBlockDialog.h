#pragma once

#include <vector>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/filepicker.h>
#include <wx/radiobut.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "Settings.h"

// What stays the same from one export to the next: the title block, on the first tab,
// and where images go and what to warn about, on the second. What belongs to one circuit
// is asked for when exporting.
class TitleBlockDialog : public wxDialog {
public:
	// `folder` is where images go when the settings do not say.
	TitleBlockDialog(wxWindow* parent, const TitleBlockSettings& settings,
	                 const ExportSettings& exporting, const wxString& folder);

	// The settings it opened with, plus the user's changes.
	TitleBlockSettings getSettings() const;
	ExportSettings getExporting() const;

private:
	// One line of the list. A built-in field, unless `custom` has an id.
	struct Row {
		cl::render::TitleFieldId id;
		CustomTitleField custom;
	};

	wxWindow* makeSavingTab(wxWindow* book);
	wxString nameOf(const Row& row) const;
	void fillList(int selection);
	void onSelect();
	void addCustom();
	void editCustom();
	void deleteCustom();
	void move(int by);
	void moveUp() { move(-1); }
	void moveDown() { move(1); }
	void restoreDefaults();
	// Ask for a custom field's name and value. False if the user cancels.
	bool askCustom(const wxString& title, CustomTitleField& field, int row);

	TitleBlockSettings original;
	std::vector<Row> rows;
	int nextCustomId;
	wxTextCtrl* authorCtrl;
	wxChoice* placeCtrl;
	wxCheckListBox* list;
	wxStaticText* meaning;
	wxButton* editBtn;
	wxButton* deleteBtn;
	wxButton* upBtn;
	wxButton* downBtn;

	ExportSettings originalExporting;
	wxString defaultFolder;
	wxRadioButton* askWhere;
	wxDirPickerCtrl* folderCtrl;
	wxCheckBox* warnAuthor;
	wxCheckBox* warnStatus;
	wxCheckBox* warnNotes;
};
