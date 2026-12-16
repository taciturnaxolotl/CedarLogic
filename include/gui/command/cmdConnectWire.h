
#pragma once
#include "klsCommand.h"
#include <vector>

class guiGate;
class guiWire;

// cmdConnectWire - connects a wire to a gate hotspot
class cmdConnectWire : public klsCommand {
public:
	cmdConnectWire(GUICircuit* gCircuit, IDType wid, IDType gid,
		const std::string &hotspot, bool noCalcShape = false);

	cmdConnectWire(const std::string &def);

	bool Do();

	bool Undo();

	bool validateBusLines() const;

	bool canApply() const;
	// Neither `hotspot` nor the pin at its point holds a wire other than `wire` (which may be null).
	static bool pinsFree(guiGate *gate, const std::string &hotspot, guiWire *wire);

	virtual std::string toString() const override;

	virtual void setPointers(GUICircuit* gCircuit, GUICanvas* gCanvas,
		TranslationMap &gateids, TranslationMap &wireids) override;

	IDType getGateId() const;

	IDType getWireId() const;

	const std::string & getHotspot() const;

	static void sendMessagesToConnect(GUICircuit *gCircuit, IDType wireId,
		IDType gateId, const std::string &hotspot, bool noCalcShape);

	static void sendMessagesToDisconnect(GUICircuit *gCircuit, IDType wireId,
		IDType gateId, const std::string &hotspot);

private:
	IDType gateId;
	IDType wireId;
	std::string hotspot;
	bool noCalcShape;
	std::vector<std::string> taken;   // pins Do connected, in order; ones already on this wire are not ours to release
};
