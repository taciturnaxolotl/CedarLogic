/*****************************************************************************
   Project: CEDAR Logic Simulator
   Copyright 2006 Cedarville University, Benjamin Sprague,
                     Matt Lewellyn, and David Knierim
   All rights reserved.
   For license information see license.txt included with distribution.   

   MainFrame: Main frame object
*****************************************************************************/

#include "MainApp.h"
#include "PaletteDrag.h"
#include "RenderMode.h"
#ifdef WITH_SKIA
#include "render/SkiaProbe.h"    // skiaRenderToPng (no Skia headers leak here)
#include "render/Scene.h"
#include "render/RenderStyle.h"
#endif
#include "SimBridge.h"
#include "Settings.h"
#include "EmbeddedRes.h"
#include "ToolbarIcons.h"
#include "GateLibrary.h"
#include "guiWire.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include "MainFrame.h"
#include "AutosaveStore.h"
#include "FileLock.h"
#include "wx/filedlg.h"
#include "wx/timer.h"
#include "wx/wfstream.h"
#include "wx/image.h"
#include "wx/thread.h"
#include "wx/toolbar.h"
#include "wx/clipbrd.h"
#include "wx/dataobj.h"
#include "wx/config.h"
#include "wx/checkbox.h"
#include "wx/radiobox.h"
#include "wx/stattext.h"
#include "wx/sizer.h"
#include "wx/dialog.h"
#include "wx/button.h"
#include "wx/bmpbndl.h"
#include "wx/settings.h"
#include "wx/display.h"
#include "wx/scrolwin.h"
#include "wx/dirdlg.h"
#include "wx/log.h"
#include "wx/stdpaths.h"
#include "wx/utils.h"
#include "wx/file.h"
#include "CircuitParse.h"
#include "migrate.hpp"   // cl::LoadResult, held across the validate/apply split
#include "OscopeFrame.h"
#include "SettingsDialog.h"
#include "ExportPreview.h"
#include "TitleBlockConfig.h"
#include "TitleBlockDialog.h"
#include "wx/docview.h"
#include "commands.h"
#include "../version.h"
#ifdef __APPLE__
#include "SparkleUpdater.h"
#include "NativeIcons.h"
#endif
#ifdef _WIN32
#include "WinSparkleUpdater.h"
#endif
#include "UpdateInfo.h"   // cl::update::checksDisabled, for managed deployments

DECLARE_APP(MainApp)

// How often the sim/idle timers poll (ms). Kept at roughly half the refresh-rate
// target (appSettings.refreshRate, ~16 ms) so the render cadence can actually
// reach it: the cadence is a round-trip through two of these timers -- OnTimer
// sends a step, the sim thread replies, OnIdle drains the reply and repaints --
// so with two poll intervals per frame, ~8 ms gives a ~16 ms round-trip (~60
// fps). The old 20 ms poll was coarser than the target and capped it near 16
// fps. Simulation *speed* is unaffected: each step advances by
// elapsed-time/timeStepMod (with the remainder carried over), not per-tick, so
// a finer poll just means smaller, more frequent steps -- not a faster sim.
static const int TIMER_POLL_MS = 8;

// The most steps one catch-up is allowed to run. Anything beyond this is time
// the app was not running for (backgrounded, or the machine asleep), and there
// is nothing to be gained by simulating it: the user was not watching, and the
// work would take longer than the gap it is chasing.
static const int MAX_CATCHUP_STEPS = 10;

// How long settleSimulation waits for the logic thread to answer one step
// before giving up. Generous: it only has to exceed the slowest single step a
// circuit can take, and hitting it at all means the core has stopped replying.
static const int SETTLE_STEP_TIMEOUT_MS = 5000;

BEGIN_EVENT_TABLE(MainFrame, wxFrame)
    EVT_MENU(wxID_EXIT,  MainFrame::OnQuit)
    EVT_MENU(wxID_ABOUT, MainFrame::OnAbout)
    EVT_MENU(wxID_HELP_CONTENTS, MainFrame::OnHelpContents)
    EVT_MENU(Help_KeyboardShortcuts, MainFrame::OnKeyboardShortcuts)
    EVT_MENU(wxID_NEW, MainFrame::OnNew)
    EVT_MENU(wxID_OPEN, MainFrame::OnOpen)
    EVT_MENU(wxID_SAVE, MainFrame::OnSave)
    EVT_MENU(wxID_SAVEAS, MainFrame::OnSaveAs)
	EVT_MENU(File_Export, MainFrame::OnExportBitmap)
	EVT_MENU(File_ExportLegacy, MainFrame::OnExportLegacy)
	EVT_MENU(File_ExportV2, MainFrame::OnExportV2)
	EVT_MENU(File_ClipCopy, MainFrame::OnCopyToClipboard)
	
	EVT_MENU(wxID_UNDO, MainFrame::OnUndo)
	EVT_MENU(wxID_REDO, MainFrame::OnRedo)
	EVT_MENU(wxID_CUT, MainFrame::OnCut)
	EVT_MENU(wxID_COPY, MainFrame::OnCopy)
	EVT_MENU(wxID_PASTE, MainFrame::OnPaste)
	
    EVT_MENU(View_Oscope, MainFrame::OnOscope)
    EVT_MENU(View_Gridline, MainFrame::OnViewGridline)
    EVT_MENU(View_WireConn, MainFrame::OnViewWireConn)
    EVT_MENU(wxID_PREFERENCES, MainFrame::OnPreferences)
    EVT_MENU(Edit_TitleBlock, MainFrame::OnTitleBlockSettings)
    
	EVT_TOOL(Tool_Pause, MainFrame::OnPause)
	EVT_TOOL(Tool_Step, MainFrame::OnStep)
	EVT_TOOL(Tool_ZoomIn, MainFrame::OnZoomIn)
	EVT_TOOL(Tool_ZoomOut, MainFrame::OnZoomOut)
	EVT_SCROLL(MainFrame::OnTimeStepModSlider)
	EVT_TOOL(Tool_Lock, MainFrame::OnLock)
	EVT_TOOL(Tool_NewTab, MainFrame::OnNewTab)

	//EVT_MENU(Help_ReportABug, MainFrame::OnReportABug)
	//EVT_MENU(Help_RequestAFeature, MainFrame::OnRequestAFeature)
	EVT_MENU(Help_DownloadLatestVersion, MainFrame::OnDownloadLatestVersion)
	
    //EVT_SIZE(MainFrame::OnSize)
    //EVT_MAXIMIZE(MainFrame::OnMaximize)
    
	EVT_TIMER(TIMER_ID, MainFrame::OnTimer)
	EVT_TIMER(IDLETIMER_ID, MainFrame::OnIdle)
	EVT_TIMER(AUTOSAVE_TIMER_ID, MainFrame::OnAutosaveTimer)

#ifndef __WXOSX__
	EVT_AUINOTEBOOK_PAGE_CHANGED(NOTEBOOK_ID, MainFrame::OnNotebookPage)
	EVT_AUINOTEBOOK_PAGE_CLOSE(NOTEBOOK_ID, MainFrame::OnDeleteTab)
#endif
	
	EVT_CLOSE(MainFrame::OnClose)
END_EVENT_TABLE()

#define ID_TEXTCTRL 5001

// Global print data object:
wxPrintData *g_printData = (wxPrintData*) NULL;


MainFrame::MainFrame(const wxString& title, string cmdFilename)
       : wxFrame(NULL, wxID_ANY, title, wxDefaultPosition, wxSize(1800,900))
{
#ifdef __WXMSW__
    // Frame icon (title bar, taskbar button, Alt-Tab). Loaded by name from the
    // resource compiled in via icon.rc. macOS takes it from the bundle and Linux
    // from the .desktop file, so neither needs this.
    SetIcon(wxICON(appicon));
#endif
	currentCanvas = nullptr;

	// Set default locations
	if (appConfig().appSettings.lastDir == "") lastDirectory = wxGetHomeDir();
	else lastDirectory = appConfig().appSettings.lastDir;  // added cast KAS

	//////////////////////////////////////////////////////////////////////////
    // create a menu bar
	//////////////////////////////////////////////////////////////////////////
    wxMenu *fileMenu = new wxMenu; // FILE MENU
	fileMenu->Append(wxID_NEW, "&New\tCtrl+N", "Create new circuit");
	fileMenu->Append(wxID_OPEN, "&Open\tCtrl+O", "Open circuit");
	fileMenu->Append(wxID_SAVE, "&Save\tCtrl+S", "Save circuit");
	fileMenu->Append(wxID_SAVEAS, "Save &As\tCtrl+Shift+S", "Save circuit");
	fileMenu->AppendSeparator();
	// Tabs are documents, not edits -- they belong beside New and Open.
	fileMenu->Append(Tool_NewTab, "New &Tab\tCtrl+T", "Open a new tab");
	fileMenu->Append(Tool_CloseTab, "&Close Tab\tCtrl+W", "Close the current tab");
	fileMenu->AppendSeparator();
	fileMenu->Append(File_Export, "Export as Image...\tCtrl+E", "Export or copy circuit image");
	fileMenu->Append(File_ExportV2, "Export as V2 (legacy XML)...", "Save a copy in the pre-V3 XML format");
	fileMenu->Append(File_ExportLegacy, "Export as V1.x Compatible...", "Save a copy in the oldest format");
	fileMenu->AppendSeparator();
	// Stock id with no label: wx supplies the platform's own wording and
	// accelerator ("Quit\tCtrl+Q", and macOS moves it to the application menu).
	fileMenu->Append(wxID_EXIT);

    wxMenu *viewMenu = new wxMenu; // VIEW MENU
    // Zoom is on the toolbar and the keyboard but was never in a menu, so it was
    // undiscoverable. Same ids as the toolbar tools -- wx routes tool and menu
    // commands through the same event, so the existing handlers pick these up.
    viewMenu->Append(Tool_ZoomIn, "Zoom &In\tCtrl+=", "Zoom in");
    viewMenu->Append(Tool_ZoomOut, "Zoom &Out\tCtrl+-", "Zoom out");
    viewMenu->AppendSeparator();
    viewMenu->AppendCheckItem(View_Gridline, "Display &Gridlines", "Toggle gridline display");
    viewMenu->AppendCheckItem(View_WireConn, "Display &Wire Connection Points", "Toggle wire connection points");
    viewMenu->AppendSeparator();
    viewMenu->Append(View_Oscope, "&Oscope\tCtrl+G", "Show the Oscope");

    wxMenu *helpMenu = new wxMenu; // HELP MENU
    helpMenu->Append(wxID_HELP_CONTENTS, "&Contents...\tF1", "Show Help system");
	helpMenu->Append(Help_KeyboardShortcuts, "&Keyboard Shortcuts...", "Show keyboard shortcuts");
	helpMenu->AppendSeparator();
	//helpMenu->Append(Help_ReportABug, "Report a bug...");
	//helpMenu->Append(Help_RequestAFeature, "Request a feature...");
#if defined(__APPLE__) || defined(_WIN32)
	helpMenu->Append(Help_DownloadLatestVersion, "Check for Updates...");
#else
	helpMenu->Append(Help_DownloadLatestVersion, "Download latest version...");
#endif
	// An administrator can turn update checking off for a managed deployment, so
	// the organisation owns the installed version. Leave the item visible but
	// disabled: a greyed-out entry explains why nothing happens, where a missing
	// one just looks like the feature vanished.
	if (cl::update::checksDisabled()) {
		helpMenu->Enable(Help_DownloadLatestVersion, false);
	}
	helpMenu->AppendSeparator();
    helpMenu->Append(wxID_ABOUT, "&About...", "Show about dialog");

	wxMenu *editMenu = new wxMenu; // EDIT MENU
	editMenu->Append(wxID_UNDO, "Undo\tCtrl+Z", "Undo last operation");
	editMenu->Append(wxID_REDO, "Redo\tCtrl+Shift+Z", "Redo last operation");
	editMenu->AppendSeparator();
	editMenu->Append(wxID_CUT, "Cut\tCtrl+X", "Cut selection to clipboard");
	editMenu->Append(wxID_COPY, "Copy\tCtrl+C", "Copy selection to clipboard");
	editMenu->Append(wxID_PASTE, "Paste\tCtrl+V", "Paste selection from clipboard");
	editMenu->AppendSeparator();
	editMenu->Append(Edit_TitleBlock, "&Export Settings...", "Choose what exported images say and where they go");
	// wxID_PREFERENCES, not an id of our own: that is what makes macOS lift this
	// into the application menu as "Settings..." with its usual Cmd+, -- which
	// is where a Mac user looks for it, rather than under View. Windows and GTK
	// keep it here at the foot of Edit, which is their convention.
	editMenu->Append(wxID_PREFERENCES, "&Preferences...\tCtrl+,", "Open preferences dialog");

    // now append the freshly created menu to the menu bar...
    wxMenuBar *menuBar = new wxMenuBar();
    menuBar->Append(fileMenu, "&File");
    menuBar->Append(editMenu, "&Edit");
    menuBar->Append(viewMenu, "&View");
    menuBar->Append(helpMenu, "&Help");

    // set checkmarks on the view toggles
    menuBar->Check(View_Gridline, appConfig().appSettings.gridlineVisible);
    menuBar->Check(View_WireConn, appConfig().appSettings.wireConnVisible);
    
    // ... and attach this menu bar to the frame
    SetMenuBar(menuBar);

    // The canvas holds keyboard focus, and menu-bar accelerators don't reach it;
    // meanwhile wxMSW compiles every menu accelerator into the frame's
    // accelerator table, so SetAcceleratorTable would wipe them all. So route the
    // edit shortcuts through a frame CHAR_HOOK, which sees the key first
    // regardless of focus and touches no table. Windows fires an accelerator OR
    // dispatches the key here, never both, so there's no double-firing.
    //   Redo: Ctrl+Shift+Z and Ctrl+Y (Windows convention).
    //   Cut / Copy / Paste: Ctrl+X / Ctrl+C / Ctrl+V.
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent &e) {
        const int k = e.GetKeyCode();
        const bool ctrl = e.ControlDown() || e.CmdDown();
        int cmd = 0;
        if (ctrl && !e.AltDown()) {
            if (e.ShiftDown()) {
                if (k == 'Z' || k == 'z') cmd = wxID_REDO;
            } else {
                if      (k == 'Y' || k == 'y') cmd = wxID_REDO;
                else if (k == 'X' || k == 'x') cmd = wxID_CUT;
                else if (k == 'C' || k == 'c') cmd = wxID_COPY;
                else if (k == 'V' || k == 'v') cmd = wxID_PASTE;
            }
        }
        if (cmd != 0) {
            wxCommandEvent evt(wxEVT_MENU, cmd);
            ProcessWindowEvent(evt);
        } else {
            e.Skip();
        }
    });

	//////////////////////////////////////////////////////////////////////////
    // parse a gate library
	//////////////////////////////////////////////////////////////////////////
	LibraryParse newLib(cl::res::text("cl_gatedefs.xml"));
	gateLibrary().libParser = newLib;
	
	//////////////////////////////////////////////////////////////////////////
    // create a toolbar
	//////////////////////////////////////////////////////////////////////////
	toolBar = new wxToolBar(this, TOOLBAR_ID, wxPoint(0,0), wxDefaultSize, wxTB_HORIZONTAL|wxNO_BORDER| wxTB_FLAT);

	// One toolbar, described once. Each button names its icon twice, the Apple
	// way and ours, and cl::toolbarIcon picks (see ToolbarIcons.h). SF Symbols
	// want 18pt to sit right beside a 24px SVG.
	//
	// Nothing calls SetToolBitmapSize, and that is the point. Naming a size makes
	// wx scale it by whole factors only (wxToolBarBase::AdjustToolBitmapSize),
	// which rounds 125% and 150% displays down to 1x and leaves 24px icons in a
	// bar sized for 30 or 36. Left alone, wx takes the size from the icons
	// themselves and each one rasterizes to fit.
	auto icon = [&](const char* sfSymbol, const char* svgName) {
		return cl::toolbarIcon(toolBar, sfSymbol, 18, svgName, wxSize(24, 24));
	};

	toolBar->AddTool(wxID_NEW, "New", icon("doc.badge.plus", "new"), "New");
	toolBar->AddTool(wxID_OPEN, "Open", icon("folder", "open"), "Open");
	toolBar->AddTool(wxID_SAVE, "Save", icon("square.and.arrow.down", "save"), "Save");
	toolBar->AddSeparator();
	toolBar->AddTool(wxID_UNDO, "Undo", icon("arrow.uturn.backward", "undo"), "Undo");
	toolBar->AddTool(wxID_REDO, "Redo", icon("arrow.uturn.forward", "redo"), "Redo");
	toolBar->AddSeparator();
	toolBar->AddTool(wxID_COPY, "Copy", icon("doc.on.doc", "copy"), "Copy");
	toolBar->AddTool(wxID_PASTE, "Paste", icon("clipboard", "paste"), "Paste");
	toolBar->AddSeparator();
	toolBar->AddTool(Tool_ZoomIn, "Zoom In", icon("plus.magnifyingglass", "zoomin"), "Zoom In");
	toolBar->AddTool(Tool_ZoomOut, "Zoom Out", icon("minus.magnifyingglass", "zoomout"), "Zoom Out");
	toolBar->AddSeparator();
	// Held onto because OnPause and OnLock swap them in as the state changes.
	pauseIcon = icon("pause.fill", "pause");
	playIcon = icon("play.fill", "play");
	lockedIcon = icon("lock.fill", "locked");
	unlockedIcon = icon("lock.open.fill", "unlocked");
	toolBar->AddTool(Tool_Pause, "Pause/Resume", pauseIcon, "Pause/Resume", wxITEM_CHECK);
	toolBar->AddTool(Tool_Step, "Step", icon("forward.frame.fill", "step"), "Step");
	timeStepModSlider = new wxSlider(toolBar, wxID_ANY, appConfig().timeStepMod, 1, 500, wxDefaultPosition, wxSize(125,-1), wxSL_HORIZONTAL);
	wxString oss;
	oss << appConfig().timeStepMod << "ms";
	timeStepModVal = new wxStaticText(toolBar, wxID_ANY, oss, wxDefaultPosition, wxSize(45, -1), wxSUNKEN_BORDER | wxALIGN_RIGHT | wxST_NO_AUTORESIZE);
	// Label + tooltip so it's clear this sets the simulation step size / speed.
	wxStaticText* timeStepModLabel = new wxStaticText(toolBar, wxID_ANY, "Sim step ");
	const wxString stepTip = "Simulation time per step (ms). Lower = faster simulation, higher = slower.";
	timeStepModLabel->SetToolTip(stepTip);
	timeStepModSlider->SetToolTip(stepTip);
	timeStepModVal->SetToolTip(stepTip);
	toolBar->AddControl( timeStepModLabel );
	toolBar->AddControl( timeStepModSlider );
	toolBar->AddControl( timeStepModVal );
	toolBar->AddSeparator();
	toolBar->AddTool(Tool_Lock, "Lock state", unlockedIcon, "Lock state", wxITEM_CHECK);
	toolBar->AddSeparator();
	toolBar->AddTool(wxID_ABOUT, "About", icon("info.circle", "about"), "About");
	toolBar->AddSeparator();
	toolBar->AddTool(Tool_NewTab, "New Tab", icon("plus.square", "newtab"), "New Tab");
