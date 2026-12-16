#pragma once

#include <cstdint>
#include <limits>
#include <string>

namespace cl {

// Number parsing for both .cdl readers.
//
// The readers used to call std::stod / std::stoi directly, which threw
// std::invalid_argument / std::out_of_range -- a different exception family
// from every other error here, carrying messages like "stod: no conversion"
// that ended up in front of users. These throw std::runtime_error with the
// same shape as the rest of the format errors, and they name what failed.
//
// They are also stricter than std::stod: trailing junk is an error rather than
// a value. "3abc" is a malformed coordinate, not 3.

// Check that an identifier is a decimal integer. Ids are strings in the model and
// integers everywhere they are used, so one that does not convert becomes 0 and
// silently aliases two objects onto each other. Throws std::runtime_error.
//
// An empty id is refused only where the id is an identity that other things point
// at, which is a gate uuid or a wire id. A segment label may be absent: legacy
// documents leave it out, and it means nothing outside its own wire.
//
// An id above kMaxId is refused too, since the editor counts new ids up from the largest loaded.
void requireId(const std::string &text, const std::string &what, bool allowEmpty = true);

// Half of a 32-bit long (Windows), leaving the editor room to keep counting past a loaded id.
constexpr unsigned long kMaxId = std::numeric_limits<std::int32_t>::max() / 2;

// `what` is the context shown in the message, e.g. "(at ...)" or "<position>".
double parseDouble(const std::string &text, const std::string &what);
long parseLong(const std::string &text, const std::string &what);

// Whether a double can be written and read back: finite, and 0 or normal (not subnormal).
bool inRange(double v);

// The nesting limit both parsers enforce. A well-formed document reaches 5
// levels in v3 and 7 in v1/v2, and neither grows with circuit size: gates,
// pages, and wire segments widen a level, they never add one. The cap exists
// because both parsers recurse per level, so an unbounded file is a stack
// overflow waiting to happen.
constexpr int kMaxDepth = 64;

} // namespace cl
