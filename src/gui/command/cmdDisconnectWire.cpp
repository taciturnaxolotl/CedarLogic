
#include "cmdDisconnectWire.h"
#include "../GUICircuit.h"
#include "../guiGate.h"
#include "cmdConnectWire.h"
#include "cmdSerialize.h"

cmdDisconnectWire::cmdDisconnectWire(GUICircuit* gCircuit, IDType wireId,
		IDType gateId, const std::string &hotspot, bool noCalcShape) :
			klsCommand(true, "Disconnection") {

	this->gCircuit = gCircuit;
	this->wireId = wireId;
	this->gateId = gateId;
	this->hotspot = hotspot;
	this->noCalcShape = noCalcShape;
}

bool cmdDisconnectWire::Do() {

	guiWire *wire = gCircuit->getWire(wireId);
	guiGate *gate = gCircuit->getGate(gateId);
	if (wire == nullptr || gate == nullptr) return false;

	released.clear();
	for (const std::string &pin : { hotspot, gate->getHotspotPal(hotspot) }) {
		if (pin.empty() || gate->getConnection(pin) != wire) continue;
		cmdConnectWire::sendMessagesToDisconnect(gCircuit, wireId, gateId, pin);
		released.push_back(pin);
	}
	return !released.empty();   // nothing of this wire's was on the pin
}

bool cmdDisconnectWire::Undo() {

	if (gCircuit->getWire(wireId) == nullptr) return false; // error: wire not found
	if (gCircuit->getGate(gateId) == nullptr) return false; // error: gate not found

	for (auto pin = released.rbegin(); pin != released.rend(); ++pin)
		cmdConnectWire::sendMessagesToConnect(gCircuit, wireId, gateId, *pin, noCalcShape);
	return true;
}

std::string cmdDisconnectWire::toString() const {
	return cmdser::emit(cmdser::DisconnectWire{ wireId, gateId, hotspot });
}