#ifdef __WXOSX__
	// Keeps the tools left-aligned under the unified title bar, which otherwise
	// spreads them across the full window width.
	toolBar->AddStretchableSpace();
#endif
	SetToolBar(toolBar);
	toolBar->Show(true);

    // One flat field, keeping the default resize grip. Two artifacts fixed:
    //   - the old second field (never written) left a divider down the middle,
    //     so use a single field;
    //   - the field's sunken 3-D border rendered as a white edge line, because
    //     wx 3.2's native status bar doesn't theme its borders for dark mode
    //     (wxWidgets#25521; real dark-mode support is 3.3+). wxSB_FLAT drops the
    //     border -- and it was the border, not the grip, so the grip stays.
    // Field 0 still carries wx's automatic menu-hover help text.
    CreateStatusBar(1);
    const int fieldStyles[1] = { wxSB_FLAT };
    GetStatusBar()->SetStatusStyles(1, fieldStyles);
    SetStatusText("");

	mainSizer = new wxBoxSizer( wxHORIZONTAL );
	wxBoxSizer* leftPaneSizer = new wxBoxSizer( wxVERTICAL );
	wxSize sz = this->GetClientSize();
	
	// now a gate palette for the library
	gatePalette = new PaletteFrame(this, wxID_ANY, wxDefaultPosition, wxDefaultSize);
	leftPaneSizer->Add( gatePalette, wxSizerFlags(1).Expand().Border(wxALL, 0) );
	leftPaneSizer->Show( gatePalette );
	miniMap = new klsMiniMap(this, wxID_ANY, wxDefaultPosition, wxSize(130, 100));
	leftPaneSizer->Add( miniMap, wxSizerFlags(0).Expand().Border(wxALL, 0) );
	mainSizer->Add( leftPaneSizer, wxSizerFlags(0).Expand().Border(wxALL, 0) );
	
	// set up the panel and make canvases
	gCircuit = new GUICircuit();
	commandProcessor = new wxCommandProcessor();
	gCircuit->SetCommandProcessor(commandProcessor);
	gCircuit->GetCommandProcessor()->SetEditMenu(editMenu);
	gCircuit->GetCommandProcessor()->Initialize();

	// Create splitter for canvasBook (top) and oscope (bottom)
	rightSplitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);
	rightSplitter->SetMinimumPaneSize(100);

#ifdef __WXOSX__
	canvasBook = new wxNotebook(rightSplitter, NOTEBOOK_ID, wxDefaultPosition, wxSize(400,400), wxNB_TOP);
#else
	canvasBook = new wxAuiNotebook(rightSplitter, NOTEBOOK_ID, wxDefaultPosition, wxSize(400,400), wxAUI_NB_CLOSE_ON_ACTIVE_TAB| wxAUI_NB_SCROLL_BUTTONS);
	// wx 3.2's wxAuiNotebook measures its tab strip once and never again, so
	// after a DPI change the tab text scales but the strip keeps its old height
	// and clips the tabs. SetTabCtrlHeight(-1) is the public way to re-measure.
	canvasBook->Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& event) {
		canvasBook->SetTabCtrlHeight(-1);
		event.Skip();
	});
#endif

	//add 1 tab: Left loop to allow for different default
	for (int i = 0; i < 1; i++) {
		canvases.push_back(new GUICanvas(canvasBook, gCircuit, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxWANTS_CHARS));
		wxString oss;
		oss << "Page " << (i+1);
		canvasBook->AddPage(canvases[i], oss);
	}

	currentCanvas = canvases[0];
	gCircuit->setCurrentCanvas(currentCanvas);
	currentCanvas->setMinimap(miniMap);
	currentCanvas->SetFocus();

	// Initialize splitter showing only canvasBook (oscope hidden)
	rightSplitter->Initialize(canvasBook);
	mainSizer->Add( rightSplitter, wxSizerFlags(1).Expand().Border(wxALL, 0) );

	SetSizer( mainSizer);
		
	threadLogic *thread = CreateThread();
	
    if ( thread->Run() != wxTHREAD_NO_ERROR )
    {
       wxLogError("Can't start thread!");
    }
	
	simTimer = new wxTimer(this, TIMER_ID);
	idleTimer = new wxTimer(this, IDLETIMER_ID);
	stopTimers();

	// The cadence pump (see MainFrame.h). One event in flight at a time, so a
	// busy GUI thread cannot accumulate a backlog of pump events.
	// Bound here, but neither the timers nor the thread start until the end of
	// the constructor: a pump event runs drainLogicMessages, which opens the
	// file named on the command line, and offerRecovery below puts up a modal
	// dialog whose nested event loop would dispatch exactly that. The circuit
	// would be torn down and rebuilt underneath the recovery prompt.
	Bind(wxEVT_THREAD, &MainFrame::OnSimPump, this, ID_SIM_PUMP);

	// Setup the "Maximize Catch" flag:
	sizeChanged = false;
	
	oscopePanel = new OscopeFrame(rightSplitter, gCircuit);
	oscopePanel->Hide();
	gCircuit->setOscope(oscopePanel);
	
	toolBar->Realize();

	// Create the print data object:
	g_printData = new wxPrintData;
	g_printData->SetOrientation(wxLANDSCAPE);
	
	this->SetSize( appConfig().appSettings.mainFrameLeft, appConfig().appSettings.mainFrameTop, appConfig().appSettings.mainFrameWidth, appConfig().appSettings.mainFrameHeight );

#ifdef __WXOSX__
	canvasBook->Bind(wxEVT_NOTEBOOK_PAGE_CHANGED, &MainFrame::OnNotebookPage, this);
	Bind(wxEVT_MENU, &MainFrame::OnCloseTab, this, Tool_CloseTab);
#endif

	// Show the main window
	Show(true);

#ifdef __WXOSX__
	NativeWindow_ConfigureTitleBar(this);
#endif

	pendingOpenPath = cmdFilename;

	offerRecovery();

	// Now that the recovery prompt has been answered, let the clock run. Doing
	// this earlier let a pump event load a file while the prompt was still open.
	startTimers(TIMER_POLL_MS);
	simPumpRun = true;
	simPumpThread = std::thread([this]() {
		while (simPumpRun.load()) {
			// Poll well under the step interval so a step fires close to when it is
			// actually due; a coarse poll is what quantised the cadence (see OnTimer).
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
			if (!simPumpRun.load()) break;
			if (simPumpPending.exchange(true)) continue;
			wxQueueEvent(this, new wxThreadEvent(wxEVT_THREAD, ID_SIM_PUMP));
		}
	});

	// Autosave on the GUI thread. It used to run on its own thread, which walked
	// every gate and wire to serialise them while the main thread was free to be
	// editing the same lists, and finished with a wx GUI call from off the GUI
	// thread. A timer handler runs between events, so it cannot overlap an edit
	// -- which is also why the old `handlingEvent` flag is gone: it was a check,
	// not a lock, and the main thread could start work right after it was read.
	autosaveTimer = new wxTimer(this, AUTOSAVE_TIMER_ID);
	applyAutosaveInterval();
	wxInitAllImageHandlers(); //Julian: Added to allow saving all types of image files

	// Colin: for testing dynamic gates
	//DynamicGate* dg = new DynamicGate(currentCanvas, gCircuit, gCircuit->getNextAvailableGateID(), 3, 0, 0, "AND");
}

MainFrame::~MainFrame() {

	saveSettings();

	// Stop the cadence pump before anything it touches goes away.
	simPumpRun = false;
	if (simPumpThread.joinable()) simPumpThread.join();

	stopTimers();
	if (autosaveTimer) autosaveTimer->Stop();
	// Ours no longer: a lock outliving the session that took it is the thing
	// everyone else's users complain about.
	documentLock.release();

	// Shut down the detached thread and wait for it to exit
	simBridge().logicThread->Delete();

	
	simBridge().m_semAllDone.Wait();
	
	
	
	// Delete the various objects
	delete wxGetApp().helpController;
	wxGetApp().helpController = NULL;
	
	
	
	//Edit by Joshua Lansford 10/18/2007.
	//Commented out the delete on the toolbar.
	//wxWidets auto deletes toolBars.  See the destructor for
	//wxFrame.
	//delete toolBar;
	
	
	delete gCircuit;
	gCircuit = NULL;
	
	//Joshua Lansford Edit 10/18/07
	//Removed the delete of systemTime because it was causeing a
	//crash on close.  In stead, I changed it from a pointer
	//to a local var so that it would not need to be deleted.

	delete simTimer;
	simTimer = NULL;
	delete idleTimer;
	idleTimer = NULL;
	delete g_printData;
	g_printData = NULL;
}

threadLogic *MainFrame::CreateThread()
{
	threadLogic *thread = new threadLogic();
    if ( thread->Create() != wxTHREAD_NO_ERROR )
    {
        wxLogError("Can't create thread!");
    }

    wxCriticalSectionLocker enter(simBridge().logicBatchLock);
	simBridge().logicThread = thread;
	
    return thread;
}



// event handlers

void MainFrame::OnClose(wxCloseEvent& event) {
	//Edit by Joshua Lansford 10/18/07
	//Calling Destroy is not what was crashing the system.
	//Deleting simBridge().appSystemTime in MainFrame::~MainFrame
	//was crashing the system.  This problem was solved by
	//replaceing the pointer appSystemTime with the non pointer
	//appSystemTime.  Now it doesn't need to be deleted, and
	//the system doesn't crash on close.
	
	//If Destroy is replaced with Close, then you get in
	//an infinite loop because Close calls this method we
	//are in right now.

	//This synopsis is wrong... See comment above. ~JEL 10/18/07
	
	// The call to destroy the application window was causing abnormal
	// termination.  I'm not sure why, but I'm guessing that after the
	// window was destroyed, there was another reference to the window
	// object (or one of its children) as the application closed down.
	// I modified this event handler to note the destroy request with
	// the static boolean variable below, and then in the presence of
	// such a request close the window.  This more gentle manner of
	// termination seems to allow time for whatever needs to clean up
	// so that the application terminates normally.  KAS 4/26/07
	static bool destroy = false;
	
	quiesceEdits();

	// Allow the user to save the file, unless we are in the midst of terminating the app!!, KAS 4/26/07	
	// destroy postpones destruction until wxWidgets cleans up, KAS 4/26/07
	if (!destroy && !settleUnsavedChanges() && event.CanVeto()) {
		event.Veto();
		resumeTimers(TIMER_POLL_MS);
		return;
	}
	destroy = true;
	removeTempFile();

	//Edit by Joshua Lansford 10/18/07
	//KAS replaced the destroy method with a close method.
	//However the close method simply calls the method we
	//are currently in.  This causes an ininitue loop which
	//wxWidgets detects and terminates.
	//While this did remove the crash on close, it did so
	//by makeing the program simple give up before it ever got
	//to the crashing code.  The destructor of the MainFrame
	//never was being called and the save settings function
	//in it never was being called.
	//See 
	//http://www.wxwidgets.org/manuals/stable/wx_windowdeletionoverview.html
	this->Destroy();
}

void MainFrame::OnQuit(wxCommandEvent& WXUNUSED(event)) {
    // true is to force the frame to close, so pass false to allow OnClose to handle
    Close(false);
}

void MainFrame::OnAbout(wxCommandEvent& WXUNUSED(event)) {
    wxString msg;
    msg.Printf(VERSION_ABOUT_TEXT().c_str());

    wxMessageBox(msg, "About", wxOK | wxICON_INFORMATION, this);
}

void MainFrame::OnNew(wxCommandEvent& WXUNUSED(event)) {
	replaceDocument([this]() { clearDocument(); });
}

