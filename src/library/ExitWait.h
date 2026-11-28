#pragma once
// Waiting for a worker thread at exit, with a limit: a read stuck on a dead network share must not keep
// the closed Moonbow (and the update that waits for it) alive.
#include <windows.h>

#include <thread>

namespace library {

constexpr DWORD kExitWaitMs = 3000;

// Joins `t` if it ends within `ms`; false when it is still running (the caller detaches it, and must keep
// everything it can still touch alive).
inline bool JoinWithin(std::thread& t, DWORD ms) {
    if (!t.joinable()) return true;
    if (WaitForSingleObject(t.native_handle(), ms) != WAIT_OBJECT_0) return false;
    t.join();
    return true;
}

}  // namespace library
