/*****************************************************************************
   Project: CEDAR Logic Simulator
   Copyright 2006 Cedarville University, Benjamin Sprague,
                     Matt Lewellyn, and David Knierim
   All rights reserved.
   For license information see license.txt included with distribution.   

   GUICanvas: Contains rendering and input functions for a page
*****************************************************************************/

#ifndef GUICANVAS_H_
#define GUICANVAS_H_

#include <map>
#include <memory>
#include <unordered_map>
#include <vector>
#include <fstream>
#include <sstream>
#include <string>
#include <deque>
#include <chrono>
using namespace std;

class cmdPasteBlock;

#include "MainApp.h"
#include "klsGLCanvas.h"
#include "GUICircuit.h"
#include "klsCollisionChecker.h"
#include "wireSegment.h"

class klsCommand;
class guiWire;

// Struct GateState
//		stores the position and id of a gate so we know where we moved from
struct GateState {
	GateState( unsigned int nID, float nX, float nY, bool nSel ) : id(nID), x(nX), y(nY), selected(nSel) {}
	unsigned int id;
	float x;
	float y;
	bool selected;
};

// Struct WireState
//		stores the relative position (to itself) of a wire so we know where we moved from
struct WireState {
	WireState( unsigned int nID, GLPoint2f nPoint, map < long, wireSegment > nTree ) : 
		id(nID), point(nPoint), oldWireTree(nTree) {}
	unsigned int id;
	GLPoint2f point;
	map < long, wireSegment > oldWireTree;
};

// Struct ConnectionSource
//		stores the source of a drag connect operation
struct ConnectionSource {
	bool isGate;
	unsigned long objectID;
	string connection;
	
	ConnectionSource( bool ig, unsigned long id, string conn ) : isGate(ig), objectID(id), connection(conn) {};
	ConnectionSource() {};
};

#include "commands.h"

#define MAX_UNDO_STATES 256

#define MIN_ZOOM 1.0/120.0
#define MAX_ZOOM 1.0*1.0
#define DEFAULT_ZOOM 1.0/10.0
// The amount of zooming done per step (in %).
#define ZOOM_STEP 0.75

#define MIN_PAN -1.0e10
#define MAX_PAN 1.0e10

// The amount of panning done per step for keypress (in pixels).
#define PAN_STEP 30

// The amount of panning done per step for autoscroll (in pixels).
#define SCROLL_STEP 30
#define SCROLL_TIMER_RATE 30
#define SCROLL_TIMER_ID 1

// The amount of area that will react as a hotspot
#define HOTSPOT_SCREEN_RADIUS 3.0
#define MOUSE_HOVER_DELTA 4.5   // the gate zone; pin and wire zones are in Preferences
// Click-vs-drag dead zone (screen pixels, scaled by zoom): the pointer must
// leave this radius around the press point before a selected gate starts moving,
// so a click with a little jitter selects instead of nudging it a grid cell over.
#define DRAG_START_SCREEN_DELTA 6.0
// ... and a short time dead zone after the press, so a quick click that travels
// a few pixels while the button is down still selects rather than nudging.
#define DRAG_START_TIME_MS 85

#define GRID_INTENSITY 0.08
#define MIN_GRID_SCREEN_SPACING 13

#define ZOOM_ALL_MARGIN 0.25

// DragStates
enum DragState {
	DRAG_NONE = 0,
	DRAG_CONNECT,
	DRAG_SELECT,
	DRAG_SELECTION,
	DRAG_NEWGATE,
	DRAG_WIRESEG
};

// Engine-neutral rendering seam (Workstream G); defined in gui/render/.
namespace cl { namespace render { class Scene; struct RenderStyle; struct Transform; } }

// What the user says about the circuit on one page, for an exported image's title
// block. Lives as long as the page does; it is not saved in the circuit file.
enum class CircuitStatus { Unset, Working, NotWorking, NotTested };
struct PageDetails {
	CircuitStatus status = CircuitStatus::Unset;
	wxString notes;
	std::map<int, wxString> custom;   // by CustomTitleField::id; only values unlike the default
};

// Class GUICanvas, inherits from klsGLCanvas for basic scroll/zoom/viewport functionality
//		all event handling is passed to this subclass in GL coordinates.
//		GUICanvas handles all gate and wire manipulation.
class GUICanvas: public klsGLCanvas
{
public:
    GUICanvas( wxWindow *parent, GUICircuit* gCircuit, wxWindowID id = wxID_ANY,
        const wxPoint& pos = wxDefaultPosition,
        const wxSize& size = wxDefaultSize,
        long style = 0, const wxString& name = "GUICanvas" );

