#include "TitleBlockDialog.h"

#include <algorithm>
#include <utility>
#include <wx/msgdlg.h>
#include <wx/notebook.h>
#include <wx/panel.h>
#include <wx/radiobut.h>
#include <wx/sizer.h>

using cl::render::TitleBlockPlaceInfo;
using cl::render::TitleFieldId;
using cl::render::TitleFieldInfo;
using cl::render::titleBlockPlaces;
using cl::render::titleFieldInfo;
using cl::render::titleFieldInfos;

static wxStaticText* heading(wxWindow* parent, const wxString& text) {
	wxStaticText* label = new wxStaticText(parent, wxID_ANY, text);
	label->SetFont(label->GetFont().Bold());
	return label;
}

TitleBlockDialog::TitleBlockDialog(wxWindow* parent, const TitleBlockSettings& settings,
                                   const ExportSettings& exporting, const wxString& folder)
	: wxDialog(parent, wxID_ANY, "Export Settings"), original(settings),
	  nextCustomId(settings.nextCustomId), originalExporting(exporting), defaultFolder(folder) {
	wxNotebook* book = new wxNotebook(this, wxID_ANY);
	wxPanel* tab = new wxPanel(book);

	wxFlexGridSizer* details = new wxFlexGridSizer(2, 6, 12);
	details->AddGrowableCol(1, 1);
	auto addRow = [tab, details](const wxString& label, wxWindow* control) {
		details->Add(new wxStaticText(tab, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
		details->Add(control, 0, wxEXPAND);
	};
	authorCtrl = new wxTextCtrl(tab, wxID_ANY, wxString::FromUTF8(settings.author));
	addRow("Author(s)", authorCtrl);
	placeCtrl = new wxChoice(tab, wxID_ANY);
	for (const TitleBlockPlaceInfo& info : titleBlockPlaces()) placeCtrl->Append(info.name);
	placeCtrl->SetSelection((int)settings.place);
	addRow("Corner", placeCtrl);

	for (const TitleBlockSettings::FieldRef& ref : settings.orderedFields())
		rows.push_back({ ref.id, ref.customId ? *settings.findCustom(ref.customId) : CustomTitleField() });

	list = new wxCheckListBox(tab, wxID_ANY, wxDefaultPosition,
	                          wxSize(GetCharWidth() * 45, GetCharHeight() * 16));
	wxBoxSizer* buttons = new wxBoxSizer(wxVERTICAL);
	auto addButton = [this, tab, buttons](const wxString& label, void (TitleBlockDialog::*action)()) {
		wxButton* button = new wxButton(tab, wxID_ANY, label);
		button->Bind(wxEVT_BUTTON, [this, action](wxCommandEvent&) { (this->*action)(); });
		buttons->Add(button, 0, wxEXPAND | wxBOTTOM, 6);
		return button;
	};
	addButton("Add...", &TitleBlockDialog::addCustom);
	editBtn = addButton("Edit...", &TitleBlockDialog::editCustom);
	deleteBtn = addButton("Delete", &TitleBlockDialog::deleteCustom);
	buttons->AddSpacer(10);
	upBtn = addButton("Move Up", &TitleBlockDialog::moveUp);
	downBtn = addButton("Move Down", &TitleBlockDialog::moveDown);
	buttons->AddStretchSpacer();
	addButton("Restore Defaults", &TitleBlockDialog::restoreDefaults);
	list->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { onSelect(); });
	list->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) { editCustom(); });

	wxBoxSizer* fields = new wxBoxSizer(wxHORIZONTAL);
	fields->Add(list, 1, wxEXPAND | wxRIGHT, 10);
	fields->Add(buttons, 0, wxEXPAND);
	meaning = new wxStaticText(tab, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
	                           wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);

	wxBoxSizer* top = new wxBoxSizer(wxVERTICAL);
	top->Add(heading(tab, "Used for every circuit"), 0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(details, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(heading(tab, "Show in the title block"), 0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(new wxStaticText(tab, wxID_ANY, "Anything left blank is not shown."),
	         0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(fields, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(meaning, 0, wxEXPAND | wxALL, 16);
	tab->SetSizer(top);

	book->AddPage(tab, "Title Block");
	book->AddPage(makeSavingTab(book), "Saving and Warnings");
	wxBoxSizer* all = new wxBoxSizer(wxVERTICAL);
	all->Add(book, 1, wxEXPAND | wxALL, 10);
	all->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 10);
	SetSizerAndFit(all);
	CentreOnParent();

	fillList(0);
	for (size_t i = 0; i < rows.size(); i++)
		list->Check(i, rows[i].custom.id ? rows[i].custom.shown : settings.isShown(rows[i].id));
}

wxWindow* TitleBlockDialog::makeSavingTab(wxWindow* book) {
	wxPanel* tab = new wxPanel(book);
	wxRadioButton* sameFolder = new wxRadioButton(tab, wxID_ANY, "Always in this folder:",
	                                              wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	askWhere = new wxRadioButton(tab, wxID_ANY, "Ask every time");
	(originalExporting.askWhere ? askWhere : sameFolder)->SetValue(true);
	const wxString folder = wxString::FromUTF8(originalExporting.folder);
	folderCtrl = new wxDirPickerCtrl(tab, wxID_ANY, folder.empty() ? defaultFolder : folder,
	                                 "Save exported images in", wxDefaultPosition, wxDefaultSize,
	                                 wxDIRP_USE_TEXTCTRL);
	auto enable = [this](wxCommandEvent& event) {
		folderCtrl->Enable(!askWhere->GetValue());
		event.Skip();
	};
	sameFolder->Bind(wxEVT_RADIOBUTTON, enable);
	askWhere->Bind(wxEVT_RADIOBUTTON, enable);
	folderCtrl->Enable(!originalExporting.askWhere);

	auto addCheck = [tab](const wxString& label, bool checked) {
		wxCheckBox* box = new wxCheckBox(tab, wxID_ANY, label);
		box->SetValue(checked);
		return box;
	};
	warnAuthor = addCheck("There is no author", originalExporting.warnAuthor);
	warnStatus = addCheck("No status has been chosen", originalExporting.warnStatus);
	warnNotes = addCheck("It is not working or not tested, and no note says why", originalExporting.warnNotes);

	const int sides = wxLEFT | wxRIGHT | wxTOP;
	wxBoxSizer* top = new wxBoxSizer(wxVERTICAL);
	top->Add(heading(tab, "Where to save images"), 0, sides, 16);
	top->Add(sameFolder, 0, sides, 16);
	top->Add(folderCtrl, 0, wxEXPAND | sides, 8);
	top->Add(askWhere, 0, sides, 16);
	top->Add(new wxStaticText(tab, wxID_ANY, "Names are made for you, and never replace an older image."), 0, sides, 16);
	top->Add(heading(tab, "Warn me before exporting when"), 0, sides, 16);
	for (wxCheckBox* box : { warnAuthor, warnStatus, warnNotes }) top->Add(box, 0, sides, 12);
	top->Add(new wxStaticText(tab, wxID_ANY, "Only for what the title block is set to show. You can always export anyway."),
	         0, wxALL, 16);
	tab->SetSizer(top);
	return tab;
}

ExportSettings TitleBlockDialog::getExporting() const {
	ExportSettings settings = originalExporting;
	settings.askWhere = askWhere->GetValue();
	// Left as it was, it can go on following the Downloads folder.
	const wxString folder = folderCtrl->GetPath().Trim(true).Trim(false);
	settings.folder = folder == defaultFolder ? "" : folder.utf8_string();
	settings.warnAuthor = warnAuthor->GetValue();
	settings.warnStatus = warnStatus->GetValue();
	settings.warnNotes = warnNotes->GetValue();
	return settings;
}

wxString TitleBlockDialog::nameOf(const Row& row) const {
	return row.custom.id ? wxString::FromUTF8(row.custom.name) : wxString(titleFieldInfo(row.id).name);
}

// Show `rows` in the list, keeping the check marks of the lines already there.
void TitleBlockDialog::fillList(int selection) {
	std::vector<bool> checks;
	for (unsigned int i = 0; i < list->GetCount(); i++) checks.push_back(list->IsChecked(i));
	list->Clear();
	for (size_t i = 0; i < rows.size(); i++) {
		list->Append(nameOf(rows[i]));
		list->Check(i, i < checks.size() ? checks[i] : true);
	}
	list->SetSelection(selection);
	onSelect();
}

void TitleBlockDialog::onSelect() {
	const int at = list->GetSelection();
	const bool custom = at != wxNOT_FOUND && rows[at].custom.id != 0;
	editBtn->Enable(custom);
	deleteBtn->Enable(custom);
	upBtn->Enable(at != wxNOT_FOUND && at > 0);
	downBtn->Enable(at != wxNOT_FOUND && at + 1 < (int)rows.size());
	wxString text;
	if (custom) {
		const CustomTitleField& field = rows[at].custom;
		text = field.perPage ? "Your own; separate for each page" : "Your own; the same for every circuit";
		if (!field.value.empty()) text += ". Default: " + wxString::FromUTF8(field.value);
	} else if (at != wxNOT_FOUND) {
		text = titleFieldInfo(rows[at].id).meaning;
	}
	meaning->SetLabelText(text);
}

void TitleBlockDialog::addCustom() {
	CustomTitleField field;
	if (!askCustom("Add Attribute", field, wxNOT_FOUND)) return;
	field.id = nextCustomId++;
	rows.push_back({ TitleFieldId::Custom, field });
	fillList(rows.size() - 1);
}

void TitleBlockDialog::editCustom() {
	const int at = list->GetSelection();
	if (at == wxNOT_FOUND || !rows[at].custom.id) return;
	if (askCustom("Edit Attribute", rows[at].custom, at)) fillList(at);
}

void TitleBlockDialog::deleteCustom() {
	const int at = list->GetSelection();
	if (at == wxNOT_FOUND || !rows[at].custom.id) return;
	list->Delete(at);   // first, so the check marks below it move up with their lines
	rows.erase(rows.begin() + at);
	fillList(std::min(at, (int)rows.size() - 1));
}

void TitleBlockDialog::move(int by) {
	const int from = list->GetSelection(), to = from + by;
	if (from == wxNOT_FOUND || to < 0 || to >= (int)rows.size()) return;
	std::swap(rows[from], rows[to]);
	const bool checkedFrom = list->IsChecked(from), checkedTo = list->IsChecked(to);
	list->Check(from, checkedTo);
	list->Check(to, checkedFrom);
	fillList(to);
}

// The built-in fields only, back in their usual order: what the user made is theirs
// to delete, and goes last.
void TitleBlockDialog::restoreDefaults() {
	std::vector<std::pair<Row, bool>> sorted;
	for (const TitleFieldInfo& info : titleFieldInfos())
		sorted.push_back({ { info.id, CustomTitleField() }, info.shownByDefault });
	for (size_t i = 0; i < rows.size(); i++)
		if (rows[i].custom.id) sorted.push_back({ rows[i], list->IsChecked(i) });
	for (size_t i = 0; i < rows.size(); i++) {
		rows[i] = sorted[i].first;
		list->Check(i, sorted[i].second);
	}
	fillList(0);
}

bool TitleBlockDialog::askCustom(const wxString& title, CustomTitleField& field, int row) {
	wxDialog dialog(this, wxID_ANY, title);
	wxTextCtrl* nameCtrl = new wxTextCtrl(&dialog, wxID_ANY, wxString::FromUTF8(field.name),
	                                      wxDefaultPosition, wxSize(GetCharWidth() * 40, -1));
	nameCtrl->SetMaxLength(40);
	wxTextCtrl* valueCtrl = new wxTextCtrl(&dialog, wxID_ANY, wxString::FromUTF8(field.value));
	valueCtrl->SetHint("Optional");
	wxRadioButton* same = new wxRadioButton(&dialog, wxID_ANY, "Same for every circuit; changes made when exporting are kept",
	                                        wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	wxRadioButton* separate = new wxRadioButton(&dialog, wxID_ANY, "Separate for each page; always starts from the default");
	(field.perPage ? separate : same)->SetValue(true);

	wxFlexGridSizer* grid = new wxFlexGridSizer(2, 8, 12);
	grid->AddGrowableCol(1, 1);
	auto addRow = [&dialog, grid](const wxString& label, wxWindow* control) {
		grid->Add(new wxStaticText(&dialog, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
		grid->Add(control, 0, wxEXPAND);
	};
	addRow("Name", nameCtrl);
	addRow("Default value", valueCtrl);
	addRow("Use", same);
	addRow("", separate);
	wxBoxSizer* top = new wxBoxSizer(wxVERTICAL);
	top->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxALL | wxEXPAND, 16);
	dialog.SetSizerAndFit(top);
	dialog.CentreOnParent();
	nameCtrl->SetFocus();

	while (dialog.ShowModal() == wxID_OK) {
		const wxString name = nameCtrl->GetValue().Trim(true).Trim(false);
		bool taken = false;
		for (size_t i = 0; i < rows.size(); i++)
			taken = taken || ((int)i != row && nameOf(rows[i]).IsSameAs(name, false));
		if (!name.empty() && !taken) {
			field.name = name.utf8_string();
			field.value = valueCtrl->GetValue().utf8_string();
			field.perPage = separate->GetValue();
			return true;
		}
		wxMessageBox(name.empty() ? wxString("Give the attribute a name.")
		                          : "There is already an attribute called \"" + name + "\".",
		             title, wxOK | wxICON_INFORMATION, &dialog);
	}
	return false;
}

TitleBlockSettings TitleBlockDialog::getSettings() const {
	TitleBlockSettings settings = original;
	settings.author = authorCtrl->GetValue().utf8_string();
	settings.place = titleBlockPlaces()[placeCtrl->GetSelection()].place;
	settings.nextCustomId = nextCustomId;
	settings.custom.clear();
	settings.order.clear();
	for (size_t i = 0; i < rows.size(); i++) {
		settings.order.push_back({ rows[i].id, rows[i].custom.id });
		if (rows[i].custom.id) {
			settings.custom.push_back(rows[i].custom);
			settings.custom.back().shown = list->IsChecked(i);
		} else {
			settings.shown[rows[i].id] = list->IsChecked(i);
		}
	}
	return settings;
}
