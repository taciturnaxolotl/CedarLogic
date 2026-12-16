
#pragma once

#include <memory>
#include <stack>
#include <string>
#include <unordered_map>
#include "wx/cmdproc.h"
#include "logic_values.h"

class GUICircuit;
class GUICanvas;

// Map of IDType to IDType used in copy-pasting.
// These "unsigned long"s need to be replaced by IDType's.
// Not sure why, but doing that right now is causing a crash on copy/paste.
// TODO TYLER: Find out why, make replacement, remove TODO and description.
typedef std::unordered_map<unsigned long, unsigned long> TranslationMap;

// klsCommand - base class for commands.
class klsCommand : public wxCommand {
public:
	klsCommand(bool canUndo, const char *name);

	virtual ~klsCommand() = default;

	virtual std::string toString() const;

	virtual void setPointers(GUICircuit* gCircuit, GUICanvas* gCanvas,
		TranslationMap &gateids, TranslationMap &wireids);

	// The canvas (page) this command acts on, so undo/redo can switch to it.
	// May be null for commands not bound to a specific page.
	GUICanvas *getCanvas() const { return gCanvas; }
	void setCanvas(GUICanvas *canvas) { gCanvas = canvas; }

	// Commands that create/destroy tabs can't be page-followed by canvas pointer
	// (the pointer isn't stable, or isn't in the tab list when the switch fires),
	// so instead they name the page index to select AFTER the command runs.
	// -1 (the default) means "not a tab command": use getCanvas() before it runs.
	// isUndo distinguishes the undo and redo directions.
	virtual int pageToShow(bool isUndo) const { return -1; }

protected:
	using Children = std::stack<std::unique_ptr<klsCommand>>;
	// Run `child` and keep it for undo only if it applied, so a step that never happened is never reversed.
	static void record(Children &children, klsCommand *child);
	// Undo every child, newest first; false if any failed, so broken history is not hidden.
	template <class Seq> static bool undoEach(const Seq &children) {
		bool ok = true;
		for (auto it = children.rbegin(); it != children.rend(); ++it) ok = (*it)->Undo() && ok;
		return ok;
	}
	// The same for a stack of recorded children, which are dropped once undone.
	static bool undoEach(Children &children);

	GUICircuit *gCircuit;
	GUICanvas *gCanvas;
	bool fromString;
};
