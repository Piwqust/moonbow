#pragma once
// A frozen window is the failure nobody reports: it leaves no crash, so no dump. A thread of its own asks
// the main window a question every 10 s (it costs the window nothing it would notice); a window that has
// not answered two in a row, 4 s each, is hung. Then hang-<time>.dmp and .txt go next to the crash reports
// (app/CrashReport.h), once per hang: the dump has every thread's stack, and the window's shows what it is
// stuck in. If the window answers again nothing more is said; if the session ends while it is hung, the
// next start says so (TakeHangNotice).

#include <windows.h>

namespace app {

// After the main window exists. MOONBOW_TEST_HANGWATCH="<interval ms>,<probe ms>" shortens the times in
// --automation runs.
void StartHangWatch(HWND window);
// Before the window goes: a window being destroyed does not answer either. Joins the thread.
void StopHangWatch();

}  // namespace app