void MainFrame::OnOpen(wxCommandEvent& WXUNUSED(event)) {
	replaceDocument([this]() {
		wxFileDialog dialog(this, "Open a circuit", wxEmptyString, wxEmptyString,
			"Circuit files (*.cdl)|*.cdl", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
		dialog.SetDirectory(lastDirectory);
		if (dialog.ShowModal() != wxID_OK) return;
		lastDirectory = dialog.GetDirectory();
		loadCircuitFile(dialog.GetPath().ToStdString(), false);
	});
}

// Timers held and unsaved work settled before `replace` runs, so no dialog it shows can step the sim.
void MainFrame::replaceDocument(const std::function<void()> &replace) {
	quiesceEdits();
	if (settleUnsavedChanges()) replace();
	currentCanvas->Update();
	resumeTimers(TIMER_POLL_MS);
}

// Back to an untitled blank page, with every page pointer moved to page 0 before the rest are freed.
void MainFrame::clearDocument() {
	for (unsigned int i = 0; i < canvases.size(); i++) canvases[i]->clearCircuit();
	{
		// Waits out the logic thread's current batch, so none of its replies about the old circuit outlive this.
		wxCriticalSectionLocker barrier(simBridge().logicBatchLock);
		{
			wxMutexLocker lock(simBridge().mexMessages);
			simBridge().dGUItoLOGIC.clear();
			simBridge().dLOGICtoGUI.clear();
		}
		gCircuit->reInitializeLogicCircuit();
	}
	commandProcessor->ClearCommands();
	commandProcessor->SetMenuStrings();
	showCanvasIndex(0);
	while (canvases.size() > 1) {
		canvasBook->DeletePage(canvases.size() - 1);
		canvases.pop_back();
	}

	SetTitle(VERSION_TITLE());
	removeTempFile();
	documentLock.release();
	openedFilename = "";
	recoveredFrom = "";
	unsavedBeyondHistory = false;
	loadedFileFormat = 3;  // a fresh circuit saves as v3
	saveFormatDecided = false;
}

// What Open and Save As both say about a file someone else holds the lock on.
static wxString openElsewhereWarning(const std::string &holder) {
	return "This circuit is already open elsewhere:\n\n    " + wxString(holder) +
		"\n\nIf you both save it, whoever saves last wins and the other's work is lost.";
}

bool MainFrame::loadCircuitFile( string fileName, bool asCopy ){
	wxASSERT(!simTimer->IsRunning() && !idleTimer->IsRunning());
	wxString path = fileName;

	// Someone else editing this? Advisory only -- we can still open it, and
	// still save over it. The point is that both people find out now rather
	// than by losing an afternoon's work to whoever saves last.
	const std::string holder = asCopy ? std::string() : FileLock::heldBy(fileName);
	if (!holder.empty() && !renderMode().headlessRender) {
		wxMessageDialog dialog(this,
			openElsewhereWarning(holder) + "\n\nOpen a copy instead? (Save will then ask "
			"where to put it, leaving the original alone.)",
			"Circuit Already Open",
			wxYES_NO | wxCANCEL | wxYES_DEFAULT | wxICON_EXCLAMATION);
		dialog.SetYesNoCancelLabels("Open a Copy", "Open Anyway", "Cancel");
		const int answer = dialog.ShowModal();
		if (answer == wxID_CANCEL) return false;
		if (answer == wxID_YES) {
			// A copy: load the contents but hold no path, so Save goes to Save
			// As and cannot land on the file the other session is editing.
			return loadCircuitFile(fileName, /*asCopy=*/true);
		}
	}

	// Read and validate before touching the open document. Everything below this
	// point is destructive -- it clears the canvases and rebinds the window to the
	// new path -- so a file we cannot open has to fail here, while the user's
	// circuit is still on screen and still bound to its own filename.
	cl::LoadResult loaded;
	string loadError;
	if (!CircuitParse::readCircuit(path.ToStdString(), loaded, loadError)) {
		if (!renderMode().headlessRender)
			wxMessageBox(wxString(loadError), "Load Error", wxOK | wxICON_ERROR, this);
		return false;
	}

	clearDocument();
	openedFilename = asCopy ? "" : path;
	// Not in a headless render: that is a read-only pass over the file, and
	// taking the lock there would stomp on whoever actually has it open.
	if (!asCopy && !renderMode().headlessRender) documentLock.acquire(fileName);
	this->SetTitle(VERSION_TITLE() + " - " +
	               (asCopy ? wxFileName(path).GetFullName() + " (copy)" : path));

    CircuitParse cirp(path.ToStdString(), canvases);
	canvases = cirp.applyLoaded(loaded);
	loadedFileFormat = cirp.getLoadedFormatCode();

	//JV - Put pages back into canvas book
	for (unsigned int i = 1; i < canvases.size(); i++) 
	{
		ostringstream oss;
		oss << "Page " << (i + 1);
		canvasBook->AddPage(canvases[i], oss.str(), (i == 0 ? true : false));
	}
	currentCanvas->updateMiniMap();
	mainSizer->Show(rightSplitter);
	currentCanvas->SetFocus();

	// Frame the circuit the way Space does, once the notebook has laid the pages
	// out -- setZoomAll fits to the client size, and right after a load that size
	// is still whatever the pages were created with.
	if (!renderMode().headlessRender) {
		CallAfter([this]() {
			for (unsigned int i = 0; i < canvases.size(); i++) {
				if (canvases[i]->GetClientSize().GetWidth() <= 0) continue;
				canvases[i]->setZoomAll();
			}
			if (currentCanvas != NULL) currentCanvas->Update();
			Refresh();
		});
	}

	// Offer to migrate an older file to the latest format up front. Declining
	// leaves it undecided, so the same choice is offered again when they save.
	// A recovery snapshot is always current-format, so this never fires for one.
	if ((loadedFileFormat == 1 || loadedFileFormat == 2)
	    && !renderMode().headlessRender) {
		wxString v = (loadedFileFormat == 1) ? "V1" : "V2";
		wxMessageDialog dialog(this,
			"This circuit was saved in an older file format (" + v + ").\n\n"
			"Convert it to V3 now? If not, you can convert it later when you save.",
			"Older File Format", wxYES_NO | wxICON_QUESTION);
		dialog.SetYesNoLabels("Convert to V3", "Not Now");
		if (dialog.ShowModal() == wxID_YES) {
			CircuitParse saver(currentCanvas);
			if (saver.saveCircuitV3(fileName, canvases)) {
				loadedFileFormat = 3;
				saveFormatDecided = true;
				commandProcessor->MarkAsSaved();
			} else {
				wxMessageBox("Could not convert the file:\n\n" + saver.getLastError(),
					"Save Error", wxOK | wxICON_ERROR, this);
			}
		}
	}

	return true;
}

void MainFrame::OnSave(wxCommandEvent& WXUNUSED(event)) { saveDocument(); }
void MainFrame::OnSaveAs(wxCommandEvent& WXUNUSED(event)) { saveDocumentAs(); }

// True when it is fine to drop the current circuit: nothing unsaved, the user
// said not to keep it, or it reached disk. Cancel or a failed save is false.
bool MainFrame::settleUnsavedChanges() {
	if (!fileIsDirty()) return true;
	wxMessageDialog dialog( this, "Circuit has not been saved.  Would you like to save it?", "Save Circuit", wxYES_DEFAULT|wxYES_NO|wxCANCEL|wxICON_QUESTION);
	switch (dialog.ShowModal()) {
	case wxID_YES: return saveDocument();
	case wxID_NO:  return true;
	default:       return false;
	}
}

bool MainFrame::saveDocument() {
	return openedFilename == "" ? saveDocumentAs() : writeDocument(openedFilename);
}

// Save, then tell the user how it went: an error if it failed, its caveats if it
// wrote with any. `action` is "Save" or "Export". True when the file was written.
bool MainFrame::saveAndReport(const wxString &path, int format, const wxString &action) {
	cancelCanvasDrags();
	if (!save((string)path, format)) {
		wxMessageBox("Failed to " + action.Lower() + " file:\n\n" + lastSaveError, action + " Error", wxOK | wxICON_ERROR, this);
		return false;
	}
	if (!lastSaveWarnings.empty()) {
		wxString text = "The file was written, but:";
		for (const string &w : lastSaveWarnings) text += "\n\n" + wxString::FromUTF8(w);
		wxMessageBox(text, action + " Warning", wxOK | wxICON_WARNING, this);
	}
	return true;
}

// Write the circuit to `path` as the document's own file.
bool MainFrame::writeDocument(const wxString &path) {
	int format = chooseSaveFormat();
	if (format == -1) return false;  // user cancelled
	if (!saveAndReport(path, format, "Save")) return false;
	removeTempFile();   // the file on disk is now the newer copy
	commandProcessor->MarkAsSaved();
	unsavedBeyondHistory = false;
	return true;
}

// Ask which format to write an old-format file in. v3/new circuits save as v3
// with no prompt; v1/v2 files prompt so opening one never silently upgrades it.
int MainFrame::chooseSaveFormat() {
	if (loadedFileFormat != 1 && loadedFileFormat != 2) return 3;
	if (saveFormatDecided) return loadedFileFormat;  // already answered for this file

	wxString v = (loadedFileFormat == 1) ? "V1" : "V2";
	wxMessageDialog dialog(this,
		"This circuit was opened in an older file format (" + v + ").\n\n"
		"Convert it to V3, or keep " + v + "?\n\n"
		"V3 files cannot be opened by older versions of CedarLogic.",
		"Save Circuit", wxYES_NO | wxCANCEL | wxICON_QUESTION);
	dialog.SetYesNoCancelLabels("Convert to V3", "Keep " + v, "Cancel");

	int result = dialog.ShowModal();
	if (result == wxID_CANCEL) return -1;
	saveFormatDecided = true;  // don't ask again for this file
	if (result == wxID_YES) { loadedFileFormat = 3; return 3; }  // future saves stay v3
	return loadedFileFormat;  // keep the original format
}

bool MainFrame::saveDocumentAs() {

	// After a recovery the circuit has no path of its own; suggest the name of
	// the document it was recovered from rather than making them retype it.
	wxString caption = "Save circuit";
	wxString wildcard = "Circuit files (*.cdl)|*.cdl";
	wxString defaultFilename = recoveredFrom.empty()
		? wxString("") : wxFileName(recoveredFrom).GetFullName();
	wxFileDialog dialog(this, caption, wxEmptyString, defaultFilename, wildcard, wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
	// Where it came from beats where they last were: the point of a recovery is
	// to put the work back roughly where they lost it.
	dialog.SetDirectory(recoveredFrom.empty()
		? lastDirectory : wxFileName(recoveredFrom).GetPath());
	if (dialog.ShowModal() != wxID_OK) return false;
	wxString path = dialog.GetPath();
	// Ask before overwriting a file someone else has open.
	const std::string holder = FileLock::heldBy(path.ToStdString());
	if (!holder.empty()) {
		wxMessageDialog ask(this, openElsewhereWarning(holder) + "\n\nSave over it anyway?",
			"Circuit Already Open", wxYES_NO | wxNO_DEFAULT | wxICON_EXCLAMATION);
		ask.SetYesNoLabels("Save Anyway", "Cancel");
		if (ask.ShowModal() != wxID_YES) return false;
	}
	if (!writeDocument(path)) return false;
	openedFilename = path;
	recoveredFrom = "";   // it has a home of its own now
	documentLock.acquire(path.ToStdString());   // the lock follows the document
	this->SetTitle(VERSION_TITLE() + " - " + path );
	return true;
}

void MainFrame::OnOscope(wxCommandEvent& WXUNUSED(event)) {
	if (rightSplitter->IsSplit()) {
		rightSplitter->Unsplit(oscopePanel);
	} else {
		oscopePanel->Show();
		rightSplitter->SplitHorizontally(canvasBook, oscopePanel, -250);
	}
}

void MainFrame::OnViewGridline(wxCommandEvent& event) {
	appConfig().appSettings.gridlineVisible = event.IsChecked();
	if (currentCanvas != NULL) currentCanvas->Update();
}

void MainFrame::OnViewWireConn(wxCommandEvent& event) {
	appConfig().appSettings.wireConnVisible = event.IsChecked();
	if (currentCanvas != NULL) currentCanvas->Update();
}

void MainFrame::OnPreferences(wxCommandEvent& event) {
	SettingsDialog dlg(this);
	if (dlg.ShowModal() == wxID_OK) {
		appConfig().appSettings.wireConnVisible = dlg.getWireConnVisible();
		appConfig().appSettings.wireConnRadius = (float)dlg.getWireConnRadius();
		appConfig().appSettings.pinHitZone = (float)dlg.getPinHitZone();
		appConfig().appSettings.wireHitZone = (float)dlg.getWireHitZone();
		appConfig().appSettings.gridlineVisible = dlg.getGridlineVisible();
		appConfig().appSettings.rightClickRotate = dlg.getRightClickRotate();
		appConfig().appSettings.refreshRate = dlg.getRefreshRate();
		appConfig().appSettings.autosaveSeconds = dlg.getAutosaveSeconds();
		applyAutosaveInterval();

		// The same two settings are reachable from the View menu; keep its
		// checkmarks in step with what the dialog just wrote.
		GetMenuBar()->Check(View_Gridline, appConfig().appSettings.gridlineVisible);
		GetMenuBar()->Check(View_WireConn, appConfig().appSettings.wireConnVisible);

		if (currentCanvas != NULL) currentCanvas->Update();
	}
}

void MainFrame::OnTitleBlockSettings(wxCommandEvent& WXUNUSED(event)) { editTitleBlockSettings(this); }

static wxString downloadsFolder() {
	return wxStandardPaths::Get().GetUserDir(wxStandardPaths::Dir_Downloads);
}

bool MainFrame::editTitleBlockSettings(wxWindow* parent) {
	TitleBlockDialog dialog(parent, appConfig().titleBlock, appConfig().exporting, downloadsFolder());
	if (dialog.ShowModal() != wxID_OK) return false;
	appConfig().titleBlock = dialog.getSettings();
	appConfig().exporting = dialog.getExporting();
	saveSettings();
	return true;
}

// Cadence pump event (posted from simPumpThread). Runs the same work the two
// wxTimers do, but arrives as a normal queued message so mouse/paint traffic
// can't starve it. Gated on the timers actually running, so pause/resume and the
// panic stop still control whether the sim advances. Both handlers are already
// self-limiting (OnTimer no-ops until refreshRate has elapsed; OnIdle just drains
// whatever the logic thread has queued), so the extra calls are cheap no-ops.
void MainFrame::OnSimPump(wxThreadEvent& WXUNUSED(event)) {
	simPumpPending = false;
	if (simTimer && simTimer->IsRunning())   stepSimulation();
	if (idleTimer && idleTimer->IsRunning()) drainLogicMessages();
}

void MainFrame::OnTimer(wxTimerEvent& event) { stepSimulation(); }

void MainFrame::stepSimulation() {
	if (!(currentCanvas->getCircuit()->isReadyToStep())) return;
	// Step as soon as a whole step's worth of wall time has accrued. Gating on
	// refreshRate instead quantised the sim to the GUI poll interval: a 25ms step
	// could only land on a ~16ms grid, giving alternating 16/32ms gaps forever.
	// Since the oscilloscope plots one sample per step, that 2:1 jitter was
	// exactly the uneven trace (and the uneven clock on the canvas).
	if (simBridge().appSystemTime.Time() < appConfig().timeStepMod) return;
	simBridge().appSystemTime.Pause();
	if (gCircuit->panic) return;

	const long step = appConfig().timeStepMod;
	long elapsed = simBridge().appSystemTime.Time();

	// Cap how much wall time a single step is allowed to make up. The clock runs
	// whether or not the app does, so backgrounding the window or sleeping the
	// machine hands the next step the whole gap at once. Simulating minutes of
	// circuit takes longer than the minutes took to pass, which is precisely what
	// the overload check measures, so an uncapped catch-up reported an overload
	// every time the user came back. Past the cap, drop the backlog instead: the
	// simulation resumes where it left off rather than racing to a wall clock
	// nobody was watching.
	const long maxCatchUp = step * MAX_CATCHUP_STEPS;
	const bool over = elapsed > maxCatchUp;
	// A large gap has two possible causes, and they need opposite treatment. If
	// the core spent that time working, the circuit is genuinely too heavy and
	// the overload check must still see it. If the core was idle, nothing was
	// running and there is nothing to report. Compare the gap against the work.
	const bool coreWasBusy = gCircuit->lastLogicTime * 2 >= elapsed;
	const bool stalled = over && !coreWasBusy;
	if (over) elapsed = maxCatchUp;  // cap either way, so one step cannot spiral

	gCircuit->lastTime = (int)elapsed;
	gCircuit->lastTimeMod = (int)step;
	gCircuit->lastNumSteps = (int)(elapsed / step);
	gCircuit->catchingUp = stalled;
	gCircuit->sendMessageToCore(klsMessage::Message(klsMessage::MT_STEPSIM, new klsMessage::Message_STEPSIM(elapsed / step)));
	currentCanvas->getCircuit()->setReadyToStep(false);
	// After a dropped backlog the leftover is meaningless, so start clean.
	simBridge().appSystemTime.Start(stalled ? 0 : elapsed % step);
}

void MainFrame::OnIdle(wxTimerEvent& event) { drainLogicMessages(); }

// Run the simulation to a fixed point. See MainFrame.h.
//
// A headless render used to photograph the circuit mid-flight: load it, pump
// the event loop once, draw. How far the logic thread had got by then came down
// to thread scheduling, so the same file rendered twice could differ -- a net
// came out driven in one run and high-impedance in the next. That left the
// golden-image harness unable to tell a real change from a coin toss.
//
// Stepping to a fixed point removes the race at its source rather than papering
// over it with a sleep: keep stepping until a whole step goes by with no wire
// changing state, and the picture is of the settled circuit every time.
bool MainFrame::settleSimulation(int maxSteps) {
	if (gCircuit == nullptr) return true;

	// Take sole charge of stepping. A running sim timer would interleave steps
	// of its own with the ones below, which is the race being removed here.
	stopTimers();

	auto wireStates = [&]() {
		std::vector<StateType> snapshot;
		for (const auto &w : gCircuit->wires()) {
			if (!w.second) continue;
			for (StateType s : w.second->getState()) snapshot.push_back(s);
		}
		return snapshot;
	};

	// One synchronized step: ask for it, then wait for the core's answer.
	// isReadyToStep() goes back to true when MT_DONESTEP is drained, and draining
	// that is also what applies the step's wire states, so it marks the point
	// where the step is fully visible here.
	auto stepOnce = [&]() {
		gCircuit->setReadyToStep(false);
		gCircuit->sendMessageToCore(klsMessage::Message(
			klsMessage::MT_STEPSIM, new klsMessage::Message_STEPSIM(1)));
		const wxLongLong deadline =
			wxGetLocalTimeMillis() + SETTLE_STEP_TIMEOUT_MS;
		while (!gCircuit->isReadyToStep() && wxGetLocalTimeMillis() < deadline) {
			drainLogicMessages();
			if (gCircuit->isReadyToStep()) break;
			wxMilliSleep(1);
		}
		drainLogicMessages();   // anything queued behind the DONESTEP
		return gCircuit->isReadyToStep();
	};

	// Apply anything the load left in flight, then let the first synchronized
	// step set the baseline. Comparing against the state as loaded would mean
	// comparing against however much had been applied by then.
	drainLogicMessages();
	if (!stepOnce()) return false;
	std::vector<StateType> before = wireStates();

	for (int step = 1; step < maxSteps; step++) {
		if (!stepOnce()) return false;             // the core stopped answering
		std::vector<StateType> after = wireStates();
		if (after == before) return true;          // a step changed nothing
		before.swap(after);
	}
	return false;   // still moving: a clock, or something that never settles
}

void MainFrame::drainLogicMessages() {
	// Swap under mexMessages, then parse unlocked: parsing may send, and must never wait on a logic batch.
	deque< klsMessage::Message > batch;
	{
		wxMutexLocker lock(simBridge().mexMessages);
		batch.swap(simBridge().dLOGICtoGUI);
	}
	while (!batch.empty()) {
		gCircuit->parseMessage(batch.front());
		batch.pop_front();
	}

	if (mainSizer == NULL) return;

	if (!pendingOpenPath.empty()) {
		wxString path;
		path.swap(pendingOpenPath);
		replaceDocument([this, path]() { loadCircuitFile(path.ToStdString(), false); });
	}
	
	if ( gCircuit->panic ) {
		gCircuit->panic = false;
		toolBar->ToggleTool( Tool_Pause, true );
		setToolIcon(Tool_Pause, playIcon, "play.fill");
		simTimer->Stop();
		simBridge().appSystemTime.Start(0);
		simBridge().appSystemTime.Pause();
		//Edit by Joshua Lansford 11/24/06
		//I have overloaded the meaning of panic
		//panic is now also used to pause the system.
		//thus we don't want to shout if we are just pausing
		//This edit was made so that the Z_80LogicGate
		//can 'step' through instructions.
		//see the location were pausing is set to true
		//for further explination in GUICircuit::parseMessage
		if( !gCircuit->pausing ){
			// Say it in the status bar rather than a modal box. The simulation has
			// already stopped and the toolbar shows play, so the user can see that
			// something happened; a dialog on top of that only demands a click.
			SetStatusText("Simulation paused: the circuit needs more time per step. "
			              "Raise 'Sim step' on the toolbar, then press play.");
		}
		gCircuit->pausing = false;
	}

	if( sizeChanged ) {	
		sizeChanged = false;
		wxSizeEvent temp;
	}
}
void MainFrame::OnSize(wxSizeEvent& event) {
	if (currentCanvas != NULL) currentCanvas->Update();
	if (mainSizer != NULL) mainSizer->Layout();
}

void MainFrame::OnMaximize(wxMaximizeEvent& event) {
	// Setup the "Maximize Catch" flag:
	sizeChanged = true;
}

#ifdef __WXOSX__
void MainFrame::OnNotebookPage(wxBookCtrlEvent& event) {
#else
void MainFrame::OnNotebookPage(wxAuiNotebookEvent& event) {
#endif
	long canvasID = event.GetSelection();
	if (currentCanvas == NULL || canvases[canvasID] == currentCanvas) return;
	//**********************************
	//Edit by Joshua Lansford 4/9/07
	//This edit is to make the minimap
	//only be controled by the current
	//Canvase.
	//This will avoid the minimap
	//spazing out when the mainFrame is
	//resized
	currentCanvas->setMinimap( NULL );
	//End of Edit*********************
	currentCanvas = canvases[canvasID];
	gCircuit->setCurrentCanvas(currentCanvas);
	currentCanvas->setMinimap(miniMap);
	currentCanvas->SetFocus();
	currentCanvas->Update();
}

void MainFrame::OnUndo(wxCommandEvent& event) {
	// Quiesce the sim timers while the command re-runs its structural edits -- the
	// same guard the New/Open/Close handlers use. Undo/redo mutate the gate/wire
	// lists and fire core messages; with a running simulation the step timer is
	// concurrently syncing wire state and repainting (MT_DONESTEP), and the two
	// race and crash. Pausing the sim by hand avoids it, and so does this.
	quiesceEdits();
	// Switch to the page this command affects, so an undo on another tab is shown
	// where it happens instead of silently changing an off-screen page.
	klsCommand *cmd = (klsCommand *)commandProcessor->GetCurrentCommand();
	if (cmd != NULL) switchToCanvas(cmd->getCanvas());
	if (cmd != NULL && !commandProcessor->Undo()) discardBrokenHistory("undo", cmd);
	// Tab commands can't be followed by pointer; they name a page to show after.
	else if (cmd != NULL) { int p = cmd->pageToShow(true); if (p >= 0) showCanvasIndex(p); }
	resumeTimers(TIMER_POLL_MS);
	currentCanvas->Update();
}

void MainFrame::OnRedo(wxCommandEvent& event) {
	quiesceEdits();
	// The redo target is the command just after the current position; switch to
	// its page before re-doing it (see OnUndo).
	wxList &cmds = commandProcessor->GetCommands();
	wxCommand *current = commandProcessor->GetCurrentCommand();
	klsCommand *cmd = NULL;
	if (current == NULL) {
		if (!cmds.IsEmpty()) cmd = (klsCommand *)cmds.GetFirst()->GetData();
	} else {
		wxList::compatibility_iterator node = cmds.Find(current);
		if (node && node->GetNext()) cmd = (klsCommand *)node->GetNext()->GetData();
	}
	if (cmd != NULL) switchToCanvas(cmd->getCanvas());
	if (cmd != NULL && !commandProcessor->Redo()) discardBrokenHistory("redo", cmd);
	else if (cmd != NULL) { int p = cmd->pageToShow(false); if (p >= 0) showCanvasIndex(p); }
	resumeTimers(TIMER_POLL_MS);
	currentCanvas->Update();
}

// Ids are never reused, so a step that cannot replay means the history no longer fits the circuit: drop all of it.
void MainFrame::discardBrokenHistory(const wxString &action, wxCommand *cmd) {
	SetStatusText("Could not " + action + " \"" + cmd->GetName() + "\", so the undo history was cleared.");
	commandProcessor->ClearCommands();   // frees `cmd`
	commandProcessor->SetMenuStrings();
	unsavedBeyondHistory = true;
}

// History, tab, lock, write and document changes would strand or capture a half-done edit, so end it first.
void MainFrame::cancelCanvasDrags() {
	for (GUICanvas *canvas : canvases)
		if (canvas->isBusy()) canvas->cancelDrag();
}

// Nothing half-made on a canvas and no sim step, before an action that rewrites the circuit.
void MainFrame::quiesceEdits() {
	cancelCanvasDrags();
	pauseTimers();
}

bool MainFrame::anyCanvasBusy() const {
	for (GUICanvas *canvas : canvases)
		if (canvas->isBusy()) return true;
	return false;
}

void MainFrame::showCanvasIndex(int idx) {
	if (idx < 0 || idx >= (int)canvases.size()) return;
	GUICanvas *target = canvases[idx];
	// ChangeSelection switches without firing a page-changed event (which would
	// re-enter mid-undo); mirror the state OnNotebookPage would set, by hand.
	// currentCanvas may be a just-removed (hidden) page here, so guard it.
	canvasBook->ChangeSelection(idx);
	if (currentCanvas != NULL && currentCanvas != target) currentCanvas->setMinimap(NULL);
	currentCanvas = target;
	gCircuit->setCurrentCanvas(currentCanvas);
	currentCanvas->setMinimap(miniMap);
}

void MainFrame::switchToCanvas(GUICanvas *canvas) {
	if (canvas == NULL || canvas == currentCanvas) return;
	for (size_t i = 0; i < canvases.size(); i++) {
		if (canvases[i] == canvas) {
			// ChangeSelection switches the tab WITHOUT firing a page-changed
			// event -- SetSelection would, re-entering the GUI mid-undo. Mirror
			// the parts of OnNotebookPage we actually need, by hand.
			canvasBook->ChangeSelection(i);
			currentCanvas->setMinimap(NULL);
			currentCanvas = canvas;
			gCircuit->setCurrentCanvas(currentCanvas);
			currentCanvas->setMinimap(miniMap);
			break;
		}
	}
}

void MainFrame::OnCut(wxCommandEvent& event) {
	currentCanvas->cutSelectionToClipboard();
}

void MainFrame::OnCopy(wxCommandEvent& event) {
	currentCanvas->copyBlockToClipboard();
}

void MainFrame::OnPaste(wxCommandEvent& event) {
	currentCanvas->pasteBlockFromClipboard();
}

// Open the folder an image went to, with the image picked out where the system can do that.
static void showInFolder(const wxString& path) {
#if defined(__WXMSW__)
	wxExecute("explorer.exe /select,\"" + path + "\"", wxEXEC_ASYNC);
#elif defined(__WXOSX__)
	wxExecute("open -R \"" + path + "\"", wxEXEC_ASYNC);
#else
	wxLaunchDefaultApplication(wxFileName(path).GetPath());
#endif
}

static bool copyToClipboard(const wxBitmap& bitmap) {
	if (!wxTheClipboard->Open()) return false;
	const bool copied = wxTheClipboard->SetData(new wxBitmapDataObject(bitmap));
	wxTheClipboard->Flush();
	wxTheClipboard->Close();
	return copied;
}

// Write the page to `path`, in the format its extension names.
bool MainFrame::saveImage(const wxString& path, const ImageOptions& options,
                          const cl::render::TitleBlock& block) {
	const wxString format = wxFileName(path).GetExt().Lower();
	if (format == "svg") {
		// Vector SVG through the Scene seam (Skia) -- the same renderer the canvas uses,
		// so the export is faithful.
		const GUICanvas::ExportSize size = currentCanvas->svgSize(block, options.lineWeight);
		return renderToSvgSkia(path, size.width, size.height, options.grid, !options.color,
		                       options.connections, size.strokeScale, block);
	}
	const wxBitmap bitmap = getBitmap(options, block);
	wxLogNull quiet;   // the caller says what went wrong
	return bitmap.SaveFile(path, format == "bmp" ? wxBITMAP_TYPE_BMP : wxBITMAP_TYPE_PNG);
}

void MainFrame::OnExportBitmap(wxCommandEvent& event) {
	// Create unified export dialog with horizontal layout
	wxDialog exportDialog(this, wxID_ANY, "Export as Image", wxDefaultPosition, wxDefaultSize);
	wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

	// Preview panel — sized dynamically on first render, by how much room there is.
	const int previewMaxW = 560, previewMaxH = 340;
	std::function<void()> lookCloser;   // once there is something to look at
	ExportThumbnail* thumbnail = new ExportThumbnail(&exportDialog, [&lookCloser]() { lookCloser(); });
	mainSizer->Add(thumbnail, 0, wxALL | wxALIGN_CENTER_HORIZONTAL, 15);

	// The one thing to answer every time, so it stands apart and gets the focus: does it
	// work, and if not, why?
	using cl::render::TitleFieldId;
	TitleBlockSettings& blockSettings = appConfig().titleBlock;
	ExportSettings& exporting = appConfig().exporting;
	wxStaticBoxSizer* aboutBox = new wxStaticBoxSizer(wxVERTICAL, &exportDialog, "About this circuit");
	wxWindow* about = aboutBox->GetStaticBox();
	about->SetFont(about->GetFont().Bold());
	auto aboutLabel = [&](const wxString& text) {
		wxStaticText* label = new wxStaticText(about, wxID_ANY, text);
		label->SetFont(exportDialog.GetFont());
		return label;
	};
	wxStaticText* statusLabel = aboutLabel("Status");
	wxChoice* statusChoice = new wxChoice(about, wxID_ANY);
	for (const char* choice : { "Choose...", "Working", "Not working", "Not tested" })   // as in CircuitStatus
		statusChoice->Append(choice);
	wxStaticText* notesLabel = aboutLabel("Notes");
	wxTextCtrl* notesBox = new wxTextCtrl(about, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE);
	notesBox->SetMinSize(wxSize(-1, exportDialog.GetCharHeight() * 3));
	for (wxWindow* control : { (wxWindow*)statusChoice, (wxWindow*)notesBox })
		control->SetFont(exportDialog.GetFont());
	wxBoxSizer* statusSizer = new wxBoxSizer(wxHORIZONTAL);
	statusSizer->Add(statusLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
	statusSizer->Add(statusChoice, 0, wxALIGN_CENTER_VERTICAL);
	aboutBox->Add(statusSizer, 0, wxEXPAND | wxALL, 8);
	aboutBox->Add(notesLabel, 0, wxLEFT | wxRIGHT, 8);
	aboutBox->Add(notesBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

	// Grid option
	wxCheckBox* gridCheck = new wxCheckBox(&exportDialog, wxID_ANY, "Include grid lines");
	gridCheck->SetValue(exporting.grid);
	wxCheckBox* connectionsCheck = new wxCheckBox(&exportDialog, wxID_ANY, "Include connection points");
	connectionsCheck->SetValue(exporting.connections);
	connectionsCheck->SetToolTip("The dots at the ends of wires. Where wires join, there is always a dot.");

	// Title block option
	wxCheckBox* titleBlockCheck = new wxCheckBox(&exportDialog, wxID_ANY, "Include title block");
	titleBlockCheck->SetValue(blockSettings.include);
	wxChoice* layoutChoice = new wxChoice(&exportDialog, wxID_ANY);
	for (const cl::render::TitleBlockPlaceInfo& info : cl::render::titleBlockPlaces())
		layoutChoice->Append(info.name);
	wxButton* blockSettingsBtn = new wxButton(&exportDialog, wxID_ANY, "Settings...");
	// Only the pages with something on them, and the one being looked at.
	std::vector<GUICanvas*> pages;
	for (GUICanvas* page : canvases)
		if (page == currentCanvas || !page->getGateList()->empty() || !page->getWireList()->empty())
			pages.push_back(page);
	auto pageNumber = [this](GUICanvas* page) {
		return (int)(std::find(canvases.begin(), canvases.end(), page) - canvases.begin()) + 1;
	};
	wxStaticText* pageLabel = new wxStaticText(&exportDialog, wxID_ANY, "Page");
	wxChoice* pageChoice = new wxChoice(&exportDialog, wxID_ANY);
	for (GUICanvas* page : pages) pageChoice->Append(wxString::Format("%d", pageNumber(page)));
	pageChoice->SetSelection(std::find(pages.begin(), pages.end(), currentCanvas) - pages.begin());
	wxBoxSizer* titleBlockSizer = new wxBoxSizer(wxHORIZONTAL);
	titleBlockSizer->Add(titleBlockCheck, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
	titleBlockSizer->Add(layoutChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
	titleBlockSizer->Add(blockSettingsBtn, 0, wxALIGN_CENTER_VERTICAL);
	titleBlockSizer->AddStretchSpacer();
	titleBlockSizer->Add(pageLabel, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, 10);
	titleBlockSizer->Add(pageChoice, 0, wxALIGN_CENTER_VERTICAL);
	pageLabel->Show(pages.size() > 1);
	pageChoice->Show(pages.size() > 1);
	titleBlockSizer->AddStretchSpacer();
	wxBoxSizer* includeSizer = new wxBoxSizer(wxVERTICAL);
	includeSizer->Add(gridCheck);
	includeSizer->Add(connectionsCheck, 0, wxTOP, 6);
	titleBlockSizer->Add(includeSizer, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 10);
	mainSizer->Add(titleBlockSizer, 0, wxLEFT | wxRIGHT | wxEXPAND, 15);

	// What the title block says about the circuit. Only fields turned on in the
	// settings are asked for.
	auto details = [this]() -> PageDetails& { return currentCanvas->pageDetails; };
	// They scroll when there are more than the screen has room for.
	wxScrolledWindow* detailsPanel = new wxScrolledWindow(&exportDialog, wxID_ANY, wxDefaultPosition,
	                                                      wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL);
	detailsPanel->SetScrollRate(0, exportDialog.GetCharHeight());
	auto textBox = [&exportDialog, detailsPanel](const wxString& value) {
		wxTextCtrl* box = new wxTextCtrl(detailsPanel, wxID_ANY, value);
		box->SetMinSize(wxSize(exportDialog.GetCharWidth() * 24, -1));
		return box;
	};
	wxTextCtrl* authorBox = textBox("");

	// Filled in by the app, but open to correction. A correction is for this export
	// only: kept any longer, an old date or file name could end up on a new image.
	std::map<TitleFieldId, wxTextCtrl*> automaticBoxes;
	for (TitleFieldId id : { TitleFieldId::FileName, TitleFieldId::Page, TitleFieldId::Date,
	                         TitleFieldId::AppVersion, TitleFieldId::FileFormat })
		automaticBoxes[id] = textBox(automaticTitleValue(id));
	automaticBoxes[TitleFieldId::FileName]->SetHint("Not saved yet");
	automaticBoxes[TitleFieldId::FileFormat]->SetHint("Not saved yet");
	wxBitmapButton* nowBtn = new wxBitmapButton(detailsPanel, wxID_ANY,
		cl::toolbarIcon(&exportDialog, "clock", 14, "clock", wxSize(16, 16)));
	nowBtn->SetToolTip("Use the current date and time");
	nowBtn->SetName("Use the current date and time");   // for screen readers

	struct Detail {
		TitleFieldId id;
		wxWindow* control;
		wxWindow* button;   // beside the control, if any
		wxStaticText* label;
		int customId;       // which custom field, if it is one
	};
	std::vector<Detail> detailRows = {
		{ TitleFieldId::Author, authorBox, nullptr, nullptr, 0 },
	};
	for (const auto& box : automaticBoxes)
		detailRows.push_back({ box.first, box.second,
		                       box.first == TitleFieldId::Date ? nowBtn : nullptr, nullptr, 0 });
	for (Detail& row : detailRows)
		row.label = new wxStaticText(detailsPanel, wxID_ANY, cl::render::titleFieldInfo(row.id).name);
	wxFlexGridSizer* detailsGrid = new wxFlexGridSizer(4, 6, 10);
	detailsGrid->AddGrowableCol(1, 1);
	detailsGrid->AddGrowableCol(3, 1);
	detailsPanel->SetSizer(detailsGrid);
	mainSizer->Add(detailsPanel, 0, wxLEFT | wxRIGHT | wxTOP | wxEXPAND, 15);
	mainSizer->Add(aboutBox, 0, wxLEFT | wxRIGHT | wxTOP | wxEXPAND, 15);
	about->MoveAfterInTabOrder(detailsPanel);   // the Tab key goes in the order they are seen

	auto findCustom = [&blockSettings](int id) -> CustomTitleField* {
		for (CustomTitleField& field : blockSettings.custom)
			if (field.id == id) return &field;
		return nullptr;   // deleted while this dialog was open
	};

	// Show the settings as they are now, and ask only for what the block will use.
	auto showSettings = [&]() {
		for (const CustomTitleField& field : blockSettings.custom) {
			auto row = std::find_if(detailRows.begin(), detailRows.end(),
				[&field](const Detail& r) { return r.customId == field.id; });
			if (row == detailRows.end()) {
				wxTextCtrl* box = textBox("");
				detailRows.push_back({ TitleFieldId::Custom, box, nullptr,
				                       new wxStaticText(detailsPanel, wxID_ANY, ""), field.id });
				row = detailRows.end() - 1;
			}
			row->label->SetLabelText(wxString::FromUTF8(field.name));
			const auto own = details().custom.find(field.id);
			static_cast<wxTextCtrl*>(row->control)->ChangeValue(
				field.perPage && own != details().custom.end() ? own->second
				                                             : wxString::FromUTF8(field.value));
		}
		authorBox->ChangeValue(wxString::FromUTF8(blockSettings.author));
		statusChoice->SetSelection((int)details().status);
		notesBox->ChangeValue(details().notes);
		layoutChoice->SetSelection((int)blockSettings.place);
		layoutChoice->Enable(blockSettings.include);
	};
	auto arrangeDetails = [&]() {
		detailsGrid->Clear(false);
		// In the user's order. A row whose attribute was deleted sorts last, to be hidden.
		const std::vector<TitleBlockSettings::FieldRef> order = blockSettings.orderedFields();
		auto position = [&order](const Detail& row) {
			return std::find(order.begin(), order.end(),
			                 TitleBlockSettings::FieldRef{ row.id, row.customId });
		};
		std::stable_sort(detailRows.begin(), detailRows.end(),
			[&position](const Detail& a, const Detail& b) { return position(a) < position(b); });
		wxWindow* previous = nullptr;   // the Tab key follows the same order
		for (const Detail& row : detailRows) {
			if (previous) row.control->MoveAfterInTabOrder(previous);
			previous = row.control;
			if (row.button) {
				row.button->MoveAfterInTabOrder(previous);
				previous = row.button;
			}
			bool wanted = blockSettings.include;
			if (row.customId) {
				const CustomTitleField* field = findCustom(row.customId);
				wanted = wanted && field && field->shown;
			} else {
				wanted = wanted && blockSettings.isShown(row.id) &&
					(row.id != TitleFieldId::Page || canvases.size() > 1);
			}
			row.label->Show(wanted);
			row.control->Show(wanted);
			if (row.button) row.button->Show(wanted);
			if (!wanted) continue;
			wxBoxSizer* cell = new wxBoxSizer(wxHORIZONTAL);
			cell->Add(row.control, 1, wxALIGN_CENTER_VERTICAL);
			if (row.button) cell->Add(row.button, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
			detailsGrid->Add(row.label, 0, wxALIGN_CENTER_VERTICAL);
			detailsGrid->Add(cell, 1, wxEXPAND);
		}
		// The box is there for whatever is left in it.
		const bool wantStatus = blockSettings.include && blockSettings.isShown(TitleFieldId::Status);
		const bool wantNotes = blockSettings.include && blockSettings.isShown(TitleFieldId::Notes);
		notesLabel->SetLabel(details().status == CircuitStatus::NotWorking ? "Notes: what doesn't work, and why?"
		                   : details().status == CircuitStatus::NotTested ? "Notes: why wasn't it tested?"
		                   : "Notes");
		mainSizer->Show(aboutBox, wantStatus || wantNotes, true);
		statusLabel->Show(wantStatus);
		statusChoice->Show(wantStatus);
		notesLabel->Show(wantNotes);
		notesBox->Show(wantNotes);
	};
	showSettings();
	arrangeDetails();

	// Keep what is typed as it is typed: `typed` for this export, the rest for next
	// time too.
	std::map<TitleFieldId, wxString> typed;
	auto storeDetails = [&]() {
		for (const auto& box : automaticBoxes) typed[box.first] = box.second->GetValue();
		blockSettings.include = titleBlockCheck->GetValue();
		blockSettings.place = cl::render::titleBlockPlaces()[layoutChoice->GetSelection()].place;
		blockSettings.author = authorBox->GetValue().utf8_string();
		details().status = (CircuitStatus)statusChoice->GetSelection();
		details().notes = notesBox->GetValue();
		for (const Detail& row : detailRows) {
			CustomTitleField* field = row.customId ? findCustom(row.customId) : nullptr;
			if (!field) continue;
			const wxString value = static_cast<wxTextCtrl*>(row.control)->GetValue();
			if (!field->perPage) field->value = value.utf8_string();
			else if (value != wxString::FromUTF8(field->value)) details().custom[field->id] = value;
			else details().custom.erase(field->id);
		}
	};
	storeDetails();   // the image shows the values in the boxes from the start

	// The choices about the image itself, side by side
	mainSizer->AddSpacer(10);
	wxBoxSizer* optionsSizer = new wxBoxSizer(wxHORIZONTAL);

	// Output style box with better spacing
	wxStaticBoxSizer* styleBox = new wxStaticBoxSizer(wxVERTICAL, &exportDialog, "Output style");
	wxRadioButton* colorRadio = new wxRadioButton(&exportDialog, wxID_ANY, "Color", wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	wxRadioButton* bwRadio = new wxRadioButton(&exportDialog, wxID_ANY, "Black && White");
	(exporting.color ? colorRadio : bwRadio)->SetValue(true);
	styleBox->Add(colorRadio, 0, wxALL, 5);
	styleBox->Add(bwRadio, 0, wxALL, 5);
	optionsSizer->Add(styleBox, 1, wxRIGHT | wxEXPAND, 10);

	wxStaticBoxSizer* weightBox = new wxStaticBoxSizer(wxVERTICAL, &exportDialog, "Lines");
	wxRadioButton* normalLines = new wxRadioButton(&exportDialog, wxID_ANY, "Normal", wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	wxRadioButton* boldLines = new wxRadioButton(&exportDialog, wxID_ANY, "Bold");
	(exporting.bold ? boldLines : normalLines)->SetValue(true);
	weightBox->Add(normalLines, 0, wxALL, 5);
	weightBox->Add(boldLines, 0, wxALL, 5);
	optionsSizer->Add(weightBox, 1, wxLEFT | wxRIGHT | wxEXPAND, 10);

	wxStaticBoxSizer* formatBox = new wxStaticBoxSizer(wxVERTICAL, &exportDialog, "Format");
	const std::vector<wxString> formats = { "png", "svg", "bmp" };
	std::vector<wxRadioButton*> formatRadios;
	for (const wxString& format : formats) {
		wxRadioButton* radio = new wxRadioButton(&exportDialog, wxID_ANY, format.Upper(), wxDefaultPosition,
		                                         wxDefaultSize, formatRadios.empty() ? wxRB_GROUP : 0);
		formatBox->Add(radio, 0, wxALL, 5);
		formatRadios.push_back(radio);
		if (format == wxString(exporting.format)) radio->SetValue(true);
	}
	optionsSizer->Add(formatBox, 1, wxLEFT | wxRIGHT | wxEXPAND, 10);

	// Resolution box with better spacing
	wxStaticBoxSizer* resBox = new wxStaticBoxSizer(wxVERTICAL, &exportDialog, "Resolution");
	// The multiplication sign goes in as a \u escape in a wide literal. Written
	// as raw UTF-8 bytes in a narrow literal it gets re-read one byte at a time
	// under the Windows ANSI code page and reaches the dialog as mojibake.
	wxRadioButton* screen2x = new wxRadioButton(&exportDialog, wxID_ANY, L"Screen (2\u00d7)", wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	wxRadioButton* print4x = new wxRadioButton(&exportDialog, wxID_ANY, L"Print (4\u00d7)");
	wxRadioButton* high6x = new wxRadioButton(&exportDialog, wxID_ANY, L"High Quality (6\u00d7)");
	(exporting.resolution == 2 ? screen2x : exporting.resolution == 6 ? high6x : print4x)->SetValue(true);
	resBox->Add(screen2x, 0, wxALL, 5);
	resBox->Add(print4x, 0, wxALL, 5);
	resBox->Add(high6x, 0, wxALL, 5);
	optionsSizer->Add(resBox, 1, wxLEFT | wxEXPAND | wxRESERVE_SPACE_EVEN_IF_HIDDEN, 10);
	// An SVG is made of shapes, not pixels, so it has no resolution to choose.
	auto showResolution = [&]() {
		optionsSizer->Show(resBox, exporting.format != "svg", true);
		exportDialog.Layout();
	};
	showResolution();
	auto lineWeight = [boldLines]() { return boldLines->GetValue() ? 2.5f : 1.0f; };

	mainSizer->Add(optionsSizer, 0, wxLEFT | wxRIGHT | wxEXPAND, 15);

	wxStaticText* whereText = new wxStaticText(&exportDialog, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
	                                           wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_MIDDLE);
	whereText->SetMinSize(wxSize(1, -1));   // a long folder must not widen the dialog
	mainSizer->Add(whereText, 0, wxLEFT | wxRIGHT | wxTOP | wxEXPAND, 15);

	// Buttons with proper spacing and styling
	mainSizer->AddSpacer(15);
	wxBoxSizer* buttonSizer = new wxBoxSizer(wxHORIZONTAL);
	buttonSizer->AddStretchSpacer();
	auto addButton = [&](int id, const wxString& label, const wxString& tip) {
		wxButton* button = new wxButton(&exportDialog, id, label);
		button->SetToolTip(tip);
		buttonSizer->Add(button, 0, wxLEFT | wxRIGHT, 5);
		return button;
	};
	wxButton* exportBtn = addButton(wxID_OK, "Export", "Save the image and copy it to the clipboard");
	wxButton* allBtn = addButton(wxID_ANY, "Export All Pages", "Save an image of every page that has something on it");
	wxButton* saveAsBtn = addButton(wxID_ANY, "Save As...", "Choose the name and the folder, and copy the image too");
	wxButton* copyBtn = addButton(wxID_ANY, "Copy Only", "Copy the image to the clipboard without saving it");
	addButton(wxID_CANCEL, "Cancel", "");
	allBtn->Show(pages.size() > 1);
	exportBtn->SetDefault(); // Make it blue (default button)
	buttonSizer->AddStretchSpacer();
	mainSizer->Add(buttonSizer, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 15);

	exportDialog.SetSizer(mainSizer);

	// How far the details can shrink before they are no use.
	auto fewestDetails = [&]() { return exportDialog.GetCharHeight() * 6; };
	// Make the dialog as big as what is in it, but no taller than the screen: the
	// details give up the difference.
	auto fitToScreen = [&]() {
		const wxRect screen = wxDisplay(this).GetClientArea();
		wxSize room = detailsGrid->CalcMin();
		detailsPanel->SetMinSize(room);
		const int tooTall = exportDialog.ClientToWindowSize(mainSizer->CalcMin()).y - screen.height;
		if (tooTall > 0) {
			room.x += wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, &exportDialog);
			room.y = std::min(room.y, std::max(room.y - tooTall, fewestDetails()));
			detailsPanel->SetMinSize(room);
		}
		detailsPanel->FitInside();
		exportDialog.Fit();
		exportDialog.Layout();   // the preview's shape can change while the dialog's does not
		const wxRect at = exportDialog.GetRect();
		if (at.GetBottom() > screen.GetBottom())   // grown past the edge
			exportDialog.Move(at.x, std::max(screen.y, screen.GetBottom() - at.height + 1));
	};

	auto resolution = [=]() { return screen2x->GetValue() ? 2 : (print4x->GetValue() ? 4 : 6); };
	auto readOptions = [&]() {
		for (size_t i = 0; i < formats.size(); i++)
			if (formatRadios[i]->GetValue()) exporting.format = formats[i].ToStdString();
		exporting.grid = gridCheck->GetValue();
		exporting.connections = connectionsCheck->GetValue();
		exporting.color = colorRadio->GetValue();
		exporting.bold = boldLines->GetValue();
		exporting.resolution = resolution();
		return ImageOptions{ exporting.grid, exporting.connections, exporting.color, exporting.resolution, lineWeight() };
	};

	auto updatePreview = [&]() {
		// What the rest of the dialog leaves of the screen.
		thumbnail->SetMinSize(wxSize(0, 0));
		const wxSize allDetails = detailsGrid->CalcMin();
		detailsPanel->SetMinSize(allDetails);
		detailsPanel->Show(allDetails.y > 0);
		const int room = wxDisplay(this).GetClientArea().height -
			exportDialog.ClientToWindowSize(mainSizer->CalcMin()).y;
		// Below 220 the details start to scroll instead, and once they cannot shrink any
		// more, it is the preview's turn again.
		const int scrolling = allDetails.y - std::min(allDetails.y, fewestDetails());
		const int height = std::max(120, std::min(std::max(room, std::min(room + scrolling, 220)), previewMaxH));

		const double contentScaleFactor = exportDialog.GetContentScaleFactor();   // 2 on a Retina display
		ImageOptions options = readOptions();
		options.resolution = 1;
		wxBitmap picture = getBitmap(options, makeTitleBlock(typed), wxSize(previewMaxW, height) * contentScaleFactor);
		picture.SetScaleFactor(contentScaleFactor);
		thumbnail->setBitmap(picture);
		thumbnail->SetMinSize(wxSize((int)std::ceil(picture.GetWidth() / contentScaleFactor),
		                             (int)std::ceil(picture.GetHeight() / contentScaleFactor)));
		fitToScreen();
	};

	// What an image of this page will be called, without the number a second one gets.
	auto nameOf = [&](GUICanvas* page) {
		const wxString title = typed[TitleFieldId::FileName].empty() ? wxFileName(openedFilename).GetFullName()
		                                                             : typed[TitleFieldId::FileName];
		const std::string author = blockSettings.isShown(TitleFieldId::Author) ? blockSettings.author : "";
		return exportName(title.utf8_string(), author, pages.size() > 1 ? pageNumber(page) : 0);
	};
	auto unusedPath = [&](const wxString& folder, GUICanvas* page) {
		auto pathOf = [&](const std::string& name) {
			return wxFileName(folder, wxString::FromUTF8(name) + "." + exporting.format).GetFullPath();
		};
		return pathOf(unusedName(nameOf(page), [&](const std::string& name) { return wxFileExists(pathOf(name)); }));
	};
	auto usualFolder = [&]() {
		return exporting.folder.empty() ? downloadsFolder() : wxString::FromUTF8(exporting.folder);
	};
	auto showWhere = [&]() {
		exportBtn->SetLabel(exporting.askWhere ? "Export..." : "Export");
		saveAsBtn->Show(!exporting.askWhere);   // it would be the same
		const wxFileName file(unusedPath(usualFolder(), currentCanvas));
		whereText->SetLabelText(exporting.askWhere ? wxString("You will be asked where to save it.")
			: "Saves as " + file.GetFullName() + " in " + wxFileName::DirName(usualFolder()).GetPath());
	};
	// The very image that would be exported, at its full size.
	lookCloser = [&]() {
		ExportPicture picture;
		{
			wxBusyCursor wait;
			const ImageOptions options = readOptions();
			picture = exportPicture(exporting.format, options, makeTitleBlock(typed));
		}
		ExportViewer(&exportDialog, picture, wxString(exporting.format).Upper()).ShowModal();
	};

	// Bind option changes to refresh preview
	auto onOptionChange = [&](wxCommandEvent&) {
		readOptions();
		showResolution();
		showWhere();
		updatePreview();
	};
	gridCheck->Bind(wxEVT_CHECKBOX, onOptionChange);
	connectionsCheck->Bind(wxEVT_CHECKBOX, onOptionChange);
	auto onBlockChange = [&](wxCommandEvent&) {
		storeDetails();
		layoutChoice->Enable(blockSettings.include);
		arrangeDetails();
		showWhere();
		updatePreview();
	};
	titleBlockCheck->Bind(wxEVT_CHECKBOX, onBlockChange);
	for (wxChoice* choice : { layoutChoice, statusChoice })
		choice->Bind(wxEVT_CHOICE, onBlockChange);
	blockSettingsBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		if (!editTitleBlockSettings(&exportDialog)) return;
		showSettings();
		arrangeDetails();
		showWhere();
		updatePreview();
	});
	// Look at another page, whose status and notes are its own.
	auto showPage = [&](GUICanvas* page) {
		canvasBook->SetSelection(pageNumber(page) - 1);   // makes it currentCanvas
		pageChoice->SetSelection(std::find(pages.begin(), pages.end(), page) - pages.begin());
		automaticBoxes[TitleFieldId::Page]->ChangeValue(automaticTitleValue(TitleFieldId::Page));
		showSettings();
		storeDetails();
		arrangeDetails();
		showWhere();
		updatePreview();
	};
	pageChoice->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) {
		showPage(pages[pageChoice->GetSelection()]);
		pageChoice->SetFocus();
	});

	// Redraw once typing pauses: a big circuit is too slow to redraw at every key.
	wxTimer previewTimer;
	previewTimer.Bind(wxEVT_TIMER, [&](wxTimerEvent&) {
		showWhere();
		updatePreview();
	});
	auto onDetailChange = [&](wxCommandEvent&) {
		storeDetails();
		previewTimer.StartOnce(300);
	};
	// Bound to the dialog, which hears every text box, custom ones added later included.
	exportDialog.Bind(wxEVT_TEXT, onDetailChange);
	nowBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		automaticBoxes[TitleFieldId::Date]->SetValue(automaticTitleValue(TitleFieldId::Date));
	});
	colorRadio->Bind(wxEVT_RADIOBUTTON, onOptionChange);
	bwRadio->Bind(wxEVT_RADIOBUTTON, onOptionChange);
	normalLines->Bind(wxEVT_RADIOBUTTON, onOptionChange);
	boldLines->Bind(wxEVT_RADIOBUTTON, onOptionChange);
	for (wxRadioButton* radio : { screen2x, print4x, high6x }) radio->Bind(wxEVT_RADIOBUTTON, onOptionChange);
	for (wxRadioButton* radio : formatRadios) radio->Bind(wxEVT_RADIOBUTTON, onOptionChange);

	auto blockFor = [&](GUICanvas* page) {
		std::map<TitleFieldId, wxString> values = typed;
		// The page number in the box is the current page's. The others fill in their own.
		if (page != currentCanvas && !values[TitleFieldId::Page].empty()) values.erase(TitleFieldId::Page);
		GUICanvas* const shown = currentCanvas;
		currentCanvas = page;
		const cl::render::TitleBlock block = makeTitleBlock(values);
		currentCanvas = shown;
		return block;
	};

	// Say what is missing from the title blocks, if the user wants to know. False to go back.
	auto confirmMissing = [&](const std::vector<GUICanvas*>& chosen) {
		wxString list;
		GUICanvas* firstPage = nullptr;
		TitleFieldId first = TitleFieldId::Author;
		for (GUICanvas* page : chosen) {
			const CircuitStatus status = page->pageDetails.status;
			const bool explain = status == CircuitStatus::NotWorking || status == CircuitStatus::NotTested;
			for (TitleFieldId id : missingDetails(blockFor(page), explain, exporting)) {
				const bool everyPage = id == TitleFieldId::Author;   // so say it once
				if (everyPage && page != chosen.front()) continue;
				if (!firstPage) {
					firstPage = page;
					first = id;
				}
				list += L"\n\u2022  ";
				if (chosen.size() > 1 && !everyPage) list += wxString::Format("Page %d: ", pageNumber(page));
				list += id == TitleFieldId::Author ? "There is no author."
				      : id == TitleFieldId::Status ? "No status has been chosen. Does it work?"
				      : status == CircuitStatus::NotWorking ? "It isn't working, but no note says why."
				                                            : "It isn't tested, but no note says why.";
			}
		}
		if (list.empty()) return true;
		wxMessageDialog ask(&exportDialog, "Something is missing:\n" + list, "Before You Export",
		                    wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
		ask.SetOKCancelLabels("Export Anyway", "Go Back");
		if (ask.ShowModal() == wxID_OK) return true;
		if (firstPage != currentCanvas) showPage(firstPage);
		(first == TitleFieldId::Author ? (wxWindow*)authorBox : first == TitleFieldId::Status
			? (wxWindow*)statusChoice : (wxWindow*)notesBox)->SetFocus();
		return false;
	};

	wxString savedPath;   // of the first one
	int savedCount = 0;
	bool copied = false;
	auto finish = [&](const std::vector<GUICanvas*>& chosen, const std::vector<wxString>& paths, bool copy) {
		const ImageOptions options = readOptions();
		saveSettings();
		wxBusyCursor wait;
		GUICanvas* const shown = currentCanvas;
		wxString failed;
		for (size_t i = 0; i < paths.size() && failed.empty(); i++) {
			const cl::render::TitleBlock block = blockFor(chosen[i]);
			currentCanvas = chosen[i];
			if (saveImage(paths[i], options, block)) {
				if (savedCount++ == 0) savedPath = paths[i];
			} else {
				failed = paths[i];
			}
			currentCanvas = shown;
		}
		if (!failed.empty()) {
			wxMessageBox("Could not save the image as\n" + failed + "\n\nCheck that the folder can be written to, or "
			             "choose another one.", "Export Error", wxOK | wxICON_ERROR, &exportDialog);
			if (savedCount == 0) return;   // still open, to try again
		}
		if (copy) copied = copyToClipboard(getBitmap(options, makeTitleBlock(typed)));
		exportDialog.EndModal(wxID_OK);
	};

	const std::vector<wxString> formatNames = { "PNG image", "SVG drawing", "Bitmap" };
	auto askedFolder = [&]() {
		const wxString last = wxString::FromUTF8(exporting.askedFolder);
		return !last.empty() && wxDirExists(last) ? last : usualFolder();
	};
	auto saveAs = [&]() {
		wxString filter;
		int chosenFormat = 0;
		for (size_t i = 0; i < formats.size(); i++) {
			filter += (i ? "|" : "") + formatNames[i] + " (*." + formats[i] + ")|*." + formats[i];
			if (formats[i] == wxString(exporting.format)) chosenFormat = (int)i;
		}
		const wxFileName suggested(unusedPath(askedFolder(), currentCanvas));
		wxFileDialog ask(&exportDialog, "Export Circuit", suggested.GetPath(), suggested.GetFullName(), filter,
		                 wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
		ask.SetFilterIndex(chosenFormat);
		if (ask.ShowModal() != wxID_OK) return;
		wxFileName file(ask.GetPath());
		// The name decides the format, unless it says nothing about it, or still has the
		// ending it was offered with after another format was picked from the list.
		const wxString picked = formats[std::max(0, ask.GetFilterIndex())];
		const bool known = std::find(formats.begin(), formats.end(), file.GetExt().Lower()) != formats.end();
		if (!known || (picked != formats[chosenFormat] && file.GetExt() == formats[chosenFormat])) {
			const wxString name = known ? file.GetName() : file.GetFullName();
			auto pathOf = [&](const std::string& n) {
				return wxFileName(file.GetPath(), wxString::FromUTF8(n) + "." + picked).GetFullPath();
			};
			// Nobody has been asked about replacing a file of this name.
			file = wxFileName(pathOf(unusedName(name.utf8_string(),
				[&](const std::string& n) { return wxFileExists(pathOf(n)); })));
		}
		exporting.askedFolder = file.GetPath().utf8_string();
		finish({ currentCanvas }, { file.GetFullPath() }, true);
	};

	auto start = [&](const std::vector<GUICanvas*>& chosen, const std::function<void()>& go) {
		previewTimer.Stop();
		storeDetails();
		readOptions();
		if (confirmMissing(chosen)) go();
	};
	// The usual folder, made if it is not there yet. Blank if that cannot be done.
	auto readyFolder = [&]() {
		const wxString folder = usualFolder();
		wxLogNull quiet;
		return wxFileName::Mkdir(folder, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL) ? folder : wxString();
	};
	exportBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		start({ currentCanvas }, [&]() {
			const wxString folder = exporting.askWhere ? wxString() : readyFolder();
			if (folder.empty()) saveAs();
			else finish({ currentCanvas }, { unusedPath(folder, currentCanvas) }, true);
		});
	});
	saveAsBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { start({ currentCanvas }, saveAs); });
	copyBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		start({ currentCanvas }, [&]() { finish({ currentCanvas }, {}, true); });
	});
	allBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		std::vector<GUICanvas*> drawn;   // the current page may be blank
		for (GUICanvas* page : pages)
			if (!page->getGateList()->empty() || !page->getWireList()->empty()) drawn.push_back(page);
		start(drawn, [&]() {
			wxString folder = exporting.askWhere ? wxString() : readyFolder();
			if (folder.empty()) {
				wxDirDialog ask(&exportDialog, "Save the images in", askedFolder());
				if (ask.ShowModal() != wxID_OK) return;
				folder = ask.GetPath();
				exporting.askedFolder = folder.utf8_string();
			}
			std::vector<wxString> paths;
			for (GUICanvas* page : drawn) paths.push_back(unusedPath(folder, page));
			finish(drawn, paths, false);   // the clipboard only holds one
		});
	});
	auto exportOnEnter = [&](wxWindow* control, bool withCtrl) {
		control->Bind(wxEVT_KEY_DOWN, [exportBtn, withCtrl](wxKeyEvent& event) {
			const bool enter = event.GetKeyCode() == WXK_RETURN || event.GetKeyCode() == WXK_NUMPAD_ENTER;
			if (!enter || event.ControlDown() != withCtrl) {
				event.Skip();
				return;
			}
			wxCommandEvent press(wxEVT_BUTTON, exportBtn->GetId());
			exportBtn->GetEventHandler()->AddPendingEvent(press);
		});
	};
	exportOnEnter(notesBox, true);   // by itself, Enter makes a new line there
