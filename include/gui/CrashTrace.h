/*****************************************************************************
   Project: CEDAR Logic Simulator

   CrashTrace: writing a stack trace when the app dies.

   Writes the file and nothing else; the next launch offers it. Paths are
   computed at startup so the handler itself allocates nothing.
*****************************************************************************/

#pragma once

#include <string>

namespace cl {
namespace crash {

// Compute the report path (needs wx) and install the platform crash handler.
// Called once at startup, on the main thread.
void installCrashHandler();

// Paths here are UTF-8, so a user name outside the ANSI code page survives them.

// Where installCrashHandler() decided the trace goes. Empty until then.
const std::string &logPath();

// Per-user folder for the trace, the startup marker and the reporter's crashdb; not the temp folder, which Linux shares between users.
std::string stateDir();

// Lets the crash handler run after this thread overflows its stack. One thread
// per call; installCrashHandler() covers the thread that calls it.
void giveThisThreadASignalStack();

}  // namespace crash
}  // namespace cl
