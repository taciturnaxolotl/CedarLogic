#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cassert>
#include <cmath>
#include <algorithm>
#include <climits>
#include <array>
using namespace std;
#include "logic_gate.h"
#include "logic_circuit.h"

namespace {

bool parseBool( const string &value ) {
	string word;
	istringstream( value ) >> word;
	return word == "true";
}

enum Action { HOLD, CLEAR, SET, LOAD, COUNT, SHIFT, CLOCK_JK };

// A control input, listed with its peers in priority order.
struct Control {
	Action action;
	bool asserted, sync;
};

// Asserted asynchronous controls act at once, synchronous ones only on a clock edge;
// within each kind the earlier control wins, so clear stays ahead of set.
template< size_t N >
Action actingControl( const array< Control, N > &controls, bool clockEdge ) {
	for( const Control &c : controls ) if( c.asserted && !c.sync ) return c.action;
	if( clockEdge ) for( const Control &c : controls ) if( c.asserted && c.sync ) return c.action;
	return HOLD;
}

} // namespace

// ******************************** Register GATE ***********************************

Gate_REGISTER::Gate_REGISTER() : Gate_PASS() {
	// Declare the inputs:
	declareInput("clock", true);
	declareInput("clock_enable");
	declareInput("clear");
	declareInput("set");
	declareInput("load");

	declareInput("count_enable");
	declareInput("count_up"); // Favors "up" if not connected!

// For shift reg:
	declareInput("shift_enable");
	declareInput("shift_left"); // Favors "left" if not connected!
	declareInput("carry_in");

	// (Load input bus and the output bus are declared by Gate_PASS):
	declareOutput("carry_out");

	// Priority is clear, set, load, count_enable, shift_enable, hold; asserted asynchronous
	// controls act before synchronous ones, which wait for an enabled clock edge.

	// Set the default settings:
	syncSet = true;
	syncClear = true;
	syncLoad = true;
	disableHold = false;
    unknownOutputs = false;
	currentValue = 0;
	maxCount = 0;

	// An initialization value, to make REGISTERs initialize more
	// nicely when loading them or making new ones:
	firstGateProcess = true;
}


