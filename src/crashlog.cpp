// Access violation logging. See crashlog.h.
#include <windows.h>

#include "crashlog.h"
#include "log.h"

namespace csl {
namespace {

LONG g_reported = 0;
constexpr LONG kMaxReports = 3;

// Writes "<module file name>+0x<offset>" for an address into out
// (out must hold MAX_PATH + 32 characters).
void DescribeAddress(const void* address, char* out) {
    HMODULE module = nullptr;
    char path[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(address), &module) &&
        GetModuleFileNameA(module, path, MAX_PATH)) {
        const char* name = path;
        for (const char* p = path; *p; ++p) {
            if (*p == '\\' || *p == '/') name = p + 1;
        }
        wsprintfA(out, "%s+0x%lX", name,
                  static_cast<unsigned long>(reinterpret_cast<ULONG_PTR>(address) - reinterpret_cast<ULONG_PTR>(module)));
        return;
    }
    wsprintfA(out, "0x%08lX", static_cast<unsigned long>(reinterpret_cast<ULONG_PTR>(address)));
}

LONG CALLBACK OnException(PEXCEPTION_POINTERS info) {
    const EXCEPTION_RECORD* record = info->ExceptionRecord;
    if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedIncrement(&g_reported) > kMaxReports) return EXCEPTION_CONTINUE_SEARCH;

    // Static buffers: the handler may run with little stack left. Reports are
    // limited and counted with InterlockedIncrement above.
    static char where[MAX_PATH + 32];
    DescribeAddress(record->ExceptionAddress, where);
    const ULONG_PTR kind = record->NumberParameters >= 2 ? record->ExceptionInformation[0] : 0;
    const ULONG_PTR target = record->NumberParameters >= 2 ? record->ExceptionInformation[1] : 0;
    const CONTEXT* c = info->ContextRecord;
    Log("access violation at %s (%s 0x%08lX) eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX esp=%08lX",
        where, kind == 1 ? "write" : (kind == 8 ? "execute" : "read"), static_cast<unsigned long>(target),
        c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Esp);

    // Return address on top of the stack: usually the caller when the fault is
    // inside a called function.
    // Read it only if the page is committed, readable and not a guard page, so
    // the handler can never raise a second exception.
    const ULONG_PTR* stack = reinterpret_cast<const ULONG_PTR*>(c->Esp);
    MEMORY_BASIC_INFORMATION page = {};
    const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                           PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if (stack && VirtualQuery(stack, &page, sizeof(page)) == sizeof(page) && page.State == MEM_COMMIT &&
        (page.Protect & readable) && !(page.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
        reinterpret_cast<const BYTE*>(stack) + sizeof(ULONG_PTR) <=
            static_cast<const BYTE*>(page.BaseAddress) + page.RegionSize) {
        static char caller[MAX_PATH + 32];
        DescribeAddress(reinterpret_cast<const void*>(stack[0]), caller);
        Log("  [esp] = %s", caller);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void InstallCrashLog() { AddVectoredExceptionHandler(0, OnException); }

}  // namespace csl
