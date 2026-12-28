#ifndef SETTINGSDIALOG_H_
#define SETTINGSDIALOG_H_

#include "MainApp.h"
#include <wx/dialog.h>
#include <wx/checkbox.h>
#include <wx/spinctrl.h>

class SettingsDialog : public wxDialog {
public:
	SettingsDialog(wxWindow* parent);

	void applyTo(ApplicationSettings& settings) const;

private:
	wxCheckBox* wireConnVisibleCtrl;
	wxSpinCtrlDouble* wireConnRadiusCtrl;
	wxSpinCtrl* pinHitZoneCtrl;
	wxSpinCtrl* wireHitZoneCtrl;
	wxCheckBox* gridlineVisibleCtrl;
	wxCheckBox* rightClickRotateCtrl;
	wxSpinCtrl* refreshRateCtrl;
	wxSpinCtrl* autosaveMinutesCtrl;
};

#endif
