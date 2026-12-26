#ifdef _WIN32

#include "win_memory.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <csetjmp>
#include <cstring>
#include <string>

namespace cmv3 {

namespace {

bool is_readable_protect(DWORD prot) noexcept {
    if (prot & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    const DWORD base = prot & 0xFFu;
    return base == PAGE_READONLY || base == PAGE_READWRITE ||
           base == PAGE_WRITECOPY || base == PAGE_EXECUTE_READ ||
           base == PAGE_EXECUTE_READWRITE || base == PAGE_EXECUTE_WRITECOPY;
}

bool is_writable_protect(DWORD prot) noexcept {
    if (prot & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    const DWORD base = prot & 0xFFu;
    return base == PAGE_READWRITE || base == PAGE_WRITECOPY ||
           base == PAGE_EXECUTE_READWRITE || base == PAGE_EXECUTE_WRITECOPY;
}

bool is_executable_protect(DWORD prot) noexcept {
    if (prot & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    const DWORD base = prot & 0xFFu;
    return base == PAGE_EXECUTE || base == PAGE_EXECUTE_READ ||
           base == PAGE_EXECUTE_READWRITE || base == PAGE_EXECUTE_WRITECOPY;
}

bool check_range_accessible(uint64_t addr, size_t len, bool require_write) noexcept {
    if (addr < 0x10000ull || len == 0) return false;
    uint64_t cur = addr;
    const uint64_t end = addr + len;
    if (end < addr) return false;

    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(cur)), &mbi, sizeof(mbi)) == 0) {
            return false;
        }
        if (mbi.State != MEM_COMMIT) return false;
        if (require_write ? !is_writable_protect(mbi.Protect) : !is_readable_protect(mbi.Protect)) {
            return false;
        }
        const uint64_t region_end =
            static_cast<uint64_t>(reinterpret_cast<uintptr_t>(mbi.BaseAddress)) + mbi.RegionSize;
        if (region_end <= cur) return false;
        cur = region_end;
    }
    return true;
}

// Thread-local Vectored Exception Handler guard for calling RemovePersistedEntity on MinGW/MSVC.
struct GuardState {
    bool active = false;
    DWORD tid = 0;
    jmp_buf env{};
};

thread_local GuardState t_guard{};

LONG WINAPI persistence_veh_handler(PEXCEPTION_POINTERS info) {
    if (t_guard.active && GetCurrentThreadId() == t_guard.tid && info && info->ExceptionRecord) {
        const DWORD code = info->ExceptionRecord->ExceptionCode;
        if (code == EXCEPTION_ACCESS_VIOLATION ||
            code == EXCEPTION_IN_PAGE_ERROR ||
            code == EXCEPTION_ILLEGAL_INSTRUCTION ||
            code == EXCEPTION_PRIV_INSTRUCTION) {
            t_guard.active = false;
            longjmp(t_guard.env, 1);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

bool try_heap_candidate(
    WinMemory& mem,
    uint64_t candidate_base,
    bool fast_path,
    HeapRegion& out_heap,
    std::vector<ngc::ControllerHandle>& out_controllers)
{
    if (candidate_base < 0x10000ull) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(candidate_base)), &mbi, sizeof(mbi)) == 0) {
        return false;
    }
    if (mbi.State != MEM_COMMIT || !is_writable_protect(mbi.Protect)) return false;
    const size_t region_size = static_cast<size_t>(mbi.RegionSize);
    if (region_size < 1024u * 1024u || region_size > 256u * 1024u * 1024u) return false;

    const uint64_t base = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(mbi.BaseAddress));
    auto ctrls = ngc::find_fitness_controllers(mem, base, region_size);
    if (ctrls.empty()) return false;

    out_heap.base = base;
    out_heap.size = region_size;
    out_heap.via_fast_path = fast_path;
    out_controllers = std::move(ctrls);
    return true;
}

} // namespace

bool WinMemory::read_bytes(uint64_t addr, void* out, size_t len) const {
    if (!out || len == 0) return false;
    if (!check_range_accessible(addr, len, false)) return false;
    SIZE_T bytes_read = 0;
    const BOOL ok = ReadProcessMemory(
        GetCurrentProcess(),
        reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(addr)),
        out,
        len,
        &bytes_read);
    return ok != 0 && bytes_read == len;
}

bool WinMemory::write_bytes(uint64_t addr, const void* data, size_t len) {
    if (!data || len == 0) return false;
    if (!check_range_accessible(addr, len, true)) return false;
    SIZE_T bytes_written = 0;
    const BOOL ok = WriteProcessMemory(
        GetCurrentProcess(),
        reinterpret_cast<LPVOID>(static_cast<uintptr_t>(addr)),
        data,
        len,
        &bytes_written);
    return ok != 0 && bytes_written == len;
}

