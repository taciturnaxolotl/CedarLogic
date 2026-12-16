
#include "cmdConnectWire.h"
#include <sstream>
#include "../GUICircuit.h"
#include "../guiWire.h"
#include "../guiGate.h"
#include "cmdSerialize.h"
#include "cmdRegistry.h"

// Self-register so the paste dispatcher can rebuild a "connectwire ..." line
// without naming this type. See cmdRegistry.h.
static const bool s_registered_cmdConnectWire =
	cmd::registerFactory("connectwire", [](const std::string &def) -> klsCommand * {
		return new cmdConnectWire(def);
	});

cmdConnectWire::cmdConnectWire(GUICircuit* gCircuit, IDType wid, IDType gid,
		const std::string &hotspot, bool noCalcShape) :
			klsCommand(true, "Connection") {

	this->gCircuit = gCircuit;
	this->wireId = wid;
	this->gateId = gid;
	this->hotspot = hotspot;
	this->noCalcShape = noCalcShape;
}

cmdConnectWire::cmdConnectWire(const std::string &def) :
		klsCommand(true, "Connection") {

	cmdser::ConnectWire d;
	cmdser::parse(def, d);
	wireId = d.wireId;
	gateId = d.gateId;
	hotspot = d.hotspot;
	noCalcShape = true;
}

// A pin carries one wire. Refusing, not displacing, is what lets Undo simply let go of the pin.
// The wire need not exist yet: cmdCreateWire asks before making it, and then any wire on the pin is another.
bool cmdConnectWire::canApply() const {
	guiGate *gate = gCircuit->getGate(gateId);
	if (gate == nullptr || gate->getHotspot(hotspot) == nullptr) return false;
	return pinsFree(gate, hotspot, gCircuit->getWire(wireId));
}

bool cmdConnectWire::pinsFree(guiGate *gate, const std::string &hotspot, guiWire *wire) {
	for (const std::string &pin : { hotspot, gate->getHotspotPal(hotspot) }) {
		guiWire *held = pin.empty() ? nullptr : gate->getConnection(pin);
		if (held != nullptr && held != wire) return false;
	}
	return true;
}

bool cmdConnectWire::Do() {

	guiWire *wire = gCircuit->getWire(wireId);
	if (wire == nullptr || !canApply()) return false;

	guiGate* gate = gCircuit->getGate(gateId);
	taken.clear();
	for (const std::string &pin : { gate->getHotspotPal(hotspot), hotspot }) {
		if (pin.empty() || gate->getConnection(pin) == wire) continue;
		sendMessagesToConnect(gCircuit, wireId, gateId, pin, noCalcShape);
		taken.push_back(pin);
	}
	return true;
}

bool cmdConnectWire::Undo() {

	if (taken.empty()) return true;
	if (gCircuit->getWire(wireId) == nullptr) return false; // error: wire not found
	if (gCircuit->getGate(gateId) == nullptr) return false; // error: gate not found

	for (auto pin = taken.rbegin(); pin != taken.rend(); ++pin)
		sendMessagesToDisconnect(gCircuit, wireId, gateId, *pin);
	return true;
}

bool cmdConnectWire::validateBusLines() const {

	guiWire *wire = gCircuit->getWire(wireId);
	guiGate *gate = gCircuit->getGate(gateId);
	// Do and Undo below already guard these; this path did not, and it is the
	// one reached straight from a paste, where the ids come from clipboard text
	// and need not name anything that exists.
	if (wire == nullptr || gate == nullptr) return false;

	gateHotspot *hs = gate->getHotspot(hotspot);
	if (hs == nullptr) return false;   // no such pin on this gate
	int busLines = hs->getBusLines();

	// No connections on this wire? Cool. We'll make it a bus when we connect.
	if (wire->getConnections().empty()) {
		return true;
	}

	return wire->getIDs().size() == busLines;
}

std::string cmdConnectWire::toString() const {
	return cmdser::emit(cmdser::ConnectWire{wireId, gateId, hotspot});
}

