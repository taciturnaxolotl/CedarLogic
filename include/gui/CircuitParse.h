/*****************************************************************************
   Project: CEDAR Logic Simulator
   Copyright 2006 Cedarville University, Benjamin Sprague,
                     Matt Lewellyn, and David Knierim
   All rights reserved.
   For license information see license.txt included with distribution.   

   CircuitParse: loads files through the format library and writes legacy
                 exports through XMLParser.
*****************************************************************************/

#ifndef CIRCUITPARSE_H_
#define CIRCUITPARSE_H_

#include <string>
#include <vector>
#include "logic_values.h"
using namespace std;

class GUICanvas;
class XMLParser;
namespace cl { struct CircuitFile; struct WireInstance; }
#include "migrate.hpp"   // cl::LoadResult and cl::MigrationNotice, held by value below

// used for parsing inputs and outputs
class gateConnector {
public:
	string connectionID;
	std::vector<IDType> wireIds;
};

// holds a parameter, whether gui or logic
class parameter {
public:
	parameter(string x, string y, bool nIsGUI) { paramName = x; paramValue = y; isGUI = nIsGUI; };
	string paramName;
	string paramValue;
	bool isGUI;
};

// Class CircuitParse:
//	Loads through the format library and uses XMLParser only for legacy exports.
class CircuitParse {
public:
	CircuitParse(string, vector< GUICanvas* >);
	CircuitParse(GUICanvas*);
	virtual ~CircuitParse();
	
	void loadFile(string);

	// Read and validate a circuit file without touching any open document: the
	// two ways a load can fail (a file from a newer major version, and a file
	// that will not parse) both land here, before anything is cleared. Returns
	// false and fills `error` with a message fit to show the user.
	static bool readCircuit(const string &path, cl::LoadResult &out, string &error);

	// Build the canvases from an already-read circuit. Destructive: the caller
	// must have cleared the open document first.
	//JV - Changed to return new canvases
	vector<GUICanvas*> applyLoaded(const cl::LoadResult &loaded);

	// What applying the document cost: an unknown gate type, a wire that could
	// not be attached. These were silent until now, which is how a circuit could
	// come back missing a wire with nothing said about it.
	const std::vector<cl::MigrationNotice> &getApplyNotices() const { return applyNotices; }
	bool saveCircuit(string, vector< GUICanvas* >, unsigned int currPage = 0);
	// Save the v3 S-expression format (built from the GUI via the format model).
	bool saveCircuitV3(string, vector< GUICanvas* >, unsigned int currPage = 0);
	// Save in v1.x compatible format (no version tag, no sentinel, single wire IDs)
	bool saveCircuitLegacy(string, vector< GUICanvas* >, unsigned int currPage = 0);
	// Why the last save failed.
	string getLastError() const { return lastError; }
	// What the last successful save could not carry over (old formats only).
	const vector<string> &getWarnings() const { return warnings; }
	// Format the last parseFile() detected: 1 = v1 XML, 2 = v2 XML, 3 = v3
	// S-expression, 0 = unknown. Lets callers offer format-preserving saves.
	int getLoadedFormatCode() const { return loadedFormatCode; }

private:
	XMLParser* mParse;
	string fileName;
	string lastError;  // Detailed error message from last save operation
	vector<string> warnings;
	void noteLegacyLossyValues(vector< GUICanvas* > &glc);
	int loadedFormatCode = 3;  // set by parseFile(); see getLoadedFormatCode()

	vector< GUICanvas* > gCanvases;
	GUICanvas* gCanvas;
	std::vector<cl::MigrationNotice> applyNotices;

	// Takes the pieces of gate info found in parseFile and implements them
	void parseGateToSend(string type, string ID, string position, vector < gateConnector > &inputs, vector < gateConnector > &outputs, vector < parameter > &params);
	// Build the GUI (gates, wires, routing) from a parsed circuit model.
	void applyCircuitFile(const cl::CircuitFile &cf);
	// Rebuild one wire's segment tree from the model and set it on the guiWire.
	void applyWireShape(const cl::WireInstance &wire);
	bool wireFitsPage(const vector<IDType> &ids) const;
	// Write text to a file, setting lastError and returning false on failure.
	bool writeToFile(const string &filename, const string &text);
};

#endif /*CIRCUITPARSE_H_*/
