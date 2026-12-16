
#include "cmdCreateWire.h"
#include "../GUICanvas.h"
#include "../guiGate.h"
#include "cmdConnectWire.h"
#include "cmdSerialize.h"
#include "cmdRegistry.h"

// Self-register so the paste dispatcher can rebuild a "createwire ..." line
// without naming this type. See cmdRegistry.h.
static const bool s_registered_cmdCreateWire =
	cmd::registerFactory("createwire", [](const std::string &def) -> klsCommand * {
		return new cmdCreateWire(def);
	});

cmdCreateWire::cmdCreateWire(GUICanvas* gCanvas, GUICircuit* gCircuit,
		const std::vector<IDType> &wireIds, cmdConnectWire* conn1,
		cmdConnectWire* conn2) :
			klsCommand(true, "Create Wire") {

	this->gCanvas = gCanvas;
	this->gCircuit = gCircuit;
	this->wireIds = wireIds;
	this->conn1 = conn1;
	this->conn2 = conn2;
}

cmdCreateWire::cmdCreateWire(const std::string &def) :
		klsCommand(true, "Create Wire") {

	cmdser::CreateWire cw;
	cmdser::parse(def, cw);
	wireIds = cw.wireIds;
	conn1 = new cmdConnectWire(cmdser::emit(cw.conn1));
	conn2 = new cmdConnectWire(cmdser::emit(cw.conn2));
}

cmdCreateWire::~cmdCreateWire() {
	delete conn1;
	delete conn2;
}

bool cmdCreateWire::Do() {
	// Pins the gates lack (a pasted type missing from this library) would leave an orphan, selected wire.
	if (!validateBusLines()) return false;

	guiWire *wire = gCircuit->createWire(wireIds);
	gCanvas->insertWire(wire);

	for (IDType wireId : wireIds) {
		gCircuit->sendMessageToCore(klsMessage::Message(klsMessage::MT_CREATE_WIRE,
			new klsMessage::Message_CREATE_WIRE(wireId)));
	}

	conn1->Do();
	conn2->Do();

	return true;
}

bool cmdCreateWire::Undo() {
	const bool ok = undoEach(std::vector<klsCommand *>{ conn1, conn2 });

	for (IDType wireId : wireIds) {
		gCircuit->sendMessageToCore(klsMessage::Message(klsMessage::MT_DELETE_WIRE,
			new klsMessage::Message_DELETE_WIRE(wireId)));
	}

	gCanvas->removeWire(wireIds[0]);
	gCircuit->deleteWire(wireIds[0]);

	return ok;
}

bool cmdCreateWire::validateBusLines() const {

	IDType gate1Id = conn1->getGateId();
	IDType gate2Id = conn2->getGateId();

	guiGate *gate1 = gCircuit->getGate(gate1Id);
	guiGate *gate2 = gCircuit->getGate(gate2Id);
	if (gate1 == nullptr || gate2 == nullptr) return false;

	std::string hotspot1 = conn1->getHotspot();
	std::string hotspot2 = conn2->getHotspot();

	// A pin name the gate does not actually have. Reachable from a saved or
	// pasted circuit naming a pin the gate's current library definition lacks.
	gateHotspot *hs1 = gate1->getHotspot(hotspot1);
	gateHotspot *hs2 = gate2->getHotspot(hotspot2);
	if (hs1 == nullptr || hs2 == nullptr) return false;

	int busLines1 = hs1->getBusLines();
	int busLines2 = hs2->getBusLines();

	return busLines1 == busLines2 && busLines1 == wireIds.size() && conn1->canApply() && conn2->canApply();
}

const vector<IDType> & cmdCreateWire::getWireIds() const {
	return wireIds;
}

std::string cmdCreateWire::toString() const {
	cmdser::CreateWire cw;
	cw.wireIds = wireIds;
	cw.conn1 = { conn1->getWireId(), conn1->getGateId(), conn1->getHotspot() };
	cw.conn2 = { conn2->getWireId(), conn2->getGateId(), conn2->getHotspot() };
	return cmdser::emit(cw);
}

void cmdCreateWire::setPointers(GUICircuit* gCircuit, GUICanvas* gCanvas,
	TranslationMap &gateids, TranslationMap &wireids) {

	// remap ids.
	// notice the difference between wireIds and wireids.
	for (IDType &id : wireIds) {
		if (wireids.find(id) != wireids.end()) {
			id = wireids[id];
		}
		else {
			wireids[id] = gCircuit->getNextAvailableWireID();
			id = wireids[id];
		}
	}

	conn1->setPointers(gCircuit, gCanvas, gateids, wireids);
	conn2->setPointers(gCircuit, gCanvas, gateids, wireids);
	this->gCircuit = gCircuit;
	this->gCanvas = gCanvas;
}