// Handle gate events:
void Gate_REGISTER::gateProcess( void ) {
	// Shifting reads the end bits of a bus that has none.
	if( inBits == 0 ) return;

	vector< StateType > outBus;
	StateType carryOut = ZERO; // Assume that carry out is reset.

	// Track to see if the current value changes, to know if to send
	// an update message to the GUI:
	unsigned long oldCurrentValue = currentValue;

	// Masked here, once both CURRENT_VALUE and INPUT_BITS are known in whatever order they came;
	// stray high bits would resurface through a right shift.
	currentValue &= valueMask();

	// If this is the first time this gate has been simulated,
	// then output the currentValue to the pins:
	if( firstGateProcess ) {
		firstGateProcess = false;
		outBus = ulong_to_bus( currentValue, inBits );
	}

	bool clear = getInputState("clear") == ONE, set = getInputState("set") == ONE, load = getInputState("load") == ONE;
	bool count = getInputState("count_enable") == ONE, shift = getInputState("shift_enable") == ONE;
	bool idle = !( clear || set || load || count || shift );
	const array< Control, 6 > controls = { {
		{ CLEAR, clear, syncClear },
		{ SET, set, syncSet },
		{ LOAD, load, syncLoad },
		{ COUNT, count, true },
		{ SHIFT, shift, true },
		// With hold disabled, an otherwise idle register loads its inputs.
		{ LOAD, disableHold && idle, syncLoad },
	} };

	switch( actingControl( controls, hasClockEdge() ) ) {
	case CLEAR:
		currentValue = 0;
		outBus = ulong_to_bus( currentValue, inBits );
		break;
	case SET:
		outBus = vector< StateType >( inBits, ONE );
		currentValue = bus_to_ulong( outBus );
		break;
	case LOAD:
		outBus = getInputBusState("IN");
		for( StateType &bit : outBus ) {
			if( (bit == CONFLICT) || (bit == HI_Z) ) bit = UNKNOWN;
		}
		currentValue = bus_to_ulong( outBus );
		break;
	case COUNT:
		// Only count down if count_up is ZERO. This allows
		// HI_Z, CONFLICT, and UNKNOWN to favor counting upwards.
		if( getInputState("count_up") == ZERO ) {
			currentValue = ( (currentValue == 0) || (currentValue > countLimit()) ) ? countLimit() : currentValue - 1;
		} else {
			currentValue = (currentValue >= countLimit()) ? 0 : currentValue + 1;
		}
		outBus = ulong_to_bus( currentValue, inBits );
		break;
	case SHIFT:
		if( getInputState("shift_left") == ZERO ) { // Favors "left" if not connected!
			currentValue >>= 1;
			if( getInputState("carry_in") == ONE ) currentValue |= 1UL << (inBits - 1);
		} else {
			currentValue <<= 1;
			if( getInputState("carry_in") == ONE ) currentValue++;
			// Drop the bit shifted out, so a later right shift doesn't bring it back.
			currentValue &= valueMask();
		}
		outBus = ulong_to_bus( currentValue, inBits );
		break;
	default:
		break;
	}

	// Carry out follows the selected mode, regardless of the clock edge.
	auto mode = find_if( controls.begin(), controls.end(), []( const Control &c ) { return c.asserted; } );
	if( mode != controls.end() && mode->action == COUNT ) {
		// Carry out on ZERO count when downcounting, on MAX count when upcounting.
		bool down = getInputState("count_up") == ZERO;
		if( currentValue == (down ? 0 : countLimit()) ) carryOut = ONE;
	} else if( mode != controls.end() && mode->action == SHIFT ) {
		vector< StateType > bits = ulong_to_bus( currentValue, inBits );
		carryOut = ( getInputState("shift_left") == ZERO ) ? bits.front() : bits.back();
	}

	// Set the output values:
	setOutputState("carry_out", carryOut);
	
	// A latched unknown drives the pins as ZERO, so a state machine does not
	// drown in unknowns (Joshua Lansford, 3/15/07); the GUI is still told.
	if( !outBus.empty() ) {
		bool sawUnknown = std::find( outBus.begin(), outBus.end(), UNKNOWN ) != outBus.end();
		for( StateType &bit : outBus ) if( bit != ONE ) bit = ZERO;
		setOutputBusState("OUT", outBus);
		setOutputBusState("OUTINV", outBus);
		if( sawUnknown != unknownOutputs ) {
			unknownOutputs = sawUnknown;
			listChangedParam("UNKNOWN_OUTPUTS");
		}
	}

	// Update the GUI's knowledge of our current value, if it has changed:
	if( currentValue != oldCurrentValue ) {
		listChangedParam("CURRENT_VALUE");
	}
}


// Set the parameters:
bool Gate_REGISTER::setParameter( string paramName, string value ) {
	istringstream iss(value);
	if( paramName == "UNKNOWN_OUTPUTS" ) {
		// A status flag reported to the GUI; it drives nothing.
		unknownOutputs = parseBool( value );
		return false;
	} else if( paramName == "CURRENT_VALUE" ) {
		iss >> currentValue;
	} else if( paramName == "MAX_COUNT" ) {
		iss >> maxCount;
	} else if( paramName == "SYNC_SET" ) {
		syncSet = parseBool( value );
	} else if( paramName == "SYNC_CLEAR" ) {
		syncClear = parseBool( value );
	} else if( paramName == "SYNC_LOAD" ) {
		syncLoad = parseBool( value );
	} else if( paramName == "NO_HOLD" ) {
		disableHold = parseBool( value );
	} else {
		return Gate_PASS::setParameter( paramName, value );
	}
	// Each of these can change the outputs or carry without any input changing.
	return true;
}


void Gate_REGISTER::inputBitsChanged() {
	Gate_PASS::inputBitsChanged();
	if( inBits > 0 ) {
		declareOutputBus( "OUTINV", inBits );
		for( unsigned long i = 0; i < inBits; i++ ) {
			setOutputInverted( "OUTINV_" + to_string( i ), true );
		}
	}
}


