#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

namespace LoggingTracker
{
    // Pin the DLL containing `address` for the lifetime of the process so that
    // UE4SS C++ mod restarts (FreeLibrary + LoadLibrary) cannot unmap code pages
    // still referenced by registered Lua C function pointers.
    inline bool PinModuleByAddress(const void* address)
    {
        HMODULE hmod = nullptr;
        return GetModuleHandleExW(
                   GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                   reinterpret_cast<LPCWSTR>(address),
                   &hmod) != 0 &&
               hmod != nullptr;
    }
} // namespace LoggingTracker