void cmdConnectWire::setPointers(GUICircuit* gCircuit, GUICanvas* gCanvas,
		TranslationMap &gateids, TranslationMap &wireids) {

	gateId = gateids[gateId];
	wireId = wireids[wireId];
	this->gCircuit = gCircuit;
	this->gCanvas = gCanvas;
}

IDType cmdConnectWire::getGateId() const {
	return gateId;
}

IDType cmdConnectWire::getWireId() const {
	return wireId;
}

const std::string & cmdConnectWire::getHotspot() const {
	return hotspot;
}

void cmdConnectWire::sendMessagesToConnect(GUICircuit *gCircuit, IDType wireId,
		IDType gateId, const std::string &hotspot, bool noCalcShape) {

	guiGate *gate = gCircuit->getGate(gateId);
	guiWire *wire = gCircuit->getWire(wireId);

	// Grab the bus-lines from the wire.
	std::vector<IDType> wireIds = wire->getIDs();

	// Add the connection in the gui.
	gCircuit->setWireConnection(wireIds, gateId, hotspot, noCalcShape);

	// When connecting a gui hotspot to its underlying inputs/outputs,
	// single wires require no changes to their hotspot name, but
	// bus-lines need to have their bit appended.
	std::vector<std::string> internalHotspots;
	if (wireIds.size() == 1) {
		internalHotspots.push_back(hotspot);
	}
	else {
		for (int i = 0; i < (int)wireIds.size(); i++) {
			internalHotspots.push_back(hotspot + "_" + std::to_string(i));
		}
	}

	bool isInput = gate->isConnectionInput(hotspot);

	// Connect each of wire's bus-lines to its corresponding gate hotspot.
	for (int i = 0; i < (int)internalHotspots.size(); i++) {
		if (isInput) {
			gCircuit->sendMessageToCore(klsMessage::Message(klsMessage::MT_SET_GATE_INPUT,
				new klsMessage::Message_SET_GATE_INPUT(gateId, internalHotspots[i], wireIds[i])));
		}
		else {
			gCircuit->sendMessageToCore(klsMessage::Message(klsMessage::MT_SET_GATE_OUTPUT,
				new klsMessage::Message_SET_GATE_OUTPUT(gateId, internalHotspots[i], wireIds[i])));
		}
	}
}

void cmdConnectWire::sendMessagesToDisconnect(GUICircuit *gCircuit,
		IDType wireId, IDType gateId, const std::string &hotspot) {

	guiGate *gate = gCircuit->getGate(gateId);
	guiWire *wire = gCircuit->getWire(wireId);

	// Grab the bus-lines from the wire.
	std::vector<IDType> wireIds = wire->getIDs();

	// Remove the connection in the gui.
	int temp;
	gate->removeConnection(hotspot, temp, wire);
	wire->removeConnection(gateId, hotspot);

	// When disconnecting a gui hotspot from its underlying inputs/outputs,
	// single wires require no changes to their hotspot name, but
	// bus-lines need to have their bit appended.
	std::vector<std::string> internalHotspots;
	if (wireIds.size() == 1) {
		internalHotspots.push_back(hotspot);
	}
	else {
		for (int i = 0; i < (int)wireIds.size(); i++) {
			internalHotspots.push_back(hotspot + "_" + to_string(i));
		}
	}

	bool isInput = gate->isConnectionInput(hotspot);

	// Disconnect each of wire's bus-lines from its corresponding gate hotspot.
	for (int i = 0; i < (int)internalHotspots.size(); i++) {
		if (isInput) {
			gCircuit->sendMessageToCore(klsMessage::Message(klsMessage::MT_SET_GATE_INPUT,
				new klsMessage::Message_SET_GATE_INPUT(gateId, internalHotspots[i], 0, true)));
		}
		else {
			gCircuit->sendMessageToCore(klsMessage::Message(klsMessage::MT_SET_GATE_OUTPUT,
				new klsMessage::Message_SET_GATE_OUTPUT(gateId, internalHotspots[i], 0, true)));
		}
	}
}