// Set the parameters:
string Gate_REGISTER::getParameter( string paramName ) {
	ostringstream oss;
	if( paramName == "CURRENT_VALUE" ) {
		oss << currentValue;
		return oss.str();
	} else if( paramName == "UNKNOWN_OUTPUTS" ) {
		oss << (unknownOutputs ? "true" : "false");
		return oss.str();
	} else if( paramName == "MAX_COUNT" ) {
		oss << maxCount;
		return oss.str();
	} else if( paramName == "SYNC_SET" ) {
		oss << (syncSet ? "true" : "false");
		return oss.str();
	} else if( paramName == "SYNC_CLEAR" ) {
		oss << (syncClear ? "true" : "false");
		return oss.str();
	} else if( paramName == "SYNC_LOAD" ) {
		oss << (syncLoad ? "true" : "false");
		return oss.str();
	} else if( paramName == "NO_HOLD" ) {
		oss << (disableHold ? "true" : "false");
		return oss.str();
	} else {
		return Gate_PASS::getParameter( paramName );
	}
}

// The largest value inBits can hold; a full-width shift would overflow a 32-bit long.
unsigned long Gate_REGISTER::valueMask() const {
	return ( inBits >= sizeof( unsigned long ) * CHAR_BIT ) ? ULONG_MAX : ( 1UL << inBits ) - 1;
}

// MAX_COUNT can exceed what the register is wide enough to hold.
unsigned long Gate_REGISTER::countLimit() const {
	return min( maxCount, valueMask() );
}

bool Gate_REGISTER::hasClockEdge() {
	return isRisingEdge("clock") && getInputState("clock_enable") != ZERO;
}

// **************************** END Register GATE ***********************************


// ******************* JK Flip Flop Gate *********************

Gate_JKFF::Gate_JKFF() : Gate() {
	// Declare the inputs:
	declareInput("clock", true);
	declareInput("J");
	declareInput("K");

	declareInput("set");
	declareInput("clear");

	// The outputs:
	declareOutput("Q");
	declareOutput("nQ");

	// The default state:
	currentState = ZERO;
	setParameter("SYNC_SET", "false");
	setParameter("SYNC_CLEAR", "false");
}


// Handle gate events:
void Gate_JKFF::gateProcess( void ) {
	// Unknown inputs count as ZERO.
	bool J = (getInputState("J") == ONE);
	bool K = (getInputState("K") == ONE);

	const array< Control, 3 > controls = { {
		{ CLEAR, getInputState("clear") == ONE, syncClear },
		{ SET, getInputState("set") == ONE, syncSet },
		{ CLOCK_JK, true, true },
	} };
	switch( actingControl( controls, isRisingEdge("clock") ) ) {
	case CLEAR:
		currentState = ZERO;
		break;
	case SET:
		currentState = ONE;
		break;
	case CLOCK_JK:
		if( J && K ) currentState = (currentState == ONE) ? ZERO : ONE;
		else if( J ) currentState = ONE;
		else if( K ) currentState = ZERO;
		break;
	default:
		break;
	}
	// Set the output values:
	setOutputState("Q", currentState);
	setOutputState("nQ", (currentState == ONE) ? ZERO : ONE);
}



// Set the parameters:
bool Gate_JKFF::setParameter( string paramName, string value ) {
	if( paramName == "SYNC_SET" ) {
		syncSet = parseBool( value );
	} else if( paramName == "SYNC_CLEAR" ) {
		syncClear = parseBool( value );
	} else {
		return Gate::setParameter( paramName, value );
	}
	// An asserted set or clear switching to asynchronous acts at once.
	return true;
}


// Get the parameters:
string Gate_JKFF::getParameter( string paramName ) {
	ostringstream oss;
	if( paramName == "SYNC_SET" ) {
		oss << (syncSet ? "true" : "false");
		return oss.str();
	} else if( paramName == "SYNC_CLEAR" ) {
		oss << (syncClear ? "true" : "false");
		return oss.str();
	} else {
		return Gate::getParameter( paramName );
	}
}


// **************************** END JK Flip Flop GATE ***********************************


