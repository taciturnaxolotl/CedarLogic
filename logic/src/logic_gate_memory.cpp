#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cassert>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <vector>
using namespace std;
#include "logic_gate.h"
#include "logic_circuit.h"

namespace {

enum IntelHexRecordType {
	DATA_RECORD = 0x00,
	END_OF_FILE = 0x01,
	EXTENDED_SEGMENT_ADDRESS = 0x02,
	START_SEGMENT_ADDRESS = 0x03,
	EXTENDED_LINEAR_ADDRESS = 0x04,
	START_LINEAR_ADDRESS = 0x05
};

struct HexRecord {
	uint8_t type;
	uint16_t offset;
	vector< uint8_t > data;
};

// Decodes ":LLAAAATT<data>CC", rejecting bad digits, length, checksum, type or address-record shape.
bool decodeHexRecord( const string &line, HexRecord &record ) {
	if( line.size() < 11 || line[0] != ':' || line.size() % 2 == 0 ) return false;
	vector< uint8_t > bytes;
	uint8_t sum = 0;
	for( size_t i = 1; i < line.size(); i += 2 ) {
		if( !isxdigit( (unsigned char)line[i] ) || !isxdigit( (unsigned char)line[i + 1] ) ) return false;
		bytes.push_back( (uint8_t)stoul( line.substr( i, 2 ), nullptr, 16 ) );
		sum += bytes.back();
	}
	if( sum != 0 || bytes.size() != bytes[0] + 5u ) return false;
	record.type = bytes[3];
	record.offset = (uint16_t)( ( bytes[1] << 8 ) | bytes[2] );
	record.data.assign( bytes.begin() + 4, bytes.end() - 1 );

	static const size_t payloadLength[] = { 0, 0, 2, 4, 2, 4 };
	if( record.type > START_LINEAR_ADDRESS ) return false;
	return record.type == DATA_RECORD || ( record.offset == 0 && record.data.size() == payloadLength[ record.type ] );
}

// Parses a whole Intel HEX file into image; false (with a reason) unless it is valid and ends in an EOF record.
bool parseIntelHex( istream &in, map< unsigned long, unsigned long > &image, string &error ) {
	bool segmented = false;
	uint32_t base = 0;
	bool sawEndOfFile = false;
	string line;
	HexRecord record;
	for( int lineNum = 1; getline( in, line ); ++lineNum ) {
		line.erase( 0, line.find_first_not_of( " \t\r" ) );
		line.erase( line.find_last_not_of( " \t\r" ) + 1 );
		if( line.empty() ) continue;

		ostringstream where;
		where << "line " << lineNum << ": ";
		if( sawEndOfFile ) {
			error = where.str() + "content after end-of-file record";
			return false;
		}
		if( !decodeHexRecord( line, record ) ) {
			error = where.str() + "invalid record";
			return false;
		}
		switch( record.type ) {
		case DATA_RECORD:
			for( uint32_t i = 0; i < record.data.size(); ++i ) {
				// Segment addresses wrap within their 64K window; linear ones wrap at 4G.
				uint32_t address = segmented ? base + (uint16_t)( record.offset + i ) : base + record.offset + i;
				image[ address ] = record.data[i];
			}
			break;
		case END_OF_FILE:
			sawEndOfFile = true;
			break;
		case EXTENDED_SEGMENT_ADDRESS:
		case EXTENDED_LINEAR_ADDRESS:
			segmented = record.type == EXTENDED_SEGMENT_ADDRESS;
			base = (uint32_t)( ( record.data[0] << 8 ) | record.data[1] ) << ( segmented ? 4 : 16 );
			break;
		default:
			// An execution start address says nothing about memory contents.
			break;
		}
	}
	if( in.bad() ) {
		error = "read error";
		return false;
	}
	if( !sawEndOfFile ) error = "missing end-of-file record";
	return sawEndOfFile;
}

} // namespace

// ******************************** RAM GATE ***********************************


// Initialize the starting state and the output:
Gate_RAM::Gate_RAM( ) : Gate() {

	// Declare the stationary pins:
	declareInput( "write_clock", true );
	declareInput( "write_enable" );
	
	// NOTE: None of the other pins are declared in advance!
	// They are created in setParameter, because they depend on the RAM's size!

	// Set the RAM's default size:	
	setParameter( "ADDRESS_BITS", "0" );
	setParameter( "DATA_BITS", "0" );
	
	lastRead = (unsigned long)-1;
	flushGuiMemory = false;
}


// A word of the memory; an address never written holds 0.
unsigned long Gate_RAM::readMemory( unsigned long address ) const {
	map< unsigned long, unsigned long >::const_iterator word = memory.find( address );
	return word == memory.end() ? 0 : word->second;
}

