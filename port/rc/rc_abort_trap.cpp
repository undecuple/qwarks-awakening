/* Abort/terminate trap (2026-11-26, a test host's exit 3 diagnostic; header: rc_abort_trap.h).
 *
 * On a second test host every A4O run ends with exit code 3 right after D3D12 device init, with no RC_LOGE line and no crash file:
 * the usual abort()/std::terminate status, which leaves nothing behind (msvcrt.dll's abort() raises SIGABRT and then
 * calls _exit(3); a GUI-subsystem exe has no console for its "abnormal program termination" text; the crash filter
 * of patch 2030 never runs because no SEH exception is raised). This TU installs, at the top of main():
 *   - signal(SIGABRT): abort() from any module that uses msvcrt.dll's abort (the exe's own code and the runtime);
 *     the handler prints and returns, so msvcrt goes on to _exit(3) exactly as before;
 *   - std::set_terminate: the current exception's type and what() if there is one, then _exit(3) (the code the
 *     default handler's abort() gives);
 *   - _set_invalid_parameter_handler / _set_purecall_handler: mingw-w64's own emulations for msvcrt.dll (static, no
 *     new DLL import; they cover mingw's secure-CRT and _purecall paths only). The invalid-parameter one prints and
 *     returns (the call keeps returning its error code as before); purecall prints and _exit(3)s. g++ code reaches a
 *     pure virtual call through __cxa_pure_virtual -> std::terminate, so the terminate handler is the one that sees it;
 *   - level 2 only (RC_ABORT_TRAP=2): a TLS callback that prints the backtrace of the thread ending the process
 *     through ExitProcess (exit(), _exit(), abort()'s _exit(3), ExitProcess() from any module: they all run the
 *     exe's TLS callbacks with DLL_PROCESS_DETACH on the exiting thread, after the other threads are gone), and
 *     _set_error_mode(_OUT_TO_STDERR) so a CRT error message is not a message box nobody sees. Not installed by
 *     default because a normal exit prints a backtrace there too. TerminateProcess skips it (the logger's fatal
 *     path does that, after its own fatal line and exit code 70).
 * _set_abort_behavior does not exist in msvcrt.dll (msvcr80+ only; the MinGW build links msvcrt.dll,
 * __MSVCRT_VERSION__ 0x600), so it is not used.
 *
 * Output: one "[abort-trap] <what>" line, then "[abort-trap]   #N 0xADDR module+0xOFFSET" frames
 * (RtlCaptureStackBackTrace; offsets are image-relative, feed them to addr2line/objdump with the exe), then
 * "[abort-trap] end". Written with WriteFile to a duplicate of the stderr handle taken at install time (the logger's
 * stdio redirect and the CRT's FILE locks are not involved, and the CRT closing its streams at exit does not close
 * it), flushed, and also passed to OutputDebugStringA (WINEDEBUG=+debugstr shows it in Proton's log).
 * RC_ABORT_TRAP=0 installs nothing. Normal runs: the handlers are installed and never called. */
#include "rc_abort_trap.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" int rc_abort_trap_level(const char* env)
{
    if (!env || !*env) return 1;
    if (!strcmp(env, "0")) return 0;
    if (!strcmp(env, "2")) return 2;
    return 1;
}

extern "C" size_t rc_abort_trap_frame(char* out, size_t cap, unsigned idx, uintptr_t addr, const char* module,
                                      uintptr_t base)
{
    int n;
    if (!out || !cap) return 0;
    if (module && *module && base && addr >= base)
        n = snprintf(out, cap, "[abort-trap]   #%u 0x%016llx %s+0x%llx\n", idx, (unsigned long long)addr, module,
                     (unsigned long long)(addr - base));
    else
        n = snprintf(out, cap, "[abort-trap]   #%u 0x%016llx ?\n", idx, (unsigned long long)addr);
    if (n < 0) { out[0] = 0; return 0; }
    if ((size_t)n >= cap) {   /* truncated: keep the newline */
        if (cap >= 2) out[cap - 2] = '\n';
        out[cap - 1] = 0;
        return cap - 1;
    }
    return (size_t)n;
}

#if defined(_WIN32)
#include <windows.h>
#include <signal.h>
#include <exception>
#include <typeinfo>
#include <cxxabi.h>

static HANDLE g_err;            /* duplicate of the stderr handle (NULL: only OutputDebugStringA) */
static int g_level;
static volatile LONG g_inv_count;

static void emit(const char* s, size_t n)
{
    if (!n) return;
    if (g_err) {
        DWORD w = 0;
        WriteFile(g_err, s, (DWORD)n, &w, NULL);
        FlushFileBuffers(g_err);
    }
    OutputDebugStringA(s);
}

static void emitf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void emitf(const char* fmt, ...)
{
    char b[768];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof b) { n = (int)sizeof b - 1; b[n - 1] = '\n'; }
    emit(b, (size_t)n);
}

static void backtrace_here(unsigned skip)
{
    void* fr[62];
    USHORT n = RtlCaptureStackBackTrace((DWORD)(skip + 1), 62, fr, NULL);
    for (USHORT i = 0; i < n; i++) {
        HMODULE m = NULL;
        char path[MAX_PATH] = "", line[MAX_PATH + 80];
        const char* name = NULL;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)fr[i], &m) && m && GetModuleFileNameA(m, path, sizeof path)) {
            const char* p = strrchr(path, '\\');
            name = p ? p + 1 : path;
        }
        size_t k = rc_abort_trap_frame(line, sizeof line, i, (uintptr_t)fr[i], name, (uintptr_t)m);
        emit(line, k);
    }
    if (!n) emitf("[abort-trap]   (no frames: RtlCaptureStackBackTrace returned 0)\n");
    emitf("[abort-trap] end\n");
}

