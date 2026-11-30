#pragma once
#include "mycommon.h"

namespace mex {
// Saves and restores the Win32 thread DPI awareness context across Shell COM dialogs
// (IFileOpenDialog / SaveFileDialog) so shell extensions cannot leak a changed DPI context
// back onto the WinForms UI thread and visually shrink MainForm on 125%/150% displays.
class ScopedThreadDpiGuard {
public:
    ScopedThreadDpiGuard();
    ~ScopedThreadDpiGuard();

    ScopedThreadDpiGuard(const ScopedThreadDpiGuard&) = delete;
    ScopedThreadDpiGuard& operator=(const ScopedThreadDpiGuard&) = delete;

private:
    void* mPrevContext = nullptr;
    void* mSetFn = nullptr;
};
} // namespace mex

// Vista-style dialog
struct ChooseFolderDialog {
    static fs::path ChooseFolder(const CharString& title, void* parentHwnd = nullptr);
};
