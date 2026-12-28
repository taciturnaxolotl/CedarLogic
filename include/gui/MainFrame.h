/*****************************************************************************
   Project: CEDAR Logic Simulator
   Copyright 2006 Cedarville University, Benjamin Sprague,
                     Matt Lewellyn, and David Knierim
   All rights reserved.
   For license information see license.txt included with distribution.   

   MainFrame: Main frame object
*****************************************************************************/

#ifndef MAINFRAME_H_
#define MAINFRAME_H_

#include "MainApp.h"
#include "PaletteFrame.h"
#include "wx/wxprec.h"
#include "wx/bmpbndl.h"
#include "wx/thread.h"
#include "wx/toolbar.h"
#include "wx/gbsizer.h"
#ifdef __WXOSX__
#include "wx/notebook.h"
#else
#include "wx/aui/auibook.h"
#endif
#include "wx/slider.h"
#include "wx/splitter.h"
#include "threadLogic.h"
#include "GUICanvas.h"
#include "FileLock.h"
#include "render/RenderStyle.h"
#include "GUICircuit.h"
//#include "OscopeFrame.h"
class OscopeFrame;
#include "klsMiniMap.h"
#include <functional>
#include <map>
#include <thread>
#include <atomic>

enum
{
	File_Export = 5901, // out of range of wxWidgets constants
	File_ClipCopy,
	File_ExportLegacy,
	File_ExportV2,
	
	View_Oscope,
	View_Gridline,
	View_WireConn,

	Edit_TitleBlock,
	
    TIMER_ID,
    IDLETIMER_ID,
    AUTOSAVE_TIMER_ID,
    TOOLBAR_ID,
    NOTEBOOK_ID,
    
    Tool_Pause,
    Tool_Step,
    Tool_ZoomIn,
    Tool_ZoomOut,
    Tool_Lock,
	Tool_NewTab,
	Tool_DeleteTab,
	Tool_CloseTab,

	Help_ReportABug,
	Help_RequestAFeature,
	Help_DownloadLatestVersion,
	Help_KeyboardShortcuts,

	ID_SIM_PUMP
};

struct ExportPicture;

class MainFrame : public wxFrame {
public:
    // ctor(s)
    MainFrame(const wxString& title, string cmdFilename = "");
	virtual ~MainFrame();
	
    // event handlers (these functions should _not_ be virtual)
    void OnClose(wxCloseEvent& event);
    void OnQuit(wxCommandEvent& event);
    void OnAbout(wxCommandEvent& event);
    void OnHelpContents(wxCommandEvent& event);
    void OnNew(wxCommandEvent& event);
    void OnOpen(wxCommandEvent& event);
    void OnSave(wxCommandEvent& event);
    void OnSaveAs(wxCommandEvent& event);
    // The menu handlers above, answering whether the work reached disk.
    bool saveDocument();
    bool saveDocumentAs();
    bool writeDocument(const wxString &path);
    bool saveAndReport(const wxString &path, int format, const wxString &action);
    void exportCopy(const wxString &caption, int format);
    bool settleUnsavedChanges();
	void OnExportBitmap(wxCommandEvent& event);
	void OnExportLegacy(wxCommandEvent& event);
	void OnExportV2(wxCommandEvent& event);
	void OnCopyToClipboard(wxCommandEvent& event);
	void OnTimer(wxTimerEvent& event);
	void OnIdle(wxTimerEvent& event);
	void OnAutosaveTimer(wxTimerEvent& event);
	void OnSize(wxSizeEvent& event);
#ifdef __WXOSX__
	void OnNotebookPage(wxBookCtrlEvent& event);
#else
	void OnNotebookPage(wxAuiNotebookEvent& event);
#endif
	void OnMaximize(wxMaximizeEvent& event);
	void OnUndo(wxCommandEvent& event);
	void OnRedo(wxCommandEvent& event);
	void OnCut(wxCommandEvent& event);
	void OnCopy(wxCommandEvent& event);
	void OnPaste(wxCommandEvent& event);
	void OnOscope(wxCommandEvent& event);
	void OnViewGridline(wxCommandEvent& event);
	void OnViewWireConn(wxCommandEvent& event);
	void OnPreferences(wxCommandEvent& event);
	void OnTitleBlockSettings(wxCommandEvent& event);
	void OnPause(wxCommandEvent& event);
	void OnStep(wxCommandEvent& event);
	void OnZoomIn(wxCommandEvent& event);
	void OnZoomOut(wxCommandEvent& event);
	void OnTimeStepModSlider(wxScrollEvent& event);
	void OnLock(wxCommandEvent& event);
	void OnNewTab(wxCommandEvent& event);
#ifdef __WXOSX__
	void OnCloseTab(wxCommandEvent& event);
#else
	void OnDeleteTab(wxAuiNotebookEvent& event);
#endif
	void OnReportABug(wxCommandEvent& event);
	void OnRequestAFeature(wxCommandEvent& event);
	void OnDownloadLatestVersion(wxCommandEvent& event);
	void OnKeyboardShortcuts(wxCommandEvent& event);
	
