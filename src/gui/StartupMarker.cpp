/*****************************************************************************
   Project: CEDAR Logic Simulator

   StartupMarker: telling a startup crash from a later one.
*****************************************************************************/

#include "StartupMarker.h"

#include "wx/ffile.h"
#include "wx/filefn.h"
#include "wx/filename.h"
#include "wx/log.h"

namespace cl {

StartupMarker::StartupMarker(const std::string &dir)
    : path(wxFileName(wxString::FromUTF8(dir), "CedarLogic_startup.marker").GetFullPath()) {}

bool StartupMarker::lastStartFailed() const {
    return wxFileExists(path);
}

void StartupMarker::arm() const {
    wxLogNull quiet;  // an unwritable folder costs the marker, not a startup error dialog
    wxFFile(path, "wb");
}

void StartupMarker::disarm() const {
    wxRemoveFile(path);
}

}  // namespace cl
