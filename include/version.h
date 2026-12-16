
#pragma once
#include <string>

// Get version major, minor, and build date in lexicographically sortable order.
// It may seem silly to use date instead of version number, but I know we'll forget
// to manually update the version number.
// Besides, the version number is still the primary sort because it comes first in the
// VERSION_NUMBER_STRING anyway.
std::string VERSION_NUMBER_STRING();

// Get just the version number (e.g., "2.3.8", or "3.5.0-rc1" for a prerelease)
std::string VERSION_NUMBER();

#ifdef _WIN32
// The version WinSparkle compares, wide: the suffix's "-" dropped, so 3.5.0rc1 sorts before 3.5.0.
std::wstring UPDATE_VERSION_W();
#endif

// Get title bar text.
std::string VERSION_TITLE();

// Get about dialog text.
std::string VERSION_ABOUT_TEXT();