	void saveSettings( void );
	
	void ResumeExecution ( void );
	
	void PauseSim( void );
	
	// asCopy loads the contents but claims neither the path nor its lock, so
	// Save goes to Save As and cannot overwrite what another session has open.
	// Reports whether the file was read and put on screen. Timers must be stopped.
	bool loadCircuitFile( string fileName, bool asCopy );
	void openFileFromFinder( const wxString& fileName );

	//Julian: Added to simplify timer use
	void stopTimers();
	void startTimers(int at);
	void pauseTimers();
	void resumeTimers(int at);

	//Julian: Added functions to help with auto save functionality
	void autosave();
	void offerRecovery();
	bool fileIsDirty();
	void removeTempFile();
	void lock();
	void unlock();
	// Swap the image on a toggle tool as its state changes. Named both ways for
	// the same reason cl::toolbarIcon is, and it defers to that for the sizes.
	void setToolIcon(int toolId, const wxBitmapBundle& icon, const char* sfSymbol);
	// format: 1 = v1 XML, 2 = v2 XML, 3 = v3 S-expression (the default).
	bool save(string filename, int format = 3);
	// Run the simulation until the wire states stop changing, so a headless
	// render shows a settled circuit rather than whichever half-propagated
	// moment the logic thread happened to reach. Stops the timers and keeps
	// them stopped: it has to be the only thing stepping for the result to be
	// repeatable, so this is for one-shot rendering, not the live canvas.
	// Returns true once a step changes nothing, false if it reaches the step
	// limit first -- a circuit with a free-running clock never settles, and is
	// rendered after a fixed number of steps instead, which is just as
	// repeatable.
	bool settleSimulation(int maxSteps = 200);
	// Make `canvas` the active page (selecting its tab) so an undo/redo that
	// affects another page is shown where it happens. No-op if null or current.
	void switchToCanvas(GUICanvas *canvas);
	// Select a tab by index (safe, event-free), for undo/redo of tab commands
	// whose canvas pointer can't be followed. Updates currentCanvas + minimap.
	void showCanvasIndex(int idx);
	// Render the current canvas to a PNG through Skia (engine-neutral Scene ->
	// raster surface). This is the headless --render path. Returns false if
	// built without WITH_SKIA.
	bool renderToPngSkia(const wxString &path, int width, int height);
	bool renderToSvgSkia(const wxString &path, int width, int height,
	                     bool showGrid, bool noColor, bool showConnections, float strokeScale = 1.0f,
	                     const cl::render::TitleBlock& titleBlock = cl::render::TitleBlock());
	bool renderToPdfSkia(const wxString &path, int width, int height,
	                     bool showGrid, bool noColor);

	// Golden/permutation test hook (headless --render-gate): create one gate of
	// the named type through the real GateLibrary path, rotate it by `angle` (a
	// gparam string, e.g. "0"/"90"/"180"/"270"), and render just that gate to a
	// PNG. Renders whatever the app would create, so it exercises the true
	// shape/pins/params.
	bool renderSingleGate(const std::string &gateName, const std::string &angle,
	                      const wxString &path, int width, int height);

	// Wire-router test hook (headless --wire-shape): place two gates a fixed
	// distance apart, connect A's first output to B's first input (which runs
	// calcShape), and write the resulting segment map to `path` as text -- a
	// deterministic before/after net for router changes, since loaded circuits
	// reuse their saved segMap and never route.
	bool dumpWireShape(const std::string &gateA, const std::string &gateB,
	                   const std::string &angleA, const std::string &angleB,
	                   const wxString &path);
	// Wire-router test hook (headless --wire-drag): same two-gate wire as
	// dumpWireShape, then programmatically drag the longest segment perpendicular
	// by a fixed grid delta (startSegDrag -> updateSegDrag -> endSegDrag) and dump
	// the segment map before/after. Gives the interactive drag path -- the code a
	// segment-graph / collision-proxy refactor touches most -- a golden net.
	// `wantVertical` picks an upright segment to drag rather than the longest
	// one; the longest is always flat, so without it half the move goes untried.
	bool dumpWireDrag(const std::string &gateA, const std::string &gateB,
	                  const std::string &angleA, const std::string &angleB,
	                  const std::string &wantVertical, const wxString &path);
	// Wire-router test hook (headless --wire-merge): same two-gate wire, then
	// every segment is cut into three touching pieces and handed back, so the
	// wire has to join them up again. A freshly routed wire never holds two
	// overlapping segments, so joining is the one part of the segment tree the
	// other two hooks cannot reach at all.
	bool dumpWireMerge(const std::string &gateA, const std::string &gateB,
	                   const std::string &angleA, const std::string &angleB,
	                   const wxString &path);
	// Ask which format to save an old-format file in. Returns 1/2/3, or -1 to
	// cancel. New/v3 circuits return 3 without prompting.
	int chooseSaveFormat();

	void PreGateDrag();

