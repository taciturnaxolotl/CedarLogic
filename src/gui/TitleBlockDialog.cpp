#include "TitleBlockDialog.h"

#include <wx/button.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

using cl::render::TitleBlockLayout;
using cl::render::TitleFieldInfo;
using cl::render::titleFieldInfos;

TitleBlockDialog::TitleBlockDialog(wxWindow* parent, const TitleBlockSettings& settings)
	: wxDialog(parent, wxID_ANY, "Title Block Settings"), original(settings) {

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
	layoutCtrl = new wxChoice(this, wxID_ANY);
	layoutCtrl->Append("Corner box");
	layoutCtrl->Append("Banner");
	layoutCtrl->SetSelection(settings.layout == TitleBlockLayout::Banner ? 1 : 0);
	addRow("Layout", layoutCtrl);

	wxFlexGridSizer* fields = new wxFlexGridSizer(2, 6, 16);
	for (const TitleFieldInfo& info : titleFieldInfos()) {
		wxCheckBox* box = new wxCheckBox(this, wxID_ANY, info.name);
		box->SetValue(settings.isShown(info.id));
		fieldCtrls[info.id] = box;
		fields->Add(box, 0, wxALIGN_CENTER_VERTICAL);
		fields->Add(new wxStaticText(this, wxID_ANY, info.meaning), 0, wxALIGN_CENTER_VERTICAL);
	}
	wxButton* defaults = new wxButton(this, wxID_ANY, "Restore Defaults");
	defaults->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		for (const TitleFieldInfo& info : titleFieldInfos())
			fieldCtrls[info.id]->SetValue(info.shownByDefault);
	});

	wxBoxSizer* top = new wxBoxSizer(wxVERTICAL);
	top->Add(heading("Used for every circuit"), 0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(details, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(heading("Show in the title block"), 0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(new wxStaticText(this, wxID_ANY, "Anything left blank is not shown."),
	         0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(fields, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(defaults, 0, wxLEFT | wxRIGHT | wxTOP, 16);
	top->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxALL | wxEXPAND, 16);
	SetSizerAndFit(top);
	CentreOnParent();
}

TitleBlockSettings TitleBlockDialog::getSettings() const {
	TitleBlockSettings settings = original;
	settings.author = authorCtrl->GetValue().utf8_string();
	settings.layout = layoutCtrl->GetSelection() == 1 ? TitleBlockLayout::Banner
	                                                  : TitleBlockLayout::Corner;
	for (const auto& field : fieldCtrls) settings.shown[field.first] = field.second->GetValue();
	return settings;
}
