/*****************************************************************************
   Project: CEDAR Logic Simulator

   FileLock: see FileLock.h.
*****************************************************************************/

#include "FileLock.h"

#include <wx/filename.h>
#include <wx/textfile.h>
#include <wx/utils.h>
#include <wx/process.h>
#include <wx/datetime.h>
#include <wx/log.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

// Hidden so nobody attaches it instead of the circuit. Releases up to 3.4 wrote
// the visible "~" form; still read so those copies and their crashes are seen.
const char* const kPrefix = ".~";
const char* const kLegacyPrefix = "~";

// Beside the document, so other machines on a shared drive see it.
wxString lockPathFor(const std::string& path, const char* prefix = kPrefix) {
	wxFileName file(path);
	if (!file.IsOk() || file.GetFullName().empty()) return "";
	file.SetFullName(prefix + file.GetFullName() + ".lck");
	return file.GetFullPath();
}

void hide(const wxString& path) {
#ifdef _WIN32
	const DWORD attrs = GetFileAttributesW(path.wc_str());
	if (attrs != INVALID_FILE_ATTRIBUTES)
		SetFileAttributesW(path.wc_str(), attrs | FILE_ATTRIBUTE_HIDDEN);
#else
	(void)path;   // the leading dot does it
#endif
}

wxString ownerTag() {
	return wxString::Format("%s@%s:%ld", wxGetUserId(), wxGetHostName(),
	                        (long)wxGetProcessId());
}

std::string holderOf(const wxString& lock) {
	if (lock.empty() || !wxFileName::FileExists(lock)) return "";
	wxLogNull quiet;   // an unreadable lock is no lock, not an error dialog

	wxTextFile file;
	if (!file.Open(lock)) return "";
	const wxString owner = file.GetLineCount() > 0 ? file.GetFirstLine() : wxString();
	const wxString taken = file.GetLineCount() > 1 ? file.GetLine(1) : wxString();
	file.Close();

	const wxString host = owner.AfterFirst('@').BeforeLast(':');
	const long pid = wxAtol(owner.AfterLast(':'));

	if (host == wxGetHostName() && pid > 0) {
		if (pid == (long)wxGetProcessId()) return "";   // reopening our own document
		if (!wxProcess::Exists((int)pid)) {             // a crashed session's: clear it
			wxRemoveFile(lock);
			return "";
		}
	}

	wxString who = owner.BeforeFirst(':');   // user@host, the pid means nothing
	if (!taken.empty()) who += " since " + taken;
	return who.ToStdString();
}

}  // namespace

FileLock::~FileLock() {
	release();
}

std::string FileLock::heldBy(const std::string& path) {
	for (const char* prefix : {kPrefix, kLegacyPrefix}) {
		const std::string who = holderOf(lockPathFor(path, prefix));
		if (!who.empty()) return who;
	}
	return "";
}

void FileLock::acquire(const std::string& path) {
	release();

	const wxString lock = lockPathFor(path);
	if (lock.empty()) return;

	wxLogNull quiet;   // read-only folders are common (lab shares); fail silently
	// Also drops an old-format lock, which "Open Anyway" means to take over.
	for (const char* prefix : {kPrefix, kLegacyPrefix}) {
		const wxString stale = lockPathFor(path, prefix);
		if (wxFileName::FileExists(stale)) wxRemoveFile(stale);
	}
	wxTextFile file;
	if (!file.Create(lock))
		return;   // read-only media, or a directory we cannot write: no lock
	file.AddLine(ownerTag());
	file.AddLine(wxDateTime::Now().Format("%Y-%m-%d %H:%M"));
	file.Write();
	file.Close();
	hide(lock);

	lockPath = lock.ToStdString();
}

void FileLock::release() {
	if (lockPath.empty()) return;
	wxLogNull quiet;   // already gone (synced away, drive pulled) is fine
	wxRemoveFile(lockPath);
	lockPath.clear();
}