static void flush_crt(void)
{
    fflush(stdout);   /* what the program printed before this goes first (this TU has no logger redirect) */
    fflush(stderr);
}

static void on_sigabrt(int)
{
    flush_crt();
    emitf("[abort-trap] SIGABRT: abort() was called on thread %lu; the process exits with code 3 (msvcrt abort)\n",
          (unsigned long)GetCurrentThreadId());
    backtrace_here(0);
    signal(SIGABRT, on_sigabrt);   /* returning lets abort() go on to _exit(3), as without the trap */
}

static void on_terminate()
{
    char type[256] = "", what[384] = "";
    std::exception_ptr ep = std::current_exception();
    if (ep) {
        const std::type_info* t = abi::__cxa_current_exception_type();
        if (t) {
            int st = 0;
            char* dm = abi::__cxa_demangle(t->name(), NULL, NULL, &st);
            snprintf(type, sizeof type, "%s", dm && !st ? dm : t->name());
            free(dm);
        }
        try { std::rethrow_exception(ep); }
        catch (const std::exception& e) { snprintf(what, sizeof what, "%s", e.what()); }
        catch (...) { snprintf(what, sizeof what, "(not a std::exception)"); }
    }
    flush_crt();
    if (ep)
        emitf("[abort-trap] std::terminate on thread %lu: uncaught exception of type %s, what(): %s; exit code 3\n",
              (unsigned long)GetCurrentThreadId(), type[0] ? type : "?", what);
    else
        emitf("[abort-trap] std::terminate on thread %lu with no active exception (pure virtual call, a throw out "
              "of a noexcept function or destructor, or std::terminate called directly); exit code 3\n",
              (unsigned long)GetCurrentThreadId());
    backtrace_here(0);
    _exit(3);
}

static _invalid_parameter_handler g_prev_inv;

static void narrow(const wchar_t* w, char* out, int cap)
{
    out[0] = 0;
    if (w && !WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL)) out[0] = 0;
    out[cap - 1] = 0;
}

static void on_invalid_parameter(const wchar_t* expr, const wchar_t* func, const wchar_t* file, unsigned int line,
                                 uintptr_t res)
{
    LONG c = InterlockedIncrement(&g_inv_count);
    if (c <= 8) {
        char e[160], f[96], fl[160];
        narrow(expr, e, sizeof e); narrow(func, f, sizeof f); narrow(file, fl, sizeof fl);
        emitf("[abort-trap] invalid parameter #%ld on thread %lu: expr '%s' function '%s' file '%s' line %u (the "
              "call returns its error as before)\n", (long)c, (unsigned long)GetCurrentThreadId(), e, f, fl, line);
        backtrace_here(0);
    }
    if (g_prev_inv) g_prev_inv(expr, func, file, line, res);
}

static void on_purecall(void)
{
    flush_crt();
    emitf("[abort-trap] pure virtual call (_purecall) on thread %lu; exit code 3\n", (unsigned long)GetCurrentThreadId());
    backtrace_here(0);
    _exit(3);
}

/* Level 2: the exe's TLS callback, run with DLL_PROCESS_DETACH by ExitProcess on the exiting thread. */
static void NTAPI rc_abort_trap_tls(PVOID, DWORD reason, PVOID)
{
    if (reason != DLL_PROCESS_DETACH || g_level < 2) return;
    DWORD code = 0;
    if (!GetExitCodeProcess(GetCurrentProcess(), &code)) code = 0xFFFFFFFFu;
    emitf("[abort-trap] process exit through ExitProcess on thread %lu (exit status now %lu; 259 = not known yet); "
          "the thread's stack:\n", (unsigned long)GetCurrentThreadId(), (unsigned long)code);
    backtrace_here(0);
}
extern "C" {
/* .CRT$XLF sorts between mingw's __xl_a (.CRT$XLA) and __xl_z (.CRT$XLZ): an entry of the exe's TLS callback list. */
extern const PIMAGE_TLS_CALLBACK rc_abort_trap_tls_entry;
__attribute__((section(".CRT$XLF"), used)) const PIMAGE_TLS_CALLBACK rc_abort_trap_tls_entry = rc_abort_trap_tls;
}

extern "C" void rc_abort_trap_install(void)
{
    g_level = rc_abort_trap_level(getenv("RC_ABORT_TRAP"));
    if (!g_level) return;
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    if (h && h != INVALID_HANDLE_VALUE &&
        !DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &g_err, 0, FALSE, DUPLICATE_SAME_ACCESS))
        g_err = NULL;
    signal(SIGABRT, on_sigabrt);
    std::set_terminate(on_terminate);
    g_prev_inv = _set_invalid_parameter_handler(on_invalid_parameter);
    _set_purecall_handler(on_purecall);
    if (g_level >= 2) _set_error_mode(_OUT_TO_STDERR);
    if (g_level >= 2) {   /* one line so the log shows the trap is armed (level 1 stays silent) */
        emitf("[abort-trap] armed (RC_ABORT_TRAP=2): SIGABRT, terminate, invalid parameter, purecall, exit stack; "
              "stderr %s\n", g_err ? "duplicated" : "not available (OutputDebugString only)");
    }
}
#else
extern "C" void rc_abort_trap_install(void) {}
#endif
