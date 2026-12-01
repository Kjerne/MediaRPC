// Last-chance crash report: on an unhandled exception, write the exception code and
// the call stack (function + file:line when the .pdb is next to the exe) to
// mediarpc-crash.log in the settings folder, then let Windows handle the crash as usual.
// Plain Win32 only: the process is in a broken state, so no Qt, no heap-heavy work.

#include "app/config.h"

#include <QDir>
#include <QString>

#include <windows.h>
#include <dbghelp.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace mrpc::crashlog {

namespace {
wchar_t g_path[MAX_PATH] = {};

LONG WINAPI onCrash(EXCEPTION_POINTERS* ep) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_path, L"a") != 0 || !f) return EXCEPTION_CONTINUE_SEARCH;
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::fprintf(f, "\n=== crash %04d-%02d-%02d %02d:%02d:%02d  code 0x%08lX at %p  thread %lu\n", st.wYear, st.wMonth, st.wDay,
                 st.wHour, st.wMinute, st.wSecond, ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress,
                 GetCurrentThreadId());

    HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(proc, nullptr, TRUE);

    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 frame = {};
    frame.AddrPC.Offset = ctx.Rip;
    frame.AddrFrame.Offset = ctx.Rbp;
    frame.AddrStack.Offset = ctx.Rsp;
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;

    alignas(SYMBOL_INFO) char symBuf[sizeof(SYMBOL_INFO) + 512];
    for (int i = 0; i < 48; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, GetCurrentThread(), &frame, &ctx, nullptr, SymFunctionTableAccess64,
                         SymGetModuleBase64, nullptr) ||
            !frame.AddrPC.Offset)
            break;
        const DWORD64 addr = frame.AddrPC.Offset;
        char module[MAX_PATH] = "?";
        if (const DWORD64 base = SymGetModuleBase64(proc, addr)) {
            GetModuleFileNameA(reinterpret_cast<HMODULE>(base), module, MAX_PATH);
            if (const char* slash = std::strrchr(module, '\\')) std::memmove(module, slash + 1, std::strlen(slash));
        }
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(symBuf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 511;
        DWORD64 disp = 0;
        const bool haveSym = SymFromAddr(proc, addr, &disp, sym);
        IMAGEHLP_LINE64 line = {};
        line.SizeOfStruct = sizeof(line);
        DWORD lineDisp = 0;
        if (haveSym && SymGetLineFromAddr64(proc, addr, &lineDisp, &line))
            std::fprintf(f, "  #%02d %s!%s  (%s:%lu)\n", i, module, sym->Name, line.FileName, line.LineNumber);
        else if (haveSym)
            std::fprintf(f, "  #%02d %s!%s+0x%llx\n", i, module, sym->Name, static_cast<unsigned long long>(disp));
        else
            std::fprintf(f, "  #%02d %s+0x%llx\n", i, module, static_cast<unsigned long long>(addr));
    }
    SymCleanup(proc);
    std::fclose(f);
    return EXCEPTION_CONTINUE_SEARCH;   // Windows Error Reporting still gets it
}
}  // namespace

void install() {
    const QString path = QDir::toNativeSeparators(QDir(cfg().settingsDir()).filePath(QStringLiteral("mediarpc-crash.log")));
    path.toWCharArray(g_path);
    g_path[std::min<qsizetype>(path.size(), MAX_PATH - 1)] = L'\0';
    SetUnhandledExceptionFilter(onCrash);
}

}  // namespace mrpc::crashlog
