
#include "klsCommand.h"

klsCommand::klsCommand(bool canUndo, const char *name) :
		wxCommand(canUndo, wxString(name)) {

	gCircuit = nullptr;
	gCanvas = nullptr;
}

void klsCommand::record(Children &children, klsCommand *child) {
	std::unique_ptr<klsCommand> owned(child);
	if (owned->Do()) children.push(std::move(owned));
}

bool klsCommand::undoEach(Children &children) {
	bool ok = true;
	while (!children.empty()) {
		ok = children.top()->Undo() && ok;
		children.pop();
	}
	return ok;
}

std::string klsCommand::toString() const {
	return "";
}

void klsCommand::setPointers(GUICircuit* gCircuit, GUICanvas* gCanvas,
		TranslationMap &gateids, TranslationMap &wireids) {

	this->gCircuit = gCircuit;
	this->gCanvas = gCanvas;
};