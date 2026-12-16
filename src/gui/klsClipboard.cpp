/*****************************************************************************
   Project: CEDAR Logic Simulator
   Copyright 2006 Cedarville University, Benjamin Sprague,
                     Matt Lewellyn, and David Knierim
   All rights reserved.
   For license information see license.txt included with distribution.   

   klsClipboard: handles copy and paste of blocks
*****************************************************************************/

#include <memory>
#include "klsClipboard.h"
#include "OscopeFrame.h"
#include <fstream>
#include <map>
#include <unordered_map>   // removed .h  KAS

#include "MainApp.h"
#include "commands.h"
#include "cmdSerialize.h"
#include "cmdRegistry.h"
#include "GUICanvas.h"
#include "GUICircuit.h"
#include "guiGate.h"
#include "guiWire.h"
#include "wx/clipbrd.h"
#include "wx/dataobj.h"

class clipboardCtx {
public:
	bool valid;

	clipboardCtx() {
		valid = wxTheClipboard->Open();
	}

	virtual ~clipboardCtx() {
		if (valid) wxTheClipboard->Close();
	}
};

// Paste-specific tweak (Colin Broberg, 10/6/16): when a single gate is pasted,
// auto-increment a trailing number on its JUNCTION_ID param so repeated pastes
// don't collide, and rewrite the clipboard so the next paste keeps counting.
// Skipped when the block holds more than one gate, or when Shift is held.
// Mutates `line` (the setparams command text) in place.
static void autoIncrementJunctionId(string &line, const string &pasteText) {
	// More than one creategate in the block, or Shift held -> leave it alone.
	if (pasteText.find("creategate", pasteText.find("creategate") + 1) != string::npos ||
		wxGetKeyState(WXK_SHIFT)) {
		return;
	}

	// Gather the run of digits at the end of the line. line always ends in a
	// tab, so start one character before it.
	string numEnd;
	for (int i = line.length() - 2; i > 0; i--) {
		if (isdigit(line[i])) numEnd = line[i] + numEnd;
		else break;
	}
	if (numEnd == "" || line.find("JUNCTION_ID") == string::npos) return;

	string newPasteText = pasteText; // rewritten to the clipboard so subsequent pastes keep incrementing
	line.erase(line.length() - 1 - numEnd.length(), numEnd.length() + 1);                  // drop the number and its trailing tab
	newPasteText.erase(newPasteText.length() - 2 - numEnd.length(), numEnd.length() + 2);  // same, plus the newline

	string s = to_string(stoi(numEnd) + 1) + "\t"; // the point of it all: bump the trailing number by 1
	line += s;
	newPasteText += s + "\n";
	wxTheClipboard->AddData(new wxTextDataObject(newPasteText));
}

cmdPasteBlock* klsClipboard::pasteBlock( GUICircuit* gCircuit, GUICanvas* gCanvas ) {
	clipboardCtx clipboard;
	if ( !clipboard.valid || !wxTheClipboard->IsSupported(wxDF_UNICODETEXT) ) {
		return NULL;
	}

    wxTextDataObject text;
    vector < klsCommand* > cmdList;
    if ( wxTheClipboard->GetData(text) ) {
    	string pasteText = text.GetText().ToStdString();
    	if (pasteText.find('\n',0) == string::npos) return NULL;
    	istringstream iss(pasteText);
    	string temp;
		
		TranslationMap gateids;
		TranslationMap wireids;
    	while (getline( iss, temp, '\n' )) {
    		// The setparams line for a lone pasted gate gets its JUNCTION_ID
    		// bumped before the command is rebuilt (this also rewrites the
    		// clipboard so the next paste keeps counting).
    		if (cmdser::keyword(temp) == "setparams")
    			autoIncrementJunctionId(temp, pasteText);

    		// The registry picks the concrete command from the line's keyword.
    		// An unrecognized keyword ends the block, as the old chain did.
    		klsCommand* cg = cmd::fromLine(temp);
    		if (cg == NULL) break;
    		cg->setPointers( gCircuit, gCanvas, gateids, wireids );
    		// A line that cannot apply here (an unknown gate, a wire to it) stays out of the paste's history.
    		if (!cg->Do()) { delete cg; continue; }
    		cmdList.push_back( cg );
    	}
		gCanvas->unselectAllGates();
		gCanvas->unselectAllWires();
		TranslationMap::iterator gateWalk = gateids.begin();
		while (gateWalk != gateids.end()) {
			if (guiGate *g = gCircuit->getGate(gateWalk->second)) g->select();
			gateWalk++;
		}
		TranslationMap::iterator wireWalk = wireids.begin();
		while (wireWalk != wireids.end()) {
			guiWire *wire = gCircuit->getWire(wireWalk->second);
			if (wire != nullptr) {
				wire->select();
			}
			wireWalk++;
		}
		gCircuit->getOscope()->UpdateMenu();
    }

	if (cmdList.size() > 0) return new cmdPasteBlock ( cmdList );
	return NULL;
}

