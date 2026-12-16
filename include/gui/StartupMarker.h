/*****************************************************************************
   Project: CEDAR Logic Simulator

   StartupMarker: telling a startup crash from a later one.

   Armed before anything can fail, disarmed once a window exists; surviving to the
   next launch means the last run never got that far. Not RAII on purpose: a
   destructor runs on none of the deaths this detects, and would run on the one
   path that must keep the marker.
*****************************************************************************/

#pragma once

#include <string>

#include "wx/string.h"

namespace cl {

class StartupMarker {
public:
    explicit StartupMarker(const std::string &dir);  // UTF-8, as stateDir() returns it

    // The previous launch armed the marker and died before disarming it.
    bool lastStartFailed() const;

    void arm() const;
    void disarm() const;

private:
    wxString path;
};

}  // namespace cl
