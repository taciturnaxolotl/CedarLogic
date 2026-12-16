/*****************************************************************************
   Project: CEDAR Logic Simulator

   CrashTraceWin: the Windows half of CrashTrace. Walks and symbolizes the
   faulting stack with dbghelp on a standby thread, then hands the crash to the
   reporter.
*****************************************************************************/

#include "CrashPlatform.h"
#include "CrashTrace.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

namespace cl {
namespace crash {

namespace {

std::wstring g_crashLogPath;
std::string g_crashHeader;
// The install folder: dbghelp's default path never includes it, so the .pdb beside the exe went unread.
std::wstring g_symbolSearchPath;
// Usually crashpad's. A process has one filter, so we hand every crash on to it.
LPTOP_LEVEL_EXCEPTION_FILTER g_previousFilter;

// The crash handed to the standby thread, and the events either side of it.
EXCEPTION_POINTERS *g_crashPointers;
HANDLE g_crashThread;
HANDLE g_crashed;
HANDLE g_traceWritten;
HANDLE g_standby;
// A bound, not a measurement: loading the large static .pdb cold; tune after timing --crash-test.
const DWORD kTraceTimeoutMs = 15000;

// Built in full before the file is opened, so a stall mid-walk leaves no header-only trace.
char g_trace[64 * 1024];
size_t g_traceLen;

void appendf(const char *fmt, ...) {
    const size_t room = sizeof(g_trace) - g_traceLen;
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(g_trace + g_traceLen, room, fmt, args);
    va_end(args);
    if (n > 0) g_traceLen += (size_t)n < room ? (size_t)n : room - 1;
}

// Shorten a compiler-emitted absolute source path to a repo-relative one with
// forward slashes (C:\...\CedarLogic\src\gui\guiGate.cpp -> src/gui/guiGate.cpp)
// so the trace's file column stays short and consistent. Writes into buf.
const char *shortSourcePath(const char *full, char *buf, size_t bufLen) {
    const char *p = strstr(full, "src\\");
    if (!p) p = strstr(full, "src/");
    if (!p) { const char *s = strrchr(full, '\\'); p = s ? s + 1 : full; }
    size_t i = 0;
    for (; p[i] && i + 1 < bufLen; i++) buf[i] = (p[i] == '\\') ? '/' : p[i];
    buf[i] = '\0';
    return buf;
}

// UTF-8 into a caller's buffer, for dbghelp's wide names in a narrow trace.
const char *narrowUtf8(const wchar_t *wide, char *buf, int bufLen) {
    if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, buf, bufLen, NULL, NULL) == 0) buf[0] = '\0';
    return buf;
}

// File name only: the full path can carry the user's name into a public issue.
const char *moduleFileName(DWORD64 base, char *buf, int bufLen) {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW((HMODULE)base, path, MAX_PATH);
    const wchar_t *slash = wcsrchr(path, L'\\');
    return narrowUtf8(slash ? slash + 1 : path, buf, bufLen);
}

// Pass the exception to the filter we displaced, with the original record, so
// the reporter sees the fault itself rather than wherever we happened to give
// up. EXCEPTION_CONTINUE_SEARCH when there is nobody behind us, which leaves
// WER and any attached debugger exactly as they were.
LONG chainToPreviousFilter(EXCEPTION_POINTERS *ep) {
    return g_previousFilter ? g_previousFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

// Walk the faulting thread's stack, symbolize it against the .pdb shipped next
// to the exe, and write a readable trace for the next launch to offer.
void writeSymbolizedTrace(EXCEPTION_POINTERS *ep, HANDLE thread) {
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    HANDLE proc = GetCurrentProcess();
    // NO_PROMPTS: dbghelp otherwise opens its own dialogs from a dead process.
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME |
                  SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    SymInitializeW(proc, g_symbolSearchPath.empty() ? NULL
                                                    : g_symbolSearchPath.c_str(),
                   TRUE);

    appendf("%s", g_crashHeader.c_str());
    appendf("Unhandled exception 0x%08lX at %p\n",
            code, ep->ExceptionRecord->ExceptionAddress);

    // For an access violation, ExceptionInformation[0] is 0=read/1=write/8=DEP
    // and [1] is the faulting address -- the actual bad pointer we dereferenced.
    if (code == EXCEPTION_ACCESS_VIOLATION &&
        ep->ExceptionRecord->NumberParameters >= 2) {
        ULONG_PTR kind = ep->ExceptionRecord->ExceptionInformation[0];
        appendf("  %s address 0x%p\n",
                kind == 1 ? "write to" : kind == 8 ? "execute at" : "read from",
                (void *)ep->ExceptionRecord->ExceptionInformation[1]);
    }

    // Faulting instruction as module+RVA, which is stable across ASLR runs and
    // can be mapped back to a source line with the .pdb offline.
    DWORD64 faultBase = SymGetModuleBase64(proc, (DWORD64)ep->ExceptionRecord->ExceptionAddress);
    if (faultBase) {
        char mod[MAX_PATH * 3];
        appendf("  fault at %s +0x%llx (base 0x%llx)\n",
                moduleFileName(faultBase, mod, sizeof(mod)),
                (unsigned long long)((DWORD64)ep->ExceptionRecord->ExceptionAddress - faultBase),
                (unsigned long long)faultBase);
    }
    appendf("\n");

    // StackWalk64 mutates the CONTEXT as it unwinds; the OS still needs the real
    // one to bucket the crash, so walk a copy.
    CONTEXT walkCtx = *ep->ContextRecord;
    CONTEXT *ctx = &walkCtx;
    STACKFRAME64 frame = {};
    DWORD machine;
#if defined(_M_X64)
    machine = IMAGE_FILE_MACHINE_AMD64;
    frame.AddrPC.Offset = ctx->Rip;    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx->Rbp; frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx->Rsp; frame.AddrStack.Mode = AddrModeFlat;
#elif defined(_M_IX86)
    machine = IMAGE_FILE_MACHINE_I386;
    frame.AddrPC.Offset = ctx->Eip;    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx->Ebp; frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx->Esp; frame.AddrStack.Mode = AddrModeFlat;
#else
    machine = IMAGE_FILE_MACHINE_UNKNOWN;
#endif
    int resolved = 0;
    for (int i = 0; i < 96; i++) {
        if (!StackWalk64(machine, proc, thread, &frame, ctx, NULL,
                         SymFunctionTableAccess64, SymGetModuleBase64, NULL))
            break;
        if (frame.AddrPC.Offset == 0) break;
        DWORD64 addr = frame.AddrPC.Offset;

        char symBuf[sizeof(SYMBOL_INFOW) + 512 * sizeof(wchar_t)] = {};
        SYMBOL_INFOW *sym = (SYMBOL_INFOW *)symBuf;
        sym->SizeOfStruct = sizeof(SYMBOL_INFOW);
        sym->MaxNameLen = 511;
        DWORD64 disp = 0;
        if (SymFromAddrW(proc, addr, &disp, sym)) {
            resolved++;
            char name[1024];
            narrowUtf8(sym->Name, name, sizeof(name));
            IMAGEHLP_LINEW64 line = {};
            line.SizeOfStruct = sizeof(line);
            DWORD lineDisp = 0;
            if (SymGetLineFromAddrW64(proc, addr, &lineDisp, &line)) {
                char file[MAX_PATH * 3], rel[MAX_PATH * 3];
                appendf("  %-42s %s:%lu\n", name,
                        shortSourcePath(narrowUtf8(line.FileName, file, sizeof(file)),
                                        rel, sizeof(rel)),
                        line.LineNumber);
            } else {
                appendf("  %s +0x%llx\n", name, (unsigned long long)disp);
            }
        } else {
            DWORD64 base = SymGetModuleBase64(proc, addr);
            if (base) {
                char mod[MAX_PATH * 3];
                appendf("  %s +0x%llx\n", moduleFileName(base, mod, sizeof(mod)),
                        (unsigned long long)(addr - base));
            } else {
                appendf("  0x%llx\n", (unsigned long long)addr);
            }
        }
    }
    // A trace of bare offsets reads the same whether the .pdb was missing,
    // mismatched, or simply never looked for, and telling those apart after the
    // fact once cost an evening of disassembly. Say which it was, in the report.
    if (resolved == 0) {
        IMAGEHLP_MODULE64 mi = {};
        mi.SizeOfStruct = sizeof(mi);
        const char *state = "the faulting module was not found";
        if (faultBase && SymGetModuleInfo64(proc, faultBase, &mi)) {
            switch (mi.SymType) {
                case SymNone:     state = "no symbols for the module"; break;
                case SymExport:   state = "exports only, no .pdb"; break;
                case SymPdb:      state = "a .pdb loaded but matched nothing"; break;
                case SymDeferred: state = "symbol loading never ran"; break;
                default:          state = "symbols of some other kind"; break;
            }
        }
        appendf("\n  No names above: %s.\n  Looked in: %s\n", state,
                g_symbolSearchPath.empty() ? "dbghelp's default path"
                                           : "the folder CedarLogic.exe runs from");
    }

    HANDLE h = CreateFileW(g_crashLogPath.c_str(), GENERIC_WRITE, 0, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(h, g_trace, (DWORD)g_traceLen, &wrote, NULL);
    CloseHandle(h);
}

// Started at install and idle until a crash. Its own stack survives a stack
// overflow, and a fault inside dbghelp stays here instead of replacing the crash.
DWORD WINAPI standbyTraceThread(LPVOID) {
    WaitForSingleObject(g_crashed, INFINITE);
    __try {
        writeSymbolizedTrace(g_crashPointers, g_crashThread);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    SetEvent(g_traceWritten);
    return 0;
}

// Installed after crashpad, whose filter never returns; the bounded wait trades the local trace for the report.
LONG WINAPI writeCrashTrace(EXCEPTION_POINTERS *ep) {
    // Never reset: a second fault must not truncate the first one's report.
    static LONG entered = 0;
    if (InterlockedExchange(&entered, 1) != 0) return chainToPreviousFilter(ep);

    if (g_traceWritten) {
        g_crashPointers = ep;
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                        &g_crashThread, 0, FALSE, DUPLICATE_SAME_ACCESS);
        SetEvent(g_crashed);
        // The standby thread is gone if this crash came during ExitProcess's DLL detach.
        const HANDLE done[] = {g_traceWritten, g_standby};
        WaitForMultipleObjects(2, done, FALSE, kTraceTimeoutMs);
    }
    return chainToPreviousFilter(ep);
}

std::wstring exeDirectory() {
    wchar_t path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    std::wstring dir(path, n);
    const size_t slash = dir.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : dir.substr(0, slash);
}

// For CreateFileW: the narrow file calls read paths in the ANSI code page.
std::wstring widenUtf8(const std::string &utf8) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), NULL, 0);
    std::wstring wide(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), &wide[0], n);
    return wide;
}

}  // namespace

void installPlatformHandler(const std::string &logPath, const std::string &header) {
    g_crashLogPath = widenUtf8(logPath);
    g_crashHeader = header;
    g_symbolSearchPath = exeDirectory();
    g_crashed = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_traceWritten = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_standby = g_crashed && g_traceWritten
                    ? CreateThread(NULL, 0, standbyTraceThread, NULL, 0, NULL)
                    : NULL;
    if (!g_standby) g_traceWritten = NULL;  // no thread to wait for: hand crashes straight on
    g_previousFilter = SetUnhandledExceptionFilter(writeCrashTrace);
}

// The filter only signals the standby thread, which walks the stack on its own.
void giveThisThreadASignalStack() {}

}  // namespace crash
}  // namespace cl
