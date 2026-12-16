#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cassert>
#include <cmath>
#include <algorithm>
#include <climits>
using namespace std;
#include "logic_gate.h"
#include "logic_circuit.h"

namespace {

bool parseBool( const string &value ) {
	string word;
	istringstream( value ) >> word;
	return word == "true";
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

// The input state priority goes like this:
// clear, set, load, count_enable, shift_enable, hold
// (So if all of these are set to ONE, the gate will CLEAR and ignore the others. So,
// the input states for the LOAD operation is (load && !clear && !set), even if none of them
// are syncronous. )
// Also, when doing a load operation, un-resolvable inputs are defaulted to 0's.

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

	// If this is the first time this gate has been simulated,
	// then output the currentValue to the pins:
	if( firstGateProcess ) {
		firstGateProcess = false;
		outBus = ulong_to_bus( currentValue, inBits );
	}

	// Track to see if the current value changes, to know if to send
	// an update message to the GUI:
	unsigned long oldCurrentValue = currentValue;

	// Update outBus and currentValue based on the input states.
	if( getInputState("clear") == ONE ) {
		if(hasClockEdge(syncClear)) {
			// Clear.
			currentValue = 0;
			outBus = ulong_to_bus( currentValue, inBits );
		}
	} else if( getInputState("set") == ONE ) {
		if(hasClockEdge(syncSet)) {
			// Set.
			vector< StateType > allOnes( inBits, ONE );
			outBus = allOnes;
			currentValue = bus_to_ulong( outBus );
		}
	} else if( getInputState("load") == ONE ) {
		if(hasClockEdge(syncLoad)){
			// Load.
			vector< StateType > inputBus = getInputBusState("IN");
			for( unsigned long i = 0; i < inputBus.size(); i++ ) {
				if( (inputBus[i] == CONFLICT) || (inputBus[i] == HI_Z) ) {
					inputBus[i] = UNKNOWN;
				}
			}
			currentValue = bus_to_ulong( inputBus );
			outBus = inputBus;
		}
	} else if( getInputState("count_enable") == ONE ) {
		// Count.
		if( isRisingEdge("clock") ) {
			// Only count down if count_up is ZERO. This allows
			// HI_Z, CONFLICT, and UNKNOWN to favor counting upwards.
			if( getInputState("count_up") == ZERO ) {
				// Decrement the counter:
				if( (currentValue == 0) || (currentValue > countLimit()) ) {
					currentValue = countLimit();
				} else {
					// (currentValue > 0)
					currentValue--;
				}
				outBus = ulong_to_bus( currentValue, inBits );
			} else {
				// Increment the counter:
				currentValue = (currentValue >= countLimit()) ? 0 : currentValue + 1;
				outBus = ulong_to_bus( currentValue, inBits );
			}
		}

		// Set the carry out bit, regardless of the clock edge:		
		if( getInputState("count_up") == ZERO ) {
			if( currentValue == 0 ) carryOut = ONE; // Carry out on ZERO count when downcounting.
		} else {
			if( currentValue == countLimit() ) carryOut = ONE; // Carry out on MAX count when upcounting.
		}

	} else if( getInputState("shift_enable") == ONE ) {
		// Shift.
		if( isRisingEdge("clock") ) {
			if( getInputState("shift_left") == ZERO ) { // Favors "left" if not connected!
				// Shift right.
				currentValue >>= 1;
	
				outBus = ulong_to_bus( currentValue, inBits );
				
				// Add the input carry if needed:
				if( getInputState("carry_in") == ONE ) {
					outBus[inBits - 1] = ONE;
					currentValue = bus_to_ulong( outBus );
				}
			} else {
				// Shift left.
				currentValue <<= 1;

				// Add the input carry if needed:
				if( getInputState("carry_in") == ONE ) {
					currentValue++;
				}

				// Throw away the extra bits that aren't part of the register,
				// so that when you switch to "right-shift", it doesn't remember
				// more than it should!
				unsigned long mask = 0;
				for( unsigned long i = 0; i < inBits; i++ ) {
					mask <<= 1;
					mask += 1;
				}
				currentValue = currentValue & mask;

				// Send the value to the bus:
				outBus = ulong_to_bus( currentValue, inBits );
			}
		}

		// Set the carry out bit, regardless of the clock edge:		
		vector< StateType > tempBus = ulong_to_bus( currentValue, inBits );
		if( getInputState("shift_left") == ZERO ) { // Favors "left" if not connected!
			// Shift right.
			carryOut = tempBus[0];
		} else {
			// Shift left.
			carryOut = tempBus[tempBus.size() - 1];
		}
	} else {
		// If hold is allowed, then keep the current value.

		if( disableHold ) {
		// Otherwise, load in what is on the input pins:
			if(hasClockEdge(syncLoad)){
				// Load.
				vector< StateType > inputBus = getInputBusState("IN");
				for( unsigned long i = 0; i < inputBus.size(); i++ ) {
					if( (inputBus[i] == CONFLICT) || (inputBus[i] == HI_Z) ) {
						inputBus[i] = UNKNOWN;
					}
				}
				currentValue = bus_to_ulong( inputBus );
				outBus = inputBus;
			}
		}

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

// MAX_COUNT can exceed what the register is wide enough to hold.
unsigned long Gate_REGISTER::countLimit() const {
	unsigned long widthMax = ( inBits >= sizeof( unsigned long ) * CHAR_BIT ) ? ULONG_MAX : ( 1UL << inBits ) - 1;
	return min( maxCount, widthMax );
}

bool Gate_REGISTER::hasClockEdge(bool syncSignal) {
	return isRisingEdge("clock") && getInputState("clock_enable") != ZERO || !syncSignal;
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
	// Get the input values (Unknown types are assumed as ZERO!):
	bool J = (getInputState("J") == ONE);
	bool K = (getInputState("K") == ONE);
	bool set = (getInputState("set") == ONE);
	bool clear = (getInputState("clear") == ONE);

	if( clear ) {
		if( (syncClear && isRisingEdge("clock")) || !syncClear ) {
			currentState = ZERO;
		}
	} else if( set ) {
		if( (syncSet && isRisingEdge("clock")) || !syncSet ) {
			currentState = ONE;
		}
	} else if( isRisingEdge("clock") ) {
		if( !J && !K ) {
			currentState = currentState; // Hold
		} else if( !J && K ) {
			currentState = ZERO; // Reset
		} else if( J && !K ) {
			currentState = ONE; // Set
		} else if( J && K ) {
			currentState = (currentState == ONE) ? ZERO : ONE; // Toggle
		}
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