void klsClipboard::copyBlock( GUICircuit* gCircuit, GUICanvas* gCanvas, vector < unsigned long > gates, vector < unsigned long > wires ) {
	if (gates.size() == 0) return;
	ostringstream oss;
	klsCommand* cmdTemp;
	map < unsigned long, unsigned long > connectWireList;
	// Write strings to copy gates
	for (unsigned int i = 0; i < gates.size(); i++) {
		// generate list of wire connections
		guiGate* gGate = gCircuit->getGate(gates[i]);
		if (gGate == nullptr) continue;
		map < string, GLPoint2f > hotspotmap = gGate->getHotspotList();
		map < string, GLPoint2f >::iterator hsmapWalk = hotspotmap.begin();
		while (hsmapWalk != hotspotmap.end()) {
			if ( gGate->isConnected(hsmapWalk->first) )connectWireList[gGate->getConnection(hsmapWalk->first)->getID()]++;
			hsmapWalk++;
		}
		// Creation of a gate takes care of type, position, id; all other items are in params
		float x, y;
		gGate->getGLcoords(x,y);
		cmdTemp = new cmdCreateGate( gCanvas, gCircuit, gates[i], gGate->getLibraryGateName(), x, y);
		oss << cmdTemp->toString() << endl;
		delete cmdTemp;
		ParameterMap logicParams = gGate->getLogicParamSnapshot();
		cmdTemp = new cmdSetParams( gCircuit, gates[i], paramSet(gGate->getAllGUIParams(), &logicParams) );
		oss << cmdTemp->toString() << endl;
		delete cmdTemp;
	}
	// For wires, only copy if more than one active connection, and trim shape
	vector < std::unique_ptr<guiWire> > copyWires;
	map < unsigned long, unsigned long >::iterator wireWalk = connectWireList.begin();
	while (wireWalk != connectWireList.end()) {
		if ( wireWalk->second < 2 ) { wireWalk++; continue; }
		guiWire* source = gCircuit->getWire(wireWalk->first);
		if (source == nullptr) { wireWalk++; continue; }
		auto wire = std::make_unique<guiWire>();
		wire->setCircuit(gCircuit); // so removeConnection/setSegmentMap can resolve gids to gates
		// Set the IDs
		wire->setIDs( source->getIDs() );
		// Shove all the connections. Skip any whose gate the circuit cannot
		// resolve: addConnection reads the gate's id straight off the pointer,
		// so a wire that had drifted out of step with its gate crashed the copy.
		vector < wireConnection > wireConns = source->getConnections();
		for (unsigned int i = 0; i < wireConns.size(); i++) {
			guiGate *connGate = gCircuit->getGate(wireConns[i].gid);
			if (connGate == nullptr) continue;
			wire->addConnection(connGate, wireConns[i].connection, true);
		}
		// Now get the segment map copy
		wire->setSegmentMap( source->getSegmentMap() );
		// Now that we have a good copy of the wire object, we can trim the connections that we don't want to carry over
		for (unsigned int i = 0; i < wireConns.size(); i++) {
			bool found = false;
			for (unsigned int j = 0; j < gates.size() && !found; j++) if (gates[j] == wireConns[i].gid) found = true;
			if (found) continue; // we found this connection; don't trim it
			// get rid of it
			wire->removeConnection( wireConns[i].gid, wireConns[i].connection );
		}
		// Wire should now have a completely valid shape to copy, shove it on the vector
		copyWires.push_back(std::move(wire));
		wireWalk++;
	}
	// Now actually generate copy of wire
	for (unsigned int i = 0; i < copyWires.size(); i++) {
		vector < wireConnection > wconns = copyWires[i]->getConnections();
		// A wire needs two ends to be worth copying, and the wire has to still
		// be in the circuit for its bus ids to be readable. Neither was checked:
		// a wire left with fewer than two connections read past the end of the
		// list, and a missing wire was dereferenced through an accessor whose
		// whole job is to return null.
		guiWire *sourceWire = gCircuit->getWire(copyWires[i]->getID());
		if (wconns.size() < 2 || sourceWire == nullptr) continue;
		// now generate the connections - connections 1 and 2 must be passed to create the wire
		//	after which all connections may be done in succession.
		cmdConnectWire *conn1 = new cmdConnectWire(gCircuit, copyWires[i]->getID(), wconns[0].gid, wconns[0].connection);
		cmdConnectWire *conn2 = new cmdConnectWire(gCircuit, copyWires[i]->getID(), wconns[1].gid, wconns[1].connection);
		cmdTemp = new cmdCreateWire(gCanvas, gCircuit, sourceWire->getIDs(), conn1, conn2);
		oss << cmdTemp->toString() << endl;
		delete cmdTemp;
		for (unsigned int j = 2; j < wconns.size(); j++) {
			cmdTemp = new cmdConnectWire(gCircuit, copyWires[i]->getID(), wconns[j].gid, wconns[j].connection);
			oss << cmdTemp->toString() << endl;
			delete cmdTemp;
		}
		// now track the wire's shape:
		cmdTemp = new cmdMoveWire(gCircuit, copyWires[i]->getID(), copyWires[i]->getSegmentMap(), copyWires[i]->getSegmentMap());
		oss << cmdTemp->toString() << endl;
		delete cmdTemp;
	}
	if (!wxTheClipboard->Open()) return;
	wxTheClipboard->AddData(new wxTextDataObject(oss.str()));
	wxTheClipboard->Close();
}