// Handle gate events:
void Gate_RAM::gateProcess( void ) {
	
	// Don't do the process unless there are address and data lines declared!
	if( (addressBits == 0) || (dataBits == 0) ) return;

	unsigned long address = bus_to_ulong( getInputBusState("ADDRESS") );
	unsigned long dataIn = bus_to_ulong( getInputBusState("DATA_IN") );

//***********************************************************************
//Edit by Joshua Lansford 12/31/06
//Purpose of edit:  When the logic gate loads from a file, it is not
//   possable to directly notify the gui by paramiters about the new
//   data.  Thus instead a flag is set and we update the gui now
    if( flushGuiMemory ){
    	flushGuiMemory = false;
		listChangedParam( "MemoryReset" );
		for( map< unsigned long, unsigned long >::iterator I = memory.begin();
		     I != memory.end();  ++I ){
		    ostringstream virtualPropertyName;
			virtualPropertyName << "Address:";
			virtualPropertyName << I->first; //we just list the address
			listChangedParam( virtualPropertyName.str() );
		}
    }
//End of Edit************************************************************

	if( getInputState("write_enable") == ONE ) {
		// HI_Z all of the data outputs:
		vector< StateType > allHI_Z( dataBits, HI_Z );
		setOutputBusState( "DATA_OUT", allHI_Z );
		
		if( isRisingEdge("write_clock") ) {
			// Write to the RAM.
			memory[address] = dataIn;
			ostringstream oss;
			oss << "Wroted to the memory thing: Address = " << address << ", data = " << dataIn;
			WARNING(oss.str());
//***********************************************************************
//Edit by Joshua Lansford 12/31/06
//Purpose of edit:  The Cedar-logic ram gate is being expanded to
//have a popup that shows the contents of the memory
//therefore it is necisary for the logic gate to tell the gui gate
//every time data changes in it.
				ostringstream virtualPropertyName;
				virtualPropertyName << "Address:";
				virtualPropertyName << address;
				listChangedParam( virtualPropertyName.str() );
//End of edit************************************************************
		}
	} else {
		// Read from the RAM, and write the data to the outputs.
		vector< StateType > ramReadData = ulong_to_bus( readMemory( address ), dataBits );
		setOutputBusState( "DATA_OUT", ramReadData );
//***********************************************************************
//Edit by Joshua Lansford 4/22/06
//Purpose of edit:  This allerts the pop-up when ever an address has changed
		if( getInputState("ENABLE_0") == ONE ){
			lastRead = address;
			listChangedParam( "lastRead" );
		}
//End of edit******************************************************
	}
}


// Set the parameters:
bool Gate_RAM::setParameter( string paramName, string value ) {
	istringstream iss(value);
	if( paramName == "ADDRESS_BITS" ) {
		addressBits = parseWidth( value );

		// Declare the address pins!		
		if( addressBits > 0 ) {
			declareInputBus( "ADDRESS", addressBits );
		}

		//NOTE: Don't return "true" from this or DATA_BITS, because
		// you shouldn't be setting this param during simulation while
		// anything is connected anyhow!
	} else if( paramName == "DATA_BITS" ) {
		dataBits = parseWidth( value );

		// Declare the data input and output pins!
		if( dataBits > 0 ) {
			declareInputBus( "DATA_IN", dataBits );
			declareOutputBus( "DATA_OUT", dataBits );
		}
	} else if( paramName == "WRITE_FILE" ) {
		outputMemoryFile(value);
	} else if( paramName == "READ_FILE" ) {
		string ext = value.length() >= 3 ? value.substr( value.length() - 3 ) : "";
		for( char &c : ext ) c = tolower( (unsigned char)c );
		if( ext == "cdm" ){
			inputMemoryFile(value);
		//*********************************************
		//Edit by Joshua Lansford. 1/22/06
		//This extends the ram gate so that it can open
		//intel hex files as well.
		//the if that goes with this else was added as
		//well.
		}else{
			inputMemoryFileFromIntelHex( value );
		}
		
		//End of edit**********************************
			
		return true;
	//*******************************************
	//Edit by Joshua Lansford 4/22/07
	//This edit is so that the pop-up can send changes
	//down to the core by editing cells
	} else if( paramName.substr( 0, 8 ) == "Address:" ){
		istringstream addressExtractor( paramName.substr( 8 ) );
		unsigned long addressOfNewData = 0;
		addressExtractor >> addressOfNewData;
		
		unsigned long newData = 0;   // empty text leaves it untouched
		iss >> newData;
		
		if( readMemory( addressOfNewData ) != newData ){
			memory[ addressOfNewData ] = newData;
			//now we will re list the param so
			//that the change will bounce back up into
			//the pop-up.
			listChangedParam( paramName );
		}
		return true;
	//********************************************
	
	//********************************
	//Edit by Joshua Lansford 4/22/07
	//This idet is so that the pop-up can know
	//when ever there is a read.
	}else if( paramName == "lastRead" ){
		iss >> lastRead;
	//End of edit******************************
	}else{
		return Gate::setParameter( paramName, value );
	}
	return false;
}