	virtual ~GUICanvas();

	// Event handlers
	void OnMouseDown( wxMouseEvent& event ) {
		if( event.LeftDown() || event.LeftDClick() ) {
			mouseLeftDown( event );
		} else if( event.RightDown() || event.RightDClick() ) {
			mouseRightDown( event );
		}
	};
    void mouseLeftDown(wxMouseEvent& event);
    void mouseRightDown(wxMouseEvent& event);

    void OnMouseUp(wxMouseEvent& event);
    void OnMouseMove( GLdouble glX, GLdouble glY, bool ShiftDown, bool CtrlDown );
    void OnMouseEnter(wxMouseEvent& event);

    void OnKeyDown(wxKeyEvent& event);
    void cancelDrag() override;   // cancel an in-progress drag (Escape / lost capture)
	// A paste still floating or a drag under way: half-made edits only this canvas can finish or cancel.
	bool isBusy() const { return isWithinPaste || currentDragState != DRAG_NONE; }
	// Whether the selection may be edited right now.
	bool canEdit() const { return !isLocked() && !isBusy(); }
	
	void OnSize( void ) { Update(); };
	
	// Clears the page
	void clearCircuit();

	PageDetails pageDetails;
	
	// Deletes the currently selected gates and wires
	void deleteSelection();

	// Rotates the currently selected gates, gates being pasted, or gate being placed by 90 degrees
	void rotateSelection();

    // The size of an exported image, in pixels, and how much to widen its lines. It
    // follows from the circuit and the export's options, never from the window.
    struct ExportSize { int width, height; float strokeScale; };
    ExportSize exportSize(const cl::render::RenderStyle& style, int resolution, float lineWeight);
    // An SVG has no pixels, so its size only says how big to show it at first.
    ExportSize svgSize(const cl::render::TitleBlock& block, float lineWeight);

    // Render the whole page into the engine-neutral Scene (Workstream G): fits
    // the circuit to a device-sized viewport, draws the grid, then every gate
    // and wire via their drawToScene(). Used by the headless Skia render path.
    void renderToScene(cl::render::Scene& scene, const cl::render::RenderStyle& style,
                       int deviceW, int deviceH);

private:
    // World units. `parts` are measured from (left, top), with y pointing down.
    struct Shape {
        float left, top, width, height;
        std::vector<cl::render::Box> parts;
    };
    Shape measureCircuit();
public:

    // Render at the live camera (pan/zoom) rather than the bbox fit -- the
    // on-screen path (G3). renderSkiaLive() paints it through Ganesh into the
    // window framebuffer; drawSceneContents() is the shared grid/wire/gate draw.
    void renderLiveToScene(cl::render::Scene& scene, const cl::render::RenderStyle& style);
    bool renderSkiaLive() override;
    void drawSceneContents(cl::render::Scene& scene, const cl::render::RenderStyle& style,
                           const cl::render::Transform& t, float scale,
                           float gMinX, float gMinY, float gMaxX, float gMaxY);
    void drawGridInto(cl::render::Scene& scene, const cl::render::RenderStyle& style,
                      float scale, float gMinX, float gMinY, float gMaxX, float gMaxY);
    void drawCircuitInto(cl::render::Scene& scene, const cl::render::RenderStyle& style);
#ifdef WITH_SKIA
    unsigned long long renderContentKey();
    // Interactive overlays (hovered pin bulb, potential-connection bulbs, drag
    // boxes/lines, wire hover, collision boxes) drawn only in the live Skia path
    // -- not in renderToScene, which is shared with PNG/SVG export.
    void drawOverlaysInto(cl::render::Scene& scene);
#endif

	// Update the collision checker and refresh
	void Update();

	// Return the gate and wire lists for this page
	unordered_map < unsigned long, guiGate* >* getGateList() { return &gateList; };
	unordered_map < unsigned long, guiWire* >* getWireList() { return &wireList; };

	// Resolve by id, nullptr when this page does not hold it. Indexing the maps
	// directly invents a null entry on a miss and then dereferences it, which is
	// a crash spelled like a lookup.
	guiGate* getGate(unsigned long gid) {
		auto it = gateList.find(gid);
		return it != gateList.end() ? it->second : nullptr;
	}
	guiWire* getWire(unsigned long wid) {
		auto it = wireList.find(wid);
		return it != wireList.end() ? it->second : nullptr;
	}
	
	// Build the palette preview gate the canvas owns while a drag is in flight
	std::unique_ptr<guiGate> takeNewDragGate(const string &gateName);