#ifdef __WXGTK__
	exportOnEnter(statusChoice, false);   // or it would open the list; elsewhere it exports anyway
#endif

	// Generate initial preview and size dialog to fit
	showWhere();
	updatePreview();
	exportDialog.Centre();
	// Once it is open: until then the dialog still chooses for itself what gets the focus.
	bool opened = false;
	exportDialog.Bind(wxEVT_ACTIVATE, [&](wxActivateEvent& event) {
		event.Skip();
		if (opened || !event.GetActive()) return;
		opened = true;
		exportDialog.CallAfter([&]() {
			if (statusChoice->IsShown()) statusChoice->SetFocus();
		});
	});

	GUICanvas* const startPage = currentCanvas;
	const int result = exportDialog.ShowModal();
	previewTimer.Stop();
	if (currentCanvas != startPage) canvasBook->SetSelection(pageNumber(startPage) - 1);
	if (result == wxID_CANCEL) return;

	if (savedCount == 0) {
		SetStatusText(copied ? "Image copied to the clipboard." : "The image could not be copied to the clipboard.");
		return;
	}
	const wxFileName saved(savedPath);
	wxString message = savedCount > 1
		? wxString::Format("%d images were saved in\n%s", savedCount, saved.GetPath())
		: saved.GetFullName() + "\nwas saved in " + saved.GetPath();
	if (copied) message += "\n\nIt was also copied, ready to paste.";
	wxMessageDialog done(this, message, "Exported", wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_INFORMATION);
	done.SetOKCancelLabels("Open Folder", "Close");
	if (done.ShowModal() == wxID_OK) showInFolder(savedPath);
}