// Set the parameters:
string Gate_RAM::getParameter( string paramName ) {
	ostringstream oss;
	if( paramName == "ADDRESS_BITS" ) {
		oss << addressBits;
		return oss.str();
	} else if( paramName == "DATA_BITS" ) {
		oss << dataBits;
		return oss.str();
//***********************************************************************
//Edit by Joshua Lansford 12/31/06
//Purpose of edit:  The Cedar-logic ram gate is being expanded to
//have a popup that shows the contents of the memory
//therefore it is necisary for the logic gate to tell the gui gate
//every time data changes in it.
	} else if( paramName.substr( 0, 8 ) == "Address:" ){
		istringstream iss( paramName.substr( 8 ) );
		unsigned long addressOfDataToReturn = 0;
		iss >> addressOfDataToReturn;
		unsigned long dataToReturn = readMemory( addressOfDataToReturn );
		ostringstream oss;
		oss << dataToReturn;
		
		
		return oss.str();
	}else if( paramName == "MemoryReset" ){
		return "true";
//End of edit************************************************************
	//********************************
	//Edit by Joshua Lansford 4/22/07
	//This idet is so that the pop-up can know
	//when ever there is a read.
	}else if( paramName == "lastRead" ){
		oss << lastRead;
		return oss.str();
	//End of edit******************************
	} else {
		return Gate::getParameter( paramName );
	}
}

// Write a file containing the memory data:
void Gate_RAM::outputMemoryFile( string fName ) {
	ofstream oFile( fName.c_str() );
	if(!oFile) {
		WARNING("Gate_RAM::outputMemoryFile() - Couldn't open the memory file for writing.");
		return;
	}
	
	oFile << "# CEDAR Logic RAM memory file." << endl;
	oFile << "# The file format is:" << endl;
	oFile << "# \"hex_address : hex_data\"" << endl;
	oFile << "#" << endl;
	oFile << "# For example, if the address \"0\" contained the decimal" << endl;
	oFile << "# number \"18\", then the line for that address would be:" << endl;
	oFile << "# \"0 : 12\"" << endl << "#" << endl;
	oFile << "# Note that if a memory location is not represented here," << endl;
	oFile << "# then it is assumed to contain the data value \"0\"" << endl << endl;
	
	// Loop through all of the memory locations that have been written or read and dump the memory data:
	map< unsigned long, unsigned long >::iterator memLoc = memory.begin();
	while( memLoc != memory.end() ) {
		// Format: "hex_address : hex_data"
		// (Do uppercase hex characters.)
		oFile.setf(ios::hex, ios::basefield);
		oFile.setf(ios::uppercase);
		oFile << hex << (memLoc->first) << " : " << hex << (memLoc->second) << endl;
		memLoc++;
	}
	
	oFile.close();
}

// Read a file and load the memory data:
void Gate_RAM::inputMemoryFile( string fName ) {
	ifstream iFile( fName.c_str() );
	if(!iFile) {
		WARNING("Gate_RAM::inputMemoryFile() - Couldn't open the memory file for reading.");
		return;
	}

	// Clear the old memory before loading the new one:
	memory.clear();


//********************************************************
//Edit by Joshua Lansford 12/31/06
//Purpose of edit: Let the gui reset its copy of the 
//     memory too
	flushGuiMemory = true;
//End of edit*********************************************

	string temp;
	istringstream theLine;
	unsigned long address = 0, data = 0;
	char dump;
	while (!iFile.eof()) {
	    getline(iFile, temp, '\n');
	    if (temp[0] != '#') {
	    	// This line is a legitimate parseable line - not a comment line.
	    	
	    	// Try to parse the line:
	    	theLine.clear();

	    	
	    	theLine.str(temp);
			theLine.setf(ios::hex, ios::basefield); // The input data is in hex format
	    	theLine >> address >> dump >> data;
	    	if(!theLine.fail()) {
	    		// If the line parsed correctly, then set the memory value:
	    		memory[address] = data;
	    	}
	    }
	}
}

//*************************************************
//Edit by Joshua Lansford 1/22/06
//This will make it so that the logic gate can
//also load Intel Hex files.  This is a format
//which is exported by the zad assembler.
void Gate_RAM::inputMemoryFileFromIntelHex( string fName ){
	ifstream fin( fName.c_str() );
	if( !fin ){
		WARNING("Gate_RAM::inputMemoryFileFromIntelHex() - Couldn't open the memory file for reading.");
		return;
	}

	map< unsigned long, unsigned long > image;
	string error;
	if( !parseIntelHex( fin, image, error ) ){
		WARNING("Gate_RAM::inputMemoryFileFromIntelHex() - " << error);
		return;
	}
	memory.swap( image );
	flushGuiMemory = true;
}
	
//End of edit**************************************


// **************************** END RAM GATE ***********************************