	// Insert and remove gates and wires from this canvas
	void insertGate(unsigned long, guiGate*, float, float);
	void removeGate(unsigned long);
	void insertWire(guiWire*);
	void removeWire(unsigned long);

	// Add a gate
	void addGate(string gate, GLPoint2f m);
	
	// Remove the selection flag from all gates or wires on the canvas
	void unselectAllGates();
	void unselectAllWires();
	
	// Pointer to the main application graphic circuit
	GUICircuit* getCircuit() { return gCircuit; };
	
	// Handle copy and paste for this canvas
	void copyBlockToClipboard( void );
	void pasteBlockFromClipboard( void );
	// Cut: copy the selection to the clipboard, then delete it (one undoable
	// deletion; the clipboard contents survive the undo).
	void cutSelectionToClipboard( void );

	// Tell the canvas which minimap it should use; sets the minimaps pointers and lists
	void setMinimap(klsMiniMap* minimap) {
		this->minimap = minimap;
		//Josh Edit 4/9/07
		if( minimap != NULL ){
			minimap->setCanvas( this );
			minimap->setLists( &gateList, &wireList );
			updateMiniMap();
		}
	};
	
	// Zoom the canvas to fit all items within it:
	void setZoomAll( void );

	// Zoom the canvas in or out:
	void zoomIn();
	void zoomOut();

	void printLists();

	// Create a command to connect a wire to a gate.
	klsCommand * createGateWireConnectionCommand(IDType gateId, const string &hotspot, IDType wireId);

	// Create a command to connect a gate to a gate.
	klsCommand * createGateConnectionCommand(IDType gate1Id, const string &hotspot1, IDType gate2Id, const string &hotspot2);

	// Tag a command with this canvas as its page, then submit it to the undo
	// history. Stamping the page lets undo/redo switch to it (see MainFrame).
	void submitCommand(klsCommand *cmd);
	// Hit zones in world units at the current zoom, from Preferences.
	float pinReach();
	float wireReach();
	// Put the pointer's collision boxes at `m`.
	void placeMouse(GLPoint2f m);
	void addPointerObjects();
	void storeCommand(klsCommand *cmd);

private:

	// Contains all collision information for the page
	klsCollisionChecker collisionChecker;
	klsCollisionObject* mouse;      // the gate zone around the pointer
	klsCollisionObject* reach;      // the larger of the pin and wire zones, to find their candidates
	klsCollisionObject* snapMouse;
	klsCollisionObject* dragselectbox;
	
	// Pointer to the main application graphic circuit
	GUICircuit* gCircuit;

	// Maps of the gates and wires on this page
	unordered_map< unsigned long, guiGate* > gateList;
	unordered_map< unsigned long, guiWire* > wireList;
	vector < unsigned long > selectedGates;
	vector < unsigned long > selectedWires;

	// Hotspot and wire highlights:
	unsigned long hotspotGate; // The gate in which a hotspot is highlighted.
	string hotspotHighlight; // The hotSpot to highlight when rendering. If == "", then none are highlighted.
	float hotspotDist = 0;   // how far the pointer is from it, so a nearer pin can take over
	vector < GLPoint2f > potentialConnectionHotspots; // Points to highlight for connection when moving a gate.
	bool drawWireHover; // Whether or not to draw a wire hover X value.
	unsigned long wireHoverID;
	ConnectionSource currentConnectionSource;

	// When the left button was last pressed, for the click-vs-drag time dead zone.
	std::chrono::steady_clock::time_point dragPressTime;
	// When hover work (collision pass + highlight) last ran, to throttle it to
	// ~60Hz on a flood of raw mouse-motion events (see OnMouseMove).
	std::chrono::steady_clock::time_point lastHoverTime;
	
	bool isWithinPaste; // If we are in paste then drag_selection is enabled until drop
	DragState currentDragState;
	cmdPasteBlock* pasteCommand; // Hold the paste command until the block is dropped

	// If we are in DRAG_SELECTION then we should hold gates' original position and flag
	//		that we want to save the move as a command in the undo stack
	vector < GateState > preMove;
	vector < WireState > preMoveWire;
	bool saveMove;

	// Pointer to the new gate in DRAG_NEWGATE mode until the gate is dropped
	// The preview gate that follows the cursor from the palette. The canvas owns
	// it outright: it is not part of the circuit until the drop, which creates a
	// real gate through a command. It used to sit in the circuit's gate list on
	// loan and be deleted by hand from three different exit paths.
	std::unique_ptr<guiGate> newDragGate;
	
};

#endif /*TESTGLCANVAS_H_*/
