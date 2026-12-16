
#pragma once
#include "klsCommand.h"
#include <vector>

// cmdDisconnectWire - disconnects a wire from a gate hotspot
class cmdDisconnectWire : public klsCommand {
public:
	cmdDisconnectWire(GUICircuit* gCircuit, IDType wid, IDType gid,
		const std::string &hotspot, bool noCalcShape = false);

	bool Do();

	bool Undo();

	virtual std::string toString() const override;

private:
	IDType gateId;
	IDType wireId;
	std::string hotspot;
	bool noCalcShape;
	std::vector<std::string> released;   // pins Do let go of, in order; a pin on another wire is not ours to touch
};