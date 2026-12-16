/*****************************************************************************
   Project: CEDAR Logic Simulator

   StartupMarker: telling a startup crash from a later one.
*****************************************************************************/

#include "StartupMarker.h"

#include <cstdio>
#include <string>

namespace cl {

#ifdef _WIN32
static const char kPathSeparator = '\\';
#else
static const char kPathSeparator = '/';
#endif

StartupMarker::StartupMarker(const std::string &dir) : path(dir) {
    if (!path.empty() && path[path.size() - 1] != '/' &&
        path[path.size() - 1] != '\\')
        path += kPathSeparator;
    path += "CedarLogic_startup.marker";
}

bool StartupMarker::lastStartFailed() const {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

void StartupMarker::arm() const {
    if (FILE *f = fopen(path.c_str(), "wb")) fclose(f);
}

void StartupMarker::disarm() const {
    remove(path.c_str());
}

}  // namespace cl