void MainFrame::OnExportLegacy(wxCommandEvent& WXUNUSED(event)) { exportCopy("Export v1.x Compatible Circuit", 1); }
void MainFrame::OnExportV2(wxCommandEvent& WXUNUSED(event)) { exportCopy("Export v2 (legacy XML) Circuit", 2); }

// Write a copy in an older format without changing the open document.
void MainFrame::exportCopy(const wxString &caption, int format) {
	wxFileDialog dialog(this, caption, wxEmptyString, "", "Circuit files (*.cdl)|*.cdl", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
	dialog.SetDirectory(lastDirectory);
	if (dialog.ShowModal() == wxID_OK) saveAndReport(dialog.GetPath(), format, "Export");
}

void MainFrame::OnCopyToClipboard(wxCommandEvent& event) {
	// Redirect to unified export dialog
	OnExportBitmap(event);
}

wxString MainFrame::automaticTitleValue(cl::render::TitleFieldId id) const {
	using cl::render::TitleFieldId;
	const bool saved = !openedFilename.empty();
	switch (id) {
		case TitleFieldId::FileName:
			// The file's name without the ".cdl". Any other dot belongs to the name.
			return wxFileName(openedFilename).GetExt().Lower() == "cdl" ? wxFileName(openedFilename).GetName()
			                                                            : wxFileName(openedFilename).GetFullName();
		case TitleFieldId::Page:
			for (size_t i = 0; canvases.size() > 1 && i < canvases.size(); i++)
				if (canvases[i] == currentCanvas)
					return wxString::Format("%d of %d", (int)i + 1, (int)canvases.size());
			return "";
		case TitleFieldId::Date:
			return wxDateTime::Now().Format("%Y-%m-%d %H:%M");
		case TitleFieldId::AppVersion:
			return VERSION_NUMBER();
		case TitleFieldId::FileFormat:
			return saved ? wxString::Format("CDL v%d", loadedFileFormat) : wxString();
		default:
			return "";
	}
}

cl::render::TitleBlock MainFrame::makeTitleBlock(
		const std::map<cl::render::TitleFieldId, wxString>& typed) const {
	using cl::render::TitleFieldId;
	const TitleBlockSettings& settings = appConfig().titleBlock;
	const PageDetails& details = currentCanvas->pageDetails;

	// Blank values are left out of the image, so "does not apply" is an empty string.
	std::map<TitleFieldId, wxString> values;
	values[TitleFieldId::Author] = wxString::FromUTF8(settings.author);
	switch (details.status) {
		case CircuitStatus::Unset:      break;
		case CircuitStatus::Working:    values[TitleFieldId::Status] = "Working"; break;
		case CircuitStatus::NotWorking: values[TitleFieldId::Status] = "Not working"; break;
		case CircuitStatus::NotTested:  values[TitleFieldId::Status] = "Not tested"; break;
	}
	values[TitleFieldId::Notes] = details.notes;

	cl::render::TitleBlock block;
	block.enabled = settings.include;
	block.place = settings.place;
	auto trimmed = [](wxString value) { return value.Trim(true).Trim(false).utf8_string(); };
	for (const TitleBlockSettings::FieldRef& ref : settings.orderedFields()) {
		if (ref.customId) {
			const CustomTitleField& field = *settings.findCustom(ref.customId);
			if (!field.shown) continue;
			const auto own = details.custom.find(field.id);
			block.addCustom(field.name, trimmed(field.perPage && own != details.custom.end()
			                                    ? own->second : wxString::FromUTF8(field.value)));
			continue;
		}
		const auto replacement = typed.find(ref.id);
		if (replacement != typed.end()) values[ref.id] = replacement->second;
		else if (!values.count(ref.id)) values[ref.id] = automaticTitleValue(ref.id);
		block.add(ref.id, trimmed(values[ref.id]));
		block.setShown(ref.id, settings.isShown(ref.id));
	}
	return block;
}

wxBitmap MainFrame::getBitmap(const ImageOptions& options, const cl::render::TitleBlock& titleBlock,
                              wxSize within) {
	bool gridlineVisible = appConfig().appSettings.gridlineVisible;
	appConfig().appSettings.gridlineVisible = options.grid;
	renderMode().doingBitmapExport = true;

	// Render through Skia into an offscreen raster surface. This replaces the old
	// offscreen-GL readback: no second (unshared) GL context, and the same
	// renderer as the screen, so an export matches what the canvas shows.
	// Without color, gates and wires are black line drawings, for printing.
	GUICanvas *canvas = currentCanvas;
	cl::render::RenderStyle style = options.color ? cl::render::RenderStyle::screen()
	                                              : cl::render::RenderStyle::print();
	style.showGrid = options.grid;
	style.showConnections = options.connections;
	// print() turns the title block on; the export dialog decides instead.
	style.titleBlock = titleBlock;
	style.showSelection = false;   // selection never belongs in an exported file
	const GUICanvas::ExportSize size = canvas->exportSize(style, options.resolution, options.lineWeight);
	int w = size.width, h = size.height;
	float strokeScale = size.strokeScale;
	if (within.x > 0 && within.y > 0) {
		// Drawn at this size rather than shrunk to it afterwards, which would blur it.
		const double fit = std::min((double)GetContentScaleFactor(),
			std::min((double)within.x / w, (double)within.y / h));
		w = std::max(1, (int)(w * fit));
		h = std::max(1, (int)(h * fit));
		strokeScale = std::max(1.0f, strokeScale * (float)fit);
	}
	wxImage circuitImage(w, h);
	{
		if (!cl::render::skiaRenderToRGB(w, h,
				[canvas, &style, w, h](cl::render::Scene &scene) {
					canvas->renderToScene(scene, style, w, h);
				},
				circuitImage.GetData(), strokeScale)) {
			circuitImage.Clear(0xFF);   // white, so a failure exports blank not garbage
		}
	}
	wxBitmap circuitBitmap(circuitImage);

	// restore grid display setting
	appConfig().appSettings.gridlineVisible = gridlineVisible;
	renderMode().doingBitmapExport = false;

	return circuitBitmap;
}

void MainFrame::OnPause(wxCommandEvent& event) {
	PauseSim();
}

void MainFrame::OnStep(wxCommandEvent& event) {
	if (!(currentCanvas->getCircuit()->isReadyToStep())) {
		return;
	}
	gCircuit->sendMessageToCore(klsMessage::Message(klsMessage::MT_STEPSIM, new klsMessage::Message_STEPSIM(1)));
	currentCanvas->getCircuit()->setReadyToStep(false);
}

void MainFrame::setToolIcon(int toolId, const wxBitmapBundle& icon, const char* sfSymbol) {
#ifdef __WXOSX__
	// Straight to AppKit: wx 3.2 derives its own alternate (checked-state) image
	// for a toggle tool on this platform and gets it wrong. See NativeIcons.h.
	NativeIcon_SetToolbarSFSymbol(toolBar, toolId, sfSymbol, 18);
#else
	toolBar->SetToolNormalBitmap(toolId, icon);
#endif
}

void MainFrame::OnLock(wxCommandEvent& event) {
	if (toolBar->GetToolState(Tool_Lock)) {
		cancelCanvasDrags();
		lock();
		setToolIcon(Tool_Lock, lockedIcon, "lock.fill");
	} else {
		unlock();
		setToolIcon(Tool_Lock, unlockedIcon, "lock.open.fill");
	}
}

void MainFrame::OnZoomIn(wxCommandEvent& event) {
	//TODO: There is no way to check if currentCanvas is valid first!!!
	currentCanvas->zoomIn();
}

void MainFrame::OnZoomOut(wxCommandEvent& event) {
	//TODO: There is no way to check if currentCanvas is valid first!!!
	currentCanvas->zoomOut();
}

void MainFrame::OnHelpContents(wxCommandEvent& event) {
	wxGetApp().helpController->DisplayContents();
}

void MainFrame::OnTimeStepModSlider(wxScrollEvent& event) {
	// Update the value first, then rebuild the label from it -- otherwise the
	// readout lags one change behind the slider.
	appConfig().timeStepMod = timeStepModSlider->GetValue();
	wxString oss;
	oss << appConfig().timeStepMod << "ms";
	timeStepModVal->SetLabel(oss);
}


void MainFrame::saveSettings() {
	wxConfigBase *conf = wxConfigBase::Get();
	auto settings = appConfig().appSettings;

	// A minimized or maximized frame's geometry is not where it should reopen.
	if (!IsIconized() && !IsMaximized()) {
		conf->Write("FrameWidth", GetSize().GetWidth());
		conf->Write("FrameHeight", GetSize().GetHeight());
		conf->Write("FrameLeft", GetPosition().x);
		conf->Write("FrameTop", GetPosition().y);
	}
	conf->Write("TimeStep", appConfig().timeStepMod);
	conf->Write("RefreshRate", settings.refreshRate);
	conf->Write("AutosaveSeconds", settings.autosaveSeconds);
	conf->Write("LastDirectory", lastDirectory);
	conf->Write("WireConnRadius", settings.wireConnRadius);
	conf->Write("PinHitZone", settings.pinHitZone);
	conf->Write("WireHitZone", settings.wireHitZone);
	conf->Write("WireConnVisible", settings.wireConnVisible);
	conf->Write("GridlineVisible", settings.gridlineVisible);
	conf->Write("RightClickRotate", settings.rightClickRotate);

	saveTitleBlockSettings(*conf, appConfig().titleBlock);
	saveExportSettings(*conf, appConfig().exporting);

	// To disk now. wx would do it while shutting down, but on Windows OnExit() ends
	// the process before wx gets that far.
	conf->Flush();
}

void MainFrame::ResumeExecution() {
	if (toolBar->GetToolState(Tool_Pause)) {
		toolBar->ToggleTool(Tool_Pause, false);
		PauseSim();
	}
	else {
		//do nothing
	}
}

void MainFrame::PauseSim() {
	// Whatever the last stop was about, the user has decided; clear the notice.
	SetStatusText("");
	gCircuit->lateSteps = 0;
	if (toolBar->GetToolState(Tool_Pause)) {
		simTimer->Stop();
		simBridge().appSystemTime.Start(0);
		simBridge().appSystemTime.Pause();
		setToolIcon(Tool_Pause, playIcon, "play.fill");
	}
	else {
		simBridge().appSystemTime.Start(0);
		simTimer->Start(TIMER_POLL_MS);
		setToolIcon(Tool_Pause, pauseIcon, "pause.fill");
	}
}

//Julian: Added to simplify timer use.
void MainFrame::stopTimers() {
	simTimer->Stop();
	idleTimer->Stop();
}

void MainFrame::startTimers(int at) {
	if (!(toolBar->GetToolState(Tool_Pause)))
	{
		simTimer->Start(at);
	}
	idleTimer->Start(at);
}

void MainFrame::pauseTimers() {
	simBridge().appSystemTime.Pause();
	stopTimers();
}
void MainFrame::resumeTimers(int at) {
	if (!(toolBar->GetToolState(Tool_Pause)))
	{
		simBridge().appSystemTime.Start(0);
		simTimer->Start(at);
	}
	idleTimer->Start(at);
}

//Julian: All of the following functions were added to support autosave functionality.

// The Preferences setting, in milliseconds. CEDAR_AUTOSAVE_SECONDS overrides it
// so the recovery path can be exercised without waiting out a real interval or
// disturbing the user's own preference.
int MainFrame::autosaveIntervalMs() {
	const char* override = getenv("CEDAR_AUTOSAVE_SECONDS");
	const int seconds = override ? atoi(override)
	                             : appConfig().appSettings.autosaveSeconds;
	return seconds > 0 ? seconds * 1000 : 0;   // 0 = off
}

// Start, restart or stop the timer to match the current setting. Called at
// startup and whenever Preferences is accepted.
void MainFrame::applyAutosaveInterval() {
	if (!autosaveTimer) return;
	const int ms = autosaveIntervalMs();
	autosaveTimer->Stop();
	if (ms > 0) autosaveTimer->Start(ms);
}

// Offer back anything a session that died left behind. Each entry names the
// document it was taken from and when, because "there may have been a crash" is
// no help to someone deciding whether it is worth recovering.
void MainFrame::offerRecovery() {
	// A headless render is a one-shot pass with nobody at the keyboard, so a
	// prompt there hangs the process instead of asking anyone anything. Leave
	// the snapshots for the next real session to offer.
	if (renderMode().headlessRender) return;

	// Whether a leftover file holds a circuit, which is how a snapshot caught
	// mid-write is told from one that was merely never renamed into place.
	autosaveStore::ReadableTest readable = [](const std::string& path) {
		cl::LoadResult ignored;
		std::string error;
		return CircuitParse::readCircuit(path, ignored, error);
	};

	std::vector<AutosaveEntry> pending = autosaveStore::findRecoverable(readable);
	for (unsigned int i = 0; i < pending.size(); i++) {
		const AutosaveEntry& entry = pending[i];
		wxString of = entry.originalPath.empty()
			? wxString("a circuit that was never saved")
			: wxFileName(entry.originalPath).GetFullName();
		wxString message =
			"CedarLogic closed unexpectedly with unsaved work.\n\n"
			"Recover " + of + "?\n"
			"Last autosaved " + entry.takenAt + ".";
		wxMessageDialog dialog(this, message, "Recover Work",
		                       wxYES_DEFAULT | wxYES_NO | wxICON_QUESTION);
		if (dialog.ShowModal() != wxID_YES) {
			autosaveStore::discard(entry);   // they have seen it and said no
			continue;
		}

		pendingOpenPath.clear();
		// As a copy, which is exactly what a snapshot is: it leaves
		// openedFilename empty and takes no lock on the snapshot file. The
		// path is deliberately NOT the recovered document's -- the snapshot
		// is not that file, and Save must not quietly overwrite the last
		// good copy on disk with it. Empty sends Ctrl+S to Save As, where
		// the original name is offered as the default.
		if (!loadCircuitFile(entry.snapshotPath, /*asCopy=*/true)) {
			// Unreadable, so it is not ours to delete: the user has been told
			// why, and a file on disk can still be looked at by hand.
			continue;
		}
		recoveredFrom = entry.originalPath;
		SetTitle(VERSION_TITLE() + " - recovered " + of);

		// Take the snapshot over rather than deleting it. Recovering puts the
		// work back on screen, not on disk -- it still has no file of its own --
		// so dropping the snapshot here would leave one copy, in memory, until
		// this session's first autosave, and a second crash in that window takes
		// the lot. Adopting it keeps something on disk the whole way through,
		// and counting the document as unsaved means closing asks about it and
		// autosave refreshes it even if they never touch a gate.
		autosaveStore::adopt(entry);
		unsavedBeyondHistory = true;
		// One recovery per launch: the next load would delete this adopted snapshot. The rest wait.
		break;
	}
}

// Fires on the GUI thread every AUTOSAVE_INTERVAL_MS. Nothing else can be part
// way through an edit here, so the circuit is safe to walk.
void MainFrame::OnAutosaveTimer(wxTimerEvent& WXUNUSED(event)) {
	// A floating paste would be snapshotted as placed; the next tick catches up once it lands.
	if (!fileIsDirty() || anyCanvasBusy()) return;
	autosave();
}

void MainFrame::autosave() {
	// Best effort: if it fails the user can still save by hand. Worth knowing
	// about while developing, hence the log rather than a silent drop.
	if (!save(autosaveStore::pendingPath())) {
		wxLogDebug("Autosave failed: %s", lastSaveError.c_str());
		return;
	}
	// The record names the snapshot only once the snapshot is really there.
	if (autosaveStore::commitPending()) {
		// A recovered circuit has no path of its own yet, but it is still of
		// some document, and that name is what makes the prompt after a second
		// crash say more than "a circuit that was never saved".
		autosaveStore::writeRecord(openedFilename.empty()
			? recoveredFrom : openedFilename.ToStdString());
	} else {
		wxLogDebug("Autosave failed: could not replace the previous snapshot");
	}
}

bool MainFrame::save(string filename, int format) {
	//Pause system so that user can't modify during save
	lock();

	// Disabling timers from autosave thread caused an assertion fail.
	//pauseTimers();

	//Save file in the requested format (v3 by default).
	CircuitParse cirp(currentCanvas);
	bool success;
	if (format == 1) success = cirp.saveCircuitLegacy(filename, canvases);
	else if (format == 2) success = cirp.saveCircuit(filename, canvases);
	else success = cirp.saveCircuitV3(filename, canvases);

	lastSaveError = success ? "" : cirp.getLastError();
	lastSaveWarnings = success ? cirp.getWarnings() : vector<string>();

	// Disabling timers from autosave thread caused an assertion fail.
	//Resume system
	//resumeTimers(20);

	if (!(toolBar->GetToolState(Tool_Lock))) {
		unlock();
	}

	return success;
}

bool MainFrame::fileIsDirty() {
	// The command stack cannot see recovered work or a history thrown away as broken.
	return commandProcessor->IsDirty() || unsavedBeyondHistory;
}

void MainFrame::removeTempFile() {
	autosaveStore::clearOwn();
}


void MainFrame::lock() {
	for (unsigned int i = 0; i < canvases.size(); i++) {
		canvases[i]->lockCanvas();
	}
}

void MainFrame::unlock() {
	for (unsigned int i = 0; i < canvases.size(); i++) {
		canvases[i]->unlockCanvas();
	}
}

bool MainFrame::renderToPngSkia(const wxString &path, int width, int height) {
#ifdef WITH_SKIA
	if (currentCanvas == NULL) return false;
	GUICanvas *canvas = currentCanvas;
	// Draw through the engine-neutral Scene into a Skia raster surface. The
	// callback keeps Skia headers out of this TU (see SkiaProbe.h).
	cl::render::RenderStyle style = cl::render::RenderStyle::screen();
	style.showConnections = appConfig().appSettings.wireConnVisible;
	return cl::render::skiaRenderToPng(
		path.ToStdString().c_str(), width, height,
		[canvas, &style, width, height](cl::render::Scene &scene) {
			canvas->renderToScene(scene, style, width, height);
		});
#else
	(void)path; (void)width; (void)height;
	return false;
#endif
}

bool MainFrame::renderSingleGate(const std::string &gateName, const std::string &angle,
                                 const wxString &path, int width, int height) {
	if (currentCanvas == NULL || gCircuit == NULL) return false;

	// Build one gate of this type through the real creation path, so its shape,
	// hotspots and params are exactly what the app would produce. createGate
	// registers it in the circuit and stamps its id; we still add it to the
	// canvas list that the renderer iterates.
	guiGate *g = gCircuit->createGate(gateName, -1);
	if (g == NULL) return false;

	// Rotate before placing: insertGate -> setGLcoords -> updateBBoxes reads the
	// "angle" gparam to build the gate's model matrix.
	g->setGUIParam("angle", angle);
	currentCanvas->insertGate(g->getID(), g, 0.0f, 0.0f);
	currentCanvas->Update();

	return renderToPngSkia(path, width, height);
}

// Shared scene for the wire-router test hooks.
struct ProbeScene {
	guiWire *wire = nullptr;
	guiGate *A = nullptr;
	guiGate *B = nullptr;
	std::string outName, inName;
};

// Two gates a fixed distance apart, then a wire from A's first output to B's
// first input -- this drives guiWire::addConnection -> calcShape, so a dump
// captures exactly what the router produced. Deterministic: gate/hotspot choice
// and positions are fixed, so before/after dumps diff cleanly.
static ProbeScene buildProbeWire(GUICircuit *gCircuit, GUICanvas *canvas,
                                 const std::string &gateA, const std::string &gateB,
                                 const std::string &angleA, const std::string &angleB) {
	ProbeScene sc;
	sc.A = gCircuit->createGate(gateA, -1);
	sc.B = gCircuit->createGate(gateB, -1);
	if (sc.A == NULL || sc.B == NULL) { sc.A = sc.B = nullptr; return sc; }
	sc.A->setGUIParam("angle", angleA);
	sc.B->setGUIParam("angle", angleB);
	canvas->insertGate(sc.A->getID(), sc.A, -8.0f, 0.0f);
	canvas->insertGate(sc.B->getID(), sc.B, 8.0f, 0.0f);
	canvas->Update();

	for (const auto &kv : sc.A->getHotspotList())
		if (!sc.A->isConnectionInput(kv.first)) { sc.outName = kv.first; break; }
	for (const auto &kv : sc.B->getHotspotList())
		if (sc.B->isConnectionInput(kv.first)) { sc.inName = kv.first; break; }
	if (sc.outName.empty() || sc.inName.empty()) return sc;

	std::vector<IDType> wireIds = { gCircuit->getNextAvailableWireID() };
	gCircuit->setWireConnection(wireIds, sc.A->getID(), sc.outName);
	sc.wire = gCircuit->setWireConnection(wireIds, sc.B->getID(), sc.inName);
	return sc;
}

// Dump a segment map as deterministic text under `label`.
static void dumpSegMapTo(std::ofstream &f, const std::map<long, wireSegment> &sm,
                         const char *label) {
	f << "-- " << label << " --\n";
	for (const auto &kv : sm) {
		const wireSegment &s = kv.second;
		f << "seg " << s.id << (s.verticalSeg ? " V " : " H ")
		  << "(" << s.begin.x << "," << s.begin.y << ")-("
		  << s.end.x << "," << s.end.y << ") conn=[";
		for (const auto &c : s.connections) f << c.connection << ":" << c.gid << " ";
		f << "] xs={";
		for (const auto &ix : s.intersects) {
			f << ix.first << ":";
			for (long id : ix.second) f << id << ",";
			f << " ";
		}
		f << "}\n";
	}
}

// Cut every segment into three collinear touching pieces. Three and not two:
// merging the second piece into the first is what sets up the extent the third
// piece is then tested against, so a two-way split runs the merge without ever
// observing what it computed. Crossings follow the piece that spans them, so
// the tree stays coherent.
static std::map<long, wireSegment> splitEverySegment(
		const std::map<long, wireSegment> &in, long &nextID) {
	std::map<long, wireSegment> out;
	for (const auto &kv : in) {
		const wireSegment &s = kv.second;
		if (s.begin == s.end) { out[s.id] = s; continue; } // nowhere to cut
		// Interpolating leaves the across-axis exactly alone, so the pieces stay
		// in the same channel and still compare equal there.
		GLPoint2f a(s.begin.x + (s.end.x - s.begin.x) / 3.0f,
		            s.begin.y + (s.end.y - s.begin.y) / 3.0f);
		GLPoint2f b(s.begin.x + (s.end.x - s.begin.x) * 2.0f / 3.0f,
		            s.begin.y + (s.end.y - s.begin.y) * 2.0f / 3.0f);
		wireSegment p0(s.begin, a, s.verticalSeg, s.id);
		wireSegment p1(a, b, s.verticalSeg, nextID++);
		wireSegment p2(b, s.end, s.verticalSeg, nextID++);
		// Connections ride on the middle piece, not the first. The first piece
		// is the one a merge accumulates into, and a piece that already owns a
		// hotspot gets its extent from that hotspot, which hides whatever the
		// merge itself computed.
		p1.connections = s.connections;
		const float c0 = s.verticalSeg ? a.y : a.x;
		const float c1 = s.verticalSeg ? b.y : b.x;
		for (const auto &ix : s.intersects) {
			wireSegment &t = ix.first <= c0 ? p0 : (ix.first <= c1 ? p1 : p2);
			t.intersects[ix.first] = ix.second;
		}
		p0.calcBBox(); p1.calcBBox(); p2.calcBBox();
		out[p0.id] = p0; out[p1.id] = p1; out[p2.id] = p2;
	}
	return out;
}

bool MainFrame::dumpWireMerge(const std::string &gateA, const std::string &gateB,
                              const std::string &angleA, const std::string &angleB,
                              const wxString &path) {
	if (currentCanvas == NULL || gCircuit == NULL) return false;
	ProbeScene sc = buildProbeWire(gCircuit, currentCanvas, gateA, gateB, angleA, angleB);
	if (sc.wire == NULL) return false;

	std::ofstream f(path.ToStdString().c_str());
	if (!f) return false;
	f << "merge " << gateA << "@" << angleA << "." << sc.outName
	  << " -> " << gateB << "@" << angleB << "." << sc.inName << "\n";

	std::map<long, wireSegment> sm = sc.wire->getSegmentMap();
	dumpSegMapTo(f, sm, "create");
	if (sm.empty()) { f << "-- nothing to split --\n"; return true; }

	long nextID = sm.rbegin()->first + 1;
	std::map<long, wireSegment> pieces = splitEverySegment(sm, nextID);
	dumpSegMapTo(f, pieces, "split");
	sc.wire->setSegmentMap(pieces); // adopting a map ends in mergeSegments
	dumpSegMapTo(f, sc.wire->getSegmentMap(), "after merge");
	return true;
}

bool MainFrame::dumpWireShape(const std::string &gateA, const std::string &gateB,
                              const std::string &angleA, const std::string &angleB,
                              const wxString &path) {
	if (currentCanvas == NULL || gCircuit == NULL) return false;
	ProbeScene sc = buildProbeWire(gCircuit, currentCanvas, gateA, gateB, angleA, angleB);
	if (sc.wire == NULL) return false;

	std::ofstream f(path.ToStdString().c_str());
	if (!f) return false;
	f << "wire " << gateA << "@" << angleA << "." << sc.outName
	  << " -> " << gateB << "@" << angleB << "." << sc.inName << "\n";

	dumpSegMapTo(f, sc.wire->getSegmentMap(), "create"); // guiWire::calcShape output
	sc.B->setGLcoords(11.0f, 2.0f);     // move B -> guiGate::updateBBoxes notifies the
	currentCanvas->Update();            // wire, driving updateConnectionPos/updateSegDrag
	dumpSegMapTo(f, sc.wire->getSegmentMap(), "after move B");
	return true;
}

bool MainFrame::dumpWireDrag(const std::string &gateA, const std::string &gateB,
                             const std::string &angleA, const std::string &angleB,
                             const std::string &wantVertical, const wxString &path) {
	if (currentCanvas == NULL || gCircuit == NULL) return false;
	ProbeScene sc = buildProbeWire(gCircuit, currentCanvas, gateA, gateB, angleA, angleB);
	if (sc.wire == NULL) return false;

	std::ofstream f(path.ToStdString().c_str());
	if (!f) return false;
	f << "drag " << gateA << "@" << angleA << "." << sc.outName
	  << " -> " << gateB << "@" << angleB << "." << sc.inName
	  << (wantVertical == "1" ? " vertical" : " longest") << "\n";
	dumpSegMapTo(f, sc.wire->getSegmentMap(), "create");

	// Pick a segment (begin <= end always, so no abs needed) and grab its
	// midpoint, with no reach: exactly on that segment selects it.
	//
	// The longest one is not enough on its own: a routed wire's longest segment
	// is always the flat one, so dragging it never runs the upright half of the
	// move. Asking for an upright segment by name covers both.
	std::map<long, wireSegment> sm = sc.wire->getSegmentMap();
	const bool want = (wantVertical == "1");
	const wireSegment *pick = nullptr; float bestLen = -1.0f;
	for (const auto &kv : sm) {
		const wireSegment &s = kv.second;
		if (want && !s.verticalSeg) continue;
		if (s.begin == s.end) continue; // a point cannot be dragged anywhere
		float len = (s.end.x - s.begin.x) + (s.end.y - s.begin.y);
		if (len > bestLen) { bestLen = len; pick = &kv.second; }
	}
	if (pick == nullptr) { f << "-- no segment to drag --\n"; return true; }
	GLPoint2f mid((pick->begin.x + pick->end.x) * 0.5f,
	              (pick->begin.y + pick->end.y) * 0.5f);
	bool vertical = pick->verticalSeg;

	klsCollisionObject mouse(COLL_MOUSEBOX);
	klsBBox startBox; startBox.addPoint(mid); mouse.setBBox(startBox);
	if (!sc.wire->startSegDrag(mid, 0.0f, &mouse)) { f << "-- drag skipped (no segment under mouse) --\n"; return true; }

	// Drag perpendicular by a fixed grid delta (x for a vertical seg, y for a
	// horizontal one) so the reshape is real and reproducible.
	GLPoint2f target = vertical ? GLPoint2f(mid.x + 2.0f, mid.y)
	                            : GLPoint2f(mid.x, mid.y + 2.0f);
	klsBBox endBox; endBox.addPoint(target); mouse.setBBox(endBox);
	sc.wire->updateSegDrag(&mouse);
	sc.wire->endSegDrag();
	dumpSegMapTo(f, sc.wire->getSegmentMap(), "after drag");
	return true;
}

// Build the export RenderStyle from the dialog's choices: black-on-white with
// no live signal colors when "Black & White" is picked (print intent), full
// color otherwise. Selection overlays never belong in an exported file.
#ifdef WITH_SKIA
static cl::render::RenderStyle exportStyle(bool showGrid, bool noColor) {
	cl::render::RenderStyle style;
	style.colorOutput = !noColor;
	style.showLiveState = !noColor;
	style.showGrid = showGrid;
	style.showConnections = appConfig().appSettings.wireConnVisible;
	style.showSelection = false;
	return style;
}
#endif

bool MainFrame::renderToSvgSkia(const wxString &path, int width, int height,
                                bool showGrid, bool noColor, bool showConnections, float strokeScale,
                                const cl::render::TitleBlock& titleBlock) {
#ifdef WITH_SKIA
	if (currentCanvas == NULL) return false;
	GUICanvas *canvas = currentCanvas;
	cl::render::RenderStyle style = exportStyle(showGrid, noColor);
	style.showConnections = showConnections;
	style.titleBlock = titleBlock;
	return cl::render::skiaRenderToSvg(
		path.utf8_string().c_str(), width, height,   // Skia expects UTF-8, on Windows too
		[canvas, &style, width, height](cl::render::Scene &scene) {
			canvas->renderToScene(scene, style, width, height);
		}, strokeScale);
#else
	(void)path; (void)width; (void)height; (void)showGrid; (void)noColor; (void)strokeScale;
	(void)showConnections;
	(void)titleBlock;
	return false;
#endif
}

ExportPicture MainFrame::exportPicture(const wxString& format, const ImageOptions& options,
                                       const cl::render::TitleBlock& block) {
	ExportPicture picture;
#ifdef WITH_SKIA
	if (format == "svg") {
		GUICanvas* canvas = currentCanvas;
		cl::render::RenderStyle style = exportStyle(options.grid, !options.color);
		style.showConnections = options.connections;
		style.titleBlock = block;
		const GUICanvas::ExportSize size = canvas->svgSize(block, options.lineWeight);
		picture.width = size.width;
		picture.height = size.height;
		picture.paint = cl::render::skiaRecord(size.width, size.height, [&](cl::render::Scene& scene) {
			canvas->renderToScene(scene, style, size.width, size.height);
		}, size.strokeScale);
		return picture;
	}
#endif
	picture.pixels = getBitmap(options, block).ConvertToImage();
	return picture;
}

bool MainFrame::renderToPdfSkia(const wxString &path, int width, int height,
                                bool showGrid, bool noColor) {
#ifdef WITH_SKIA
	if (currentCanvas == NULL) return false;
	GUICanvas *canvas = currentCanvas;
	cl::render::RenderStyle style = exportStyle(showGrid, noColor);
	return cl::render::skiaRenderToPdf(
		path.ToStdString().c_str(), width, height,
		[canvas, &style, width, height](cl::render::Scene &scene) {
			canvas->renderToScene(scene, style, width, height);
		});
#else
	(void)path; (void)width; (void)height; (void)showGrid; (void)noColor;
	return false;
#endif
}

void MainFrame::openFileFromFinder(const wxString& fileName) {
	pendingOpenPath = fileName;
}

void MainFrame::PreGateDrag() {
	currentCanvas->CaptureMouse();
}

//JV - Make new canvas and add it to canvases and canvasBook
//TODO - Find a way to put a tab button in correct place
void MainFrame::OnNewTab(wxCommandEvent& event) {
	cancelCanvasDrags();
	int canSize = canvases.size();

	if (canSize < 42) {
		gCircuit->GetCommandProcessor()->Submit((wxCommand*)new cmdAddTab(gCircuit, canvasBook, &canvases));
	}
	else {
		wxMessageBox("You have reached the maximum number of tabs.", "Close", wxOK);
	}
	 
/*	canvases.push_back(new GUICanvas(canvasBook, gCircuit, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxWANTS_CHARS));
	ostringstream oss;
	oss << "Page " << canvases.size();
	canvasBook->AddPage(canvases[canvases.size()-1], oss.str(), false);*/

}

#ifdef __WXOSX__
//macOS: Close current tab via Edit > Close Tab (Cmd+W)
void MainFrame::OnCloseTab(wxCommandEvent& event) {
	cancelCanvasDrags();
	int canvasID = canvasBook->GetSelection();
	int canSize = canvases.size();

	if (canSize > 1) {
		if (!canvases[canvasID]->getGateList()->empty()) {
			wxMessageDialog dialog(this, "All work on this tab will be lost. Would you like to close it?", "Close Tab", wxYES_DEFAULT | wxYES_NO | wxICON_QUESTION);
			switch (dialog.ShowModal()) {
				case wxID_YES:
					break;
				case wxID_NO:
					return;
			}
		}
		gCircuit->GetCommandProcessor()->Submit((wxCommand*)(new cmdDeleteTab(gCircuit, canvases[canvasID], canvasBook, &canvases, canvasID)));
	}
	else {
		wxBell();
	}
}
#else
//JV - Handle deletetab event. Remove tab and decrement all following tabs numbers
void MainFrame::OnDeleteTab(wxAuiNotebookEvent& event) {
	cancelCanvasDrags();
	int canvasID = event.GetSelection();
	int canSize = canvases.size();


	if (canSize > 1) {
		if (!canvases[canvasID]->getGateList()->empty()) {
			wxMessageDialog dialog(this, "All work on this tab will be lost. Would you like to close it?", "Close Tab", wxYES_DEFAULT | wxYES_NO | wxICON_QUESTION);
			switch (dialog.ShowModal()) {
				case wxID_YES:
					break;
				case wxID_NO:
					event.Veto();
					return;
			}
		}
		gCircuit->GetCommandProcessor()->Submit((wxCommand*)(new cmdDeleteTab(gCircuit, currentCanvas, canvasBook, &canvases, canvasID)));
		event.Veto();
	}
	else {
		wxMessageBox("Tab cannot be closed", "Close", wxOK);
		event.Veto();
	}
}
#endif

void MainFrame::OnReportABug(wxCommandEvent& event) {
	// Tyler Drake can remap the url using cedar.to/create
	// Don't change the url here!
	//wxLaunchDefaultBrowser("https://cedar.to/XoQJpX", 0);
	wxMessageBox("Feature temporarily unavailable!");
}

void MainFrame::OnRequestAFeature(wxCommandEvent& event) {
	// Tyler Drake can remap the url using cedar.to/create
	// Don't change the url here!
	//wxLaunchDefaultBrowser("https://cedar.to/6IlP8c", 0);
	wxMessageBox("Feature temporarily unavailable!");
}

void MainFrame::OnDownloadLatestVersion(wxCommandEvent& event) {
	// Belt and braces: the menu item is disabled under policy, but an
	// accelerator or a programmatic menu event can still reach this handler,
	// and it would otherwise put a request on the wire.
	if (cl::update::checksDisabled()) {
		wxMessageBox("Updates for CedarLogic are managed by your administrator.",
		             "Updates are managed", wxOK | wxICON_INFORMATION, this);
		return;
	}
#ifdef __APPLE__
	SparkleUpdater_CheckForUpdates();
#elif defined(_WIN32)
	WinSparkleUpdater_CheckForUpdates();
#else
	// Tyler Drake can remap the url using cedar.to/create
	// Don't change the url here!
	wxLaunchDefaultBrowser("https://cedar.to/vjyQw7", 0);
#endif
}

void MainFrame::OnKeyboardShortcuts(wxCommandEvent& event) {
#ifdef __WXOSX__
	wxString mod = "Cmd";
#else
	wxString mod = "Ctrl";
#endif

	wxDialog dlg(this, wxID_ANY, "Keyboard Shortcuts", wxDefaultPosition, wxDefaultSize,
				 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);

	wxBoxSizer* topSizer = new wxBoxSizer(wxVERTICAL);

	// Helper to add a section header
	auto addHeader = [&](wxFlexGridSizer* grid, const wxString& title) {
		wxStaticText* header = new wxStaticText(&dlg, wxID_ANY, title);
		wxFont headerFont = header->GetFont();
		headerFont.SetWeight(wxFONTWEIGHT_BOLD);
		header->SetFont(headerFont);
		grid->Add(header, 0, wxTOP | wxBOTTOM, 4);
		grid->Add(new wxStaticText(&dlg, wxID_ANY, ""), 0); // empty cell
	};

	// Helper to add a shortcut row
	auto addRow = [&](wxFlexGridSizer* grid, const wxString& key, const wxString& desc) {
		wxStaticText* keyText = new wxStaticText(&dlg, wxID_ANY, key);
		wxFont keyFont = keyText->GetFont();
		keyFont.SetFamily(wxFONTFAMILY_TELETYPE);
		keyText->SetFont(keyFont);
		grid->Add(keyText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 12);
		grid->Add(new wxStaticText(&dlg, wxID_ANY, desc), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 8);
	};

	wxFlexGridSizer* grid = new wxFlexGridSizer(2, 6, 4);
	grid->AddGrowableCol(1, 1);

	addHeader(grid, "File Operations");
	addRow(grid, mod + "+N", "New Circuit");
	addRow(grid, mod + "+O", "Open Circuit");
	addRow(grid, mod + "+S", "Save Circuit");
	addRow(grid, mod + "+Shift+S", "Save As");
	addRow(grid, mod + "+E", "Export as Image");

	addHeader(grid, "Edit");
	addRow(grid, mod + "+Z", "Undo");
	addRow(grid, mod + "+Shift+Z", "Redo");
	addRow(grid, mod + "+C", "Copy");
	addRow(grid, mod + "+V", "Paste");
	addRow(grid, "Delete", "Delete Selection");
	addRow(grid, "Escape", "Clear Selection");

	addHeader(grid, "View");
	addRow(grid, "+/=", "Zoom In");
	addRow(grid, "-", "Zoom Out");
	addRow(grid, "Scroll", "Zoom In/Out");
	addRow(grid, "Space", "Zoom to Fit");
	addRow(grid, "Arrow Keys", "Pan View");
#ifdef __WXOSX__
	addRow(grid, "Cmd+Scroll/Swipe", "Pan View");
#else
	addRow(grid, "Trackpad Swipe", "Pan Horizontally (natural)");
#endif
	addRow(grid, "Shift+Scroll", "Pan Horizontally");
	addRow(grid, "Ctrl+Scroll", "Pan Vertically");
	addRow(grid, mod + "+G", "Show Oscilloscope");

	addHeader(grid, "Gates");
	addRow(grid, "A", "Quick Add Gate");
	addRow(grid, "R", "Rotate Selection");

	addHeader(grid, "Tabs");
	addRow(grid, mod + "+T", "New Tab");
	addRow(grid, mod + "+W", "Close Tab");

	topSizer->Add(grid, 1, wxALL | wxEXPAND, 16);
	topSizer->Add(dlg.CreateButtonSizer(wxOK), 0, wxALIGN_CENTER | wxBOTTOM, 12);

	dlg.SetSizerAndFit(topSizer);
	dlg.CentreOnParent();
	dlg.ShowModal();
}
