#include "TitleBlockDialog.h"

#include <algorithm>
#include <utility>
#include <wx/msgdlg.h>
#include <wx/radiobut.h>
#include <wx/sizer.h>

using cl::render::TitleBlockPlaceInfo;
using cl::render::TitleFieldId;
using cl::render::TitleFieldInfo;
using cl::render::titleBlockPlaces;
using cl::render::titleFieldInfo;
using cl::render::titleFieldInfos;

TitleBlockDialog::TitleBlockDialog(wxWindow* parent, const TitleBlockSettings& settings)
	: wxDialog(parent, wxID_ANY, "Title Block Settings"), original(settings),
	  nextCustomId(settings.nextCustomId) {

	auto heading = [this](const wxString& text) {
		wxStaticText* label = new wxStaticText(this, wxID_ANY, text);
		label->SetFont(label->GetFont().Bold());
		return label;
	};

	wxFlexGridSizer* details = new wxFlexGridSizer(2, 6, 12);
	details->AddGrowableCol(1, 1);
	auto addRow = [this, details](const wxString& label, wxWindow* control) {
		details->Add(new wxStaticText(this, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
		details->Add(control, 0, wxEXPAND);
	};
	authorCtrl = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(settings.author));
	addRow("Author(s)", authorCtrl);
	placeCtrl = new wxChoice(this, wxID_ANY);
	for (const TitleBlockPlaceInfo& info : titleBlockPlaces()) placeCtrl->Append(info.name);
	placeCtrl->SetSelection((int)settings.place);
	addRow("Corner", placeCtrl);

	for (const TitleBlockSettings::FieldRef& ref : settings.orderedFields())
		rows.push_back({ ref.id, ref.customId ? *settings.findCustom(ref.customId) : CustomTitleField() });

	list = new wxCheckListBox(this, wxID_ANY, wxDefaultPosition,
	                          wxSize(GetCharWidth() * 45, GetCharHeight() * 16));
	wxBoxSizer* buttons = new wxBoxSizer(wxVERTICAL);
	auto addButton = [this, buttons](const wxString& label, void (TitleBlockDialog::*action)()) {
		wxButton* button = new wxButton(this, wxID_ANY, label);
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
	meaning = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
	                           wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);

	wxBoxSizer* top = new wxBoxSizer(wxVERTICAL);
	top->Add(heading("Used for every circuit"), 0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(details, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(heading("Show in the title block"), 0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(new wxStaticText(this, wxID_ANY, "Anything left blank is not shown."),
	         0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(fields, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(meaning, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxALL | wxEXPAND, 16);
	SetSizerAndFit(top);
	CentreOnParent();

	fillList(0);
	for (size_t i = 0; i < rows.size(); i++)
		list->Check(i, rows[i].custom.id ? rows[i].custom.shown : settings.isShown(rows[i].id));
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
		text = field.perPage ? "Your own; separate for each tab" : "Your own; the same for every circuit";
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
	wxRadioButton* separate = new wxRadioButton(&dialog, wxID_ANY, "Separate for each tab; always starts from the default");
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
