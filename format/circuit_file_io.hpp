#pragma once

#include "circuit_file.hpp"
#include <string>

namespace cl {

// Serialize a CircuitFile to the v3 S-expression text form.
std::string writeCircuitFile(const CircuitFile &cf);

// Parse v3 S-expression text into a CircuitFile. Throws std::runtime_error on
// malformed input or an unsupported formatVersion.
CircuitFile readCircuitFile(const std::string &text);

// Just the (version N) of v3 text, without checking that this build supports it. A
// leading byte order mark is skipped. Throws std::runtime_error when the text is not a
// (cedarlogic ...) document or N does not fit an int.
int readFormatVersion(const std::string &text);

} // namespace cl
