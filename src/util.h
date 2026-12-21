// HP2Menu - small helpers: logging, safe memory access, hooking
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdarg>

namespace util {

void LogInit(const char* path);
void Log(const char* fmt, ...);

// Exception-safe memory copy (bad pointers return false instead of crashing the game).
bool SafeCopy(void* dst, const void* src, size_t n);

template <class T> bool Read(uintptr_t addr, T& out) { return addr && SafeCopy(&out, (const void*)addr, sizeof(T)); }
template <class T> T ReadOr(uintptr_t addr, T fallback) { T v; return Read(addr, v) ? v : fallback; }
template <class T> bool Write(uintptr_t addr, const T& v) { return addr && SafeCopy((void*)addr, &v, sizeof(T)); }
inline uintptr_t Ptr(uintptr_t addr) { return ReadOr<uintptr_t>(addr, 0); }

// Replace an import of `module` (e.g. the game exe). Returns false if the import was not found.
bool PatchIAT(HMODULE module, const char* dll, const char* func, void* hook, void** original);
// Replace vtable[index]; returns the previous pointer (nullptr on failure).
void* PatchVTable(void** vtable, int index, void* hook);

double Seconds();  // monotonic time

}  // namespace util