	// The title block for the current page: what the user typed in the export dialog
	// and what the app knows by itself.
	// `typed` replaces what the app would fill in by itself.
	cl::render::TitleBlock makeTitleBlock(
		const std::map<cl::render::TitleFieldId, wxString>& typed) const;
	// What the app fills in for a field; blank if it does not apply right now.
	wxString automaticTitleValue(cl::render::TitleFieldId id) const;
	// Let the user change the title block settings. False if they cancel.
	bool editTitleBlockSettings(wxWindow* parent);

	// How to draw an exported image.
	struct ImageOptions {
		bool grid, connections, color;
		int resolution;     // times the size on screen
		float lineWeight;   // thickens every line on top of that (1 = as on screen)
	};
	// What the export will look like in `format`: "png", "bmp" or "svg".
	ExportPicture exportPicture(const wxString& format, const ImageOptions& options,
	                            const cl::render::TitleBlock& block);
	bool saveImage(const wxString& path, const ImageOptions& options, const cl::render::TitleBlock& block);

	//Julian: Added to simplify exporting and copying to clipboard
	// `within`, if given, is the size to fit it in instead.
	wxBitmap getBitmap(const ImageOptions& options, const cl::render::TitleBlock& titleBlock,
	                   wxSize within = wxDefaultSize);
	
private:
    // helper function - creates a new thread (but doesn't run it)
	threadLogic *CreateThread();

	void replaceDocument(const std::function<void()> &replace);
	void cancelCanvasDrags();
	void discardBrokenHistory(const wxString &action, wxCommand *cmd);
	void quiesceEdits();
	bool anyCanvasBusy() const;
	void clearDocument();
	

	vector< GUICanvas* > canvases;
	GUICircuit* gCircuit;
	GUICanvas* currentCanvas;
	klsMiniMap* miniMap;
	
	wxCommandProcessor* commandProcessor;

	wxPanel* mainPanel;
	wxToolBar* toolBar;
	// Bundles, not bitmaps: these four get swapped onto their tools at runtime,
	// and a bundle keeps rasterizing itself to whatever the display asks for.
	// Flattening one to a wxBitmap pins it to a single size, which leaves it
	// blurred next to the rest of the bar on a HiDPI screen.
	wxBitmapBundle pauseIcon;
	wxBitmapBundle playIcon;
	wxBitmapBundle lockedIcon;
	wxBitmapBundle unlockedIcon;

	//Julian: Re-added timers to fix refresh error
	wxTimer* simTimer;
	wxTimer* idleTimer;
	// Autosave runs on the GUI thread, between events -- see OnAutosaveTimer.
	// Three minutes, as the retired autosave thread used; CEDAR_AUTOSAVE_SECONDS
	// overrides it, which is how the recovery flow gets tested without waiting.
	wxTimer* autosaveTimer;
	static int autosaveIntervalMs();
	void applyAutosaveInterval();

	// Simulation cadence pump. wxTimer is WM_TIMER, which Windows only synthesizes
	// when the message queue is EMPTY -- so mouse input and paints starve it. That
	// froze the sim for up to 3s at a time under a fast mouse (measured), making
	// the clock and oscope lag and then jump in catch-up bursts. This worker thread
	// posts a normal queued event instead, which competes fairly with input.
	// Additive: the timers stay, and the pump only runs their handlers while they
	// are running, so pause/resume semantics are unchanged.
	std::thread simPumpThread;
	std::atomic<bool> simPumpRun{false};
	std::atomic<bool> simPumpPending{false};
	void OnSimPump(wxThreadEvent& event);
	// The work the two timers do, callable without a timer event so the pump can
	// drive the same cadence.
	void stepSimulation();
	void drainLogicMessages();

#ifdef __WXOSX__
	wxNotebook* canvasBook;
#else
	//JV - Changed to AuiNoteBook to allow for close tab button
	wxAuiNotebook* canvasBook;
#endif
	
	// Instance variables
	bool sizeChanged;
	wxString pendingOpenPath;  // from Finder or the command line, opened by the next drain
	wxString lastDirectory;
	wxString openedFilename;
	int loadedFileFormat = 3;  // format the current circuit was opened from (1/2/3); 3 for new
	bool saveFormatDecided = false;  // user has answered the keep-or-migrate prompt for this file

	string lastSaveError; // Detailed error message from last save attempt
	vector<string> lastSaveWarnings; // What the last successful save could not carry over
	// Document a recovered snapshot came from, for the Save As default name.
	// Empty unless this session started by recovering something.
	string recoveredFrom;
	// Unsaved work the command stack can't show (recovered, or history dropped as broken); cleared by save or new.
	bool unsavedBeyondHistory = false;
	// Held for as long as this window has a document open; released on close,
	// and moved by Save As. Advisory -- see FileLock.h.
	FileLock documentLock;
	
	wxSlider* timeStepModSlider;
	wxStaticText* timeStepModVal;
	PaletteFrame* gatePalette;
	
	wxSplitterWindow* rightSplitter;
	OscopeFrame* oscopePanel;
	wxBoxSizer* mainSizer;
	
    // any class wishing to process wxWidgets events must use this macro
    DECLARE_EVENT_TABLE()
};

#endif /*MAINFRAME_H_*/
