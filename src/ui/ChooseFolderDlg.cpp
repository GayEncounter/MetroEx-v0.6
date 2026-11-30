#include "ChooseFolderDlg.h"

//#NOTE_SK: let's use fancy Vista-style folder picker dialog instead of .NET built-in crap
#include <Windows.h>
#include <shobjidl_core.h>

namespace mex {

using GetThreadDpiCtxFn = void* (WINAPI*)();
using SetThreadDpiCtxFn = void* (WINAPI*)(void*);

ScopedThreadDpiGuard::ScopedThreadDpiGuard() {
    HMODULE hUser32 = ::GetModuleHandleW(L"user32.dll");
    if (!hUser32) {
        return;
    }
    auto getFn = rcast<GetThreadDpiCtxFn>(::GetProcAddress(hUser32, "GetThreadDpiAwarenessContext"));
    auto setFn = rcast<SetThreadDpiCtxFn>(::GetProcAddress(hUser32, "SetThreadDpiAwarenessContext"));
    if (getFn && setFn) {
        mPrevContext = getFn();
        mSetFn = rcast<void*>(setFn);
    }
}

ScopedThreadDpiGuard::~ScopedThreadDpiGuard() {
    if (mPrevContext && mSetFn) {
        auto setFn = rcast<SetThreadDpiCtxFn>(mSetFn);
        setFn(mPrevContext);
    }
}

} // namespace mex

static WideString Utf8ToWideTitle(const CharString& s) {
    if (s.empty()) {
        return WideString();
    }
    const int needed = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), scast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return WideString();
    }
    WideString out(scast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), scast<int>(s.size()), &out[0], needed);
    return out;
}

fs::path ChooseFolderDialog::ChooseFolder(const CharString& title, void* parentHwnd) {
    mex::ScopedThreadDpiGuard dpiGuard;
    fs::path result;

    IFileDialog* pfd = nullptr;
    HRESULT hr = ::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd));
    if (SUCCEEDED(hr)) {
        DWORD dwOptions = 0;
        hr = pfd->GetOptions(&dwOptions);
        if (SUCCEEDED(hr)) {
            pfd->SetOptions(dwOptions | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        }

        if (!title.empty()) {
            WideString wTitle = Utf8ToWideTitle(title);
            if (!wTitle.empty()) {
                pfd->SetTitle(wTitle.c_str());
            }
        }

        hr = pfd->Show(rcast<HWND>(parentHwnd));
        if (SUCCEEDED(hr)) {
            IShellItem* psi = nullptr;
            hr = pfd->GetResult(&psi);
            if (SUCCEEDED(hr)) {
                LPWSTR path = nullptr;
                hr = psi->GetDisplayName(SIGDN_FILESYSPATH, &path);
                if (SUCCEEDED(hr)) {
                    result = path;
                    ::CoTaskMemFree(path);
                }

                MySafeRelease(psi);
            }
        }

        MySafeRelease(pfd);
    }

    return result;
}