GameImageInfo WinMemory::find_game_image_info() {
    GameImageInfo info{};
    HMODULE mods[512]{};
    DWORD needed = 0;
    const HANDLE proc = GetCurrentProcess();

    if (EnumProcessModules(proc, mods, sizeof(mods), &needed)) {
        const size_t count = std::min<size_t>(needed / sizeof(HMODULE), 512u);
        for (size_t i = 0; i < count; ++i) {
            char name[MAX_PATH]{};
            if (GetModuleBaseNameA(proc, mods[i], name, sizeof(name)) > 0) {
                std::string s(name);
                for (char& c : s) {
                    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                }
                if (s.rfind("larp-image-", 0) == 0 && s.size() > 4 &&
                    s.compare(s.size() - 4, 4, ".dll") == 0) {
                    MODULEINFO mi{};
                    if (GetModuleInformation(proc, mods[i], &mi, sizeof(mi))) {
                        info.base = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(mi.lpBaseOfDll));
                        info.size = static_cast<uint64_t>(mi.SizeOfImage);
                        info.is_larp_dll = true;
                        return info;
                    }
                }
            }
        }
    }

    HMODULE main_mod = GetModuleHandleA(nullptr);
    if (main_mod != nullptr) {
        MODULEINFO mi{};
        if (GetModuleInformation(proc, main_mod, &mi, sizeof(mi))) {
            info.base = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(mi.lpBaseOfDll));
            info.size = static_cast<uint64_t>(mi.SizeOfImage);
            info.is_larp_dll = false;
        }
    }
    return info;
}

bool WinMemory::is_executable_address(uint64_t addr) {
    if (addr < 0x10000ull) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(addr)), &mbi, sizeof(mbi)) == 0) {
        return false;
    }
    return mbi.State == MEM_COMMIT && is_executable_protect(mbi.Protect);
}

bool WinMemory::guarded_remove_persisted_entity(uint64_t fn_addr, uint64_t guid) {
    if (guid == 0ull || !is_executable_address(fn_addr)) {
        return false;
    }

    using RemovePersistedEntityFn = void (*)(uint64_t);
    auto fn = reinterpret_cast<RemovePersistedEntityFn>(static_cast<uintptr_t>(fn_addr));

    PVOID veh = AddVectoredExceptionHandler(1u, persistence_veh_handler);
    t_guard.tid = GetCurrentThreadId();
    bool ok = false;

    if (setjmp(t_guard.env) == 0) {
        t_guard.active = true;
        fn(guid);
        t_guard.active = false;
        ok = true;
    } else {
        t_guard.active = false;
        ok = false;
    }

    if (veh != nullptr) {
        RemoveVectoredExceptionHandler(veh);
    }
    return ok;
}

bool discover_scarlett_fitness(
    WinMemory& mem,
    HeapRegion& out_heap,
    std::vector<ngc::ControllerHandle>& out_controllers)
{
    constexpr uint64_t kFastPathRvas[] = { 0x0ABCE178ull, 0x0ABCE1E8ull };
    const GameImageInfo img = WinMemory::find_game_image_info();
    if (img.base != 0) {
        for (uint64_t rva : kFastPathRvas) {
            if (img.size == 0 || rva + sizeof(uint64_t) <= img.size) {
                uint64_t heap_ptr = 0;
                if (mem.read(img.base + rva, heap_ptr) &&
                    try_heap_candidate(mem, heap_ptr, true, out_heap, out_controllers)) {
                    return true;
                }
            }
        }
    }

    uint64_t addr = 0x10000ull;
    constexpr uint64_t kMaxUserAddr = 0x00007FFFFFFFFFFFull;
    while (addr < kMaxUserAddr) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(addr)), &mbi, sizeof(mbi)) == 0) {
            break;
        }
        const uint64_t next =
            static_cast<uint64_t>(reinterpret_cast<uintptr_t>(mbi.BaseAddress)) + mbi.RegionSize;
        if (next <= addr) break;

        if (mbi.State == MEM_COMMIT &&
            mbi.Type == MEM_PRIVATE &&
            mbi.Protect == PAGE_READWRITE &&
            mbi.RegionSize >= 4ull * 1024ull * 1024ull &&
            mbi.RegionSize <= 128ull * 1024ull * 1024ull) {
            if (try_heap_candidate(
                    mem,
                    static_cast<uint64_t>(reinterpret_cast<uintptr_t>(mbi.BaseAddress)),
                    false,
                    out_heap,
                    out_controllers)) {
                return true;
            }
        }
        addr = next;
    }

    return false;
}

} // namespace cmv3

#endif // _WIN32
