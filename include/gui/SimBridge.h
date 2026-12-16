/*****************************************************************************
   Project: CEDAR Logic Simulator

   SimBridge: the state the GUI thread and the background threads (threadLogic,
   the logic thread) coordinate through. Extracted from the MainApp God-singleton
   (Workstream C); reach it via simBridge() instead of wxGetApp().

   Lock order: logicBatchLock, then mexMessages. Each drain holds mexMessages
   only to swap its queue out, so a reply can be sent while the batch runs.
*****************************************************************************/

#pragma once

#include "wx/thread.h"
#include "wx/stopwatch.h"
#include <deque>
#include <unordered_map>
#include "klsMessage.h"
#include "logic_values.h"

class threadLogic;

class SimBridge {
public:
	// Held per logic batch, replies included, so a reset taking it leaves no stale reply; also guards logicThread.
	wxCriticalSection logicBatchLock;

	// Posted by the logic thread as it exits so OnQuit can block on teardown.
	wxSemaphore m_semAllDone;

	// Guards the two message queues (both directions of GUI <-> logic).
	wxMutex mexMessages;
	std::deque< klsMessage::Message > dGUItoLOGIC;
	std::deque< klsMessage::Message > dLOGICtoGUI;

	// Signaled (under mexMessages) whenever a message is queued for the logic
	// thread, so it can block until there is work instead of polling. Bound to
	// mexMessages; wait only with that mutex held.
	wxCondition msgForLogic{ mexMessages };

	// Guards wireStateBuffer, the batch of wire-state updates the logic thread
	// produces for the GUI to drain.
	wxMutex wireStateMutex;
	std::unordered_map< IDType, StateType > wireStateBuffer;

	// Stopwatch for timing between step calls.
	wxStopWatch appSystemTime;

	threadLogic* logicThread = nullptr;
};

// The process-wide GUI<->logic bridge. Lives for the whole run; constructed on
// first use.
SimBridge& simBridge();
