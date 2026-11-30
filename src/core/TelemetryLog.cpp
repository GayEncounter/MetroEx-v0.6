#include "TelemetryLog.h"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <thread>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#include <dxgi.h>
#endif

namespace mex {

static int64_t NowEpochMs() {
    auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

static CharString ToLowerCopy(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

CharString TelemetryLog::FormatTimestampMs(int64_t epochMs) {
    const std::time_t secs = scast<std::time_t>(epochMs / 1000);
    const int ms = scast<int>(std::abs(epochMs % 1000));
    std::tm tmBuf = {};
#if defined(_WIN32)
    localtime_s(&tmBuf, &secs);
#else
    localtime_r(&secs, &tmBuf);
#endif
    char buf[40] = {};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03d",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec, ms);
    return CharString(buf);
}

TelemetryLog::TelemetryLog() = default;
TelemetryLog::~TelemetryLog() {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mSessionFile.is_open()) {
        mSessionFile.flush();
        mSessionFile.close();
    }
}

void TelemetryLog::Push(LogLevel level, const CharString& category, const CharString& message) {
    TelemetryLogEntry entry;
    ListenerFn cb;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        entry.id = mNextId++;
        entry.timestampMs = NowEpochMs();
        entry.level = level;
        entry.category = category;
        entry.message = message;

        mEntries.push_back(entry);
        while (mEntries.size() > kMaxEntries) {
            mEntries.pop_front();
        }

        mMetrics.totalLogCount++;
        if (level == LogLevel::Warning) {
            mMetrics.warningCount++;
        } else if (level == LogLevel::Error) {
            mMetrics.errorCount++;
            mMetrics.lastError = message;
        }

        if (mSessionFileEnabled && mSessionFile.is_open()) {
            mSessionFile << "[" << FormatTimestampMs(entry.timestampMs) << "] "
                         << "[" << entry.category << ":" << LevelToString(entry.level) << "] "
                         << entry.message << "\n";
            mSessionFile.flush();
        }

        cb = mListener;
    }

    if (cb) {
        cb(entry);
    }
}

void TelemetryLog::PushUiAction(const CharString& action, const CharString& detail) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!mUiActionLoggingEnabled) {
            return;
        }
    }
    CharString msg = action;
    if (!detail.empty()) {
        msg += " | ";
        msg += detail;
    }
    this->Push(LogLevel::Info, "ui", msg);
}

void TelemetryLog::SetUiActionLoggingEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mMutex);
    mUiActionLoggingEnabled = enabled;
}

bool TelemetryLog::IsUiActionLoggingEnabled() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mUiActionLoggingEnabled;
}

void TelemetryLog::RotateOldSessionLogs(const fs::path& logsDir, size_t maxKeepFiles) {
    if (maxKeepFiles == 0) {
        return;
    }
    std::error_code ec;
    if (!fs::exists(logsDir, ec) || !fs::is_directory(logsDir, ec)) {
        return;
    }
    MyArray<std::pair<fs::file_time_type, fs::path>> files;
    for (const auto& entry : fs::directory_iterator(logsDir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const CharString fn = ToLowerCopy(entry.path().filename().u8string());
        if (fn.rfind("session_", 0) == 0 && entry.path().extension() == ".log") {
            auto wt = entry.last_write_time(ec);
            if (!ec) {
                files.push_back({ wt, entry.path() });
            }
        }
    }
    if (files.size() <= maxKeepFiles) {
        return;
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });
    const size_t toDelete = files.size() - maxKeepFiles;
    for (size_t i = 0; i < toDelete; ++i) {
        if (files[i].second == mSessionLogPath) {
            continue;
        }
        fs::remove(files[i].second, ec);
    }
}

bool TelemetryLog::EnableSessionFileLogging(const fs::path& logsDir, bool enable, size_t maxKeepFiles) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (!enable) {
        mSessionFileEnabled = false;
        if (mSessionFile.is_open()) {
            mSessionFile.flush();
            mSessionFile.close();
        }
        return true;
    }

    if (mSessionFileEnabled && mSessionFile.is_open() && !mSessionLogPath.empty()) {
        return true;
    }

    std::error_code ec;
    fs::create_directories(logsDir, ec);
    if (ec) {
        return false;
    }

    const int64_t nowMs = NowEpochMs();
    const std::time_t secs = scast<std::time_t>(nowMs / 1000);
    const int ms = scast<int>(std::abs(nowMs % 1000));
    std::tm tmBuf = {};
#if defined(_WIN32)
    localtime_s(&tmBuf, &secs);
#else
    localtime_r(&secs, &tmBuf);
#endif
    char nameBuf[64] = {};
    std::snprintf(nameBuf, sizeof(nameBuf), "session_%04d%02d%02d_%02d%02d%02d_%03d.log",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec, ms);

    mSessionLogPath = logsDir / nameBuf;
    mSessionFile.open(mSessionLogPath, std::ofstream::out | std::ofstream::app);
    if (!mSessionFile.is_open()) {
        mSessionLogPath.clear();
        mSessionFileEnabled = false;
        return false;
    }

    mSessionFileEnabled = true;
    mSessionFile << "=== MetroEX Studio Session Audit Log (" << FormatTimestampMs(nowMs) << ") ===\n";
    for (const auto& e : mEntries) {
        mSessionFile << "[" << FormatTimestampMs(e.timestampMs) << "] "
                     << "[" << e.category << ":" << LevelToString(e.level) << "] "
                     << e.message << "\n";
    }
    mSessionFile.flush();

    this->RotateOldSessionLogs(logsDir, maxKeepFiles);
    return true;
}

bool TelemetryLog::IsSessionFileLoggingEnabled() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mSessionFileEnabled && mSessionFile.is_open();
}

fs::path TelemetryLog::GetSessionLogPath() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mSessionLogPath;
}

#if defined(_WIN32)
static CharString WideToUtf8Local(const wchar_t* ws) {
    if (!ws || !ws[0]) return CharString();
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return CharString();
    CharString out(scast<size_t>(needed - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, ws, -1, &out[0], needed, nullptr, nullptr);
    return out;
}

static CharString TrimAsciiSpaces(const CharString& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n' || s[a] == '\0')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n' || s[b - 1] == '\0')) --b;
    return s.substr(a, b - a);
}
#endif

void TelemetryLog::LogSystemEnvironment(const fs::path& appDir) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mSystemEnvLogged) {
            return;
        }
        mSystemEnvLogged = true;
    }

    // 1. Application build info
    {
        char appBuf[256] = {};
#if defined(_WIN64) || defined(__x86_64__)
        const char* arch = "x64";
#else
        const char* arch = "x86";
#endif
#if defined(_MSC_FULL_VER)
        std::snprintf(appBuf, sizeof(appBuf),
                      "App: MetroEX Studio (%s) | Built %s %s | MSVC %ld",
                      arch, __DATE__, __TIME__, scast<long>(_MSC_FULL_VER));
#else
        std::snprintf(appBuf, sizeof(appBuf),
                      "App: MetroEX Studio (%s) | Built %s %s",
                      arch, __DATE__, __TIME__);
#endif
        this->Push(LogLevel::Info, "sys", appBuf);
    }

#if defined(_WIN32)
    // 2. Operating System (accurate version via ntdll!RtlGetVersion, avoids GetVersionEx manifest lie)
    {
        using RtlGetVersionFn = LONG (WINAPI*)(PRTL_OSVERSIONINFOW);
        RTL_OSVERSIONINFOEXW osvi = {};
        osvi.dwOSVersionInfoSize = sizeof(osvi);
        bool gotVer = false;
        if (HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll")) {
            auto pRtlGetVersion = rcast<RtlGetVersionFn>(::GetProcAddress(hNtdll, "RtlGetVersion"));
            if (pRtlGetVersion && pRtlGetVersion(rcast<PRTL_OSVERSIONINFOW>(&osvi)) == 0) {
                gotVer = true;
            }
        }

        SYSTEM_INFO si = {};
        ::GetNativeSystemInfo(&si);
        const char* osArch = "unknown";
        switch (si.wProcessorArchitecture) {
            case PROCESSOR_ARCHITECTURE_AMD64: osArch = "x64"; break;
            case PROCESSOR_ARCHITECTURE_ARM64: osArch = "ARM64"; break;
            case PROCESSOR_ARCHITECTURE_INTEL: osArch = "x86"; break;
            default: break;
        }

        wchar_t localeBuf[LOCALE_NAME_MAX_LENGTH] = {};
        ::GetUserDefaultLocaleName(localeBuf, LOCALE_NAME_MAX_LENGTH);
        const CharString localeStr = WideToUtf8Local(localeBuf);
        const LANGID uiLangId = ::GetUserDefaultUILanguage();

        char osBuf[256] = {};
        if (gotVer) {
            const char* winName = "Windows";
            if (osvi.dwMajorVersion == 10 && osvi.dwBuildNumber >= 22000) winName = "Windows 11";
            else if (osvi.dwMajorVersion == 10) winName = "Windows 10";
            else if (osvi.dwMajorVersion == 6 && osvi.dwMinorVersion == 3) winName = "Windows 8.1";
            else if (osvi.dwMajorVersion == 6 && osvi.dwMinorVersion == 2) winName = "Windows 8";
            else if (osvi.dwMajorVersion == 6 && osvi.dwMinorVersion == 1) winName = "Windows 7";
            std::snprintf(osBuf, sizeof(osBuf),
                          "OS: %s (%lu.%lu.%lu) %s | Locale: %s (UILang=0x%04X)",
                          winName,
                          scast<unsigned long>(osvi.dwMajorVersion),
                          scast<unsigned long>(osvi.dwMinorVersion),
                          scast<unsigned long>(osvi.dwBuildNumber),
                          osArch,
                          localeStr.empty() ? "unknown" : localeStr.c_str(),
                          scast<unsigned>(uiLangId));
        } else {
            std::snprintf(osBuf, sizeof(osBuf),
                          "OS: Windows (%s) | Locale: %s (UILang=0x%04X)",
                          osArch,
                          localeStr.empty() ? "unknown" : localeStr.c_str(),
                          scast<unsigned>(uiLangId));
        }
        this->Push(LogLevel::Info, "sys", osBuf);
    }

    // 3. CPU brand string + physical/logical core count
    {
        CharString cpuBrand;
#if defined(_M_IX86) || defined(_M_X64)
        int regs[4] = {};
        ::__cpuid(regs, 0x80000000);
        const unsigned maxExt = scast<unsigned>(regs[0]);
        if (maxExt >= 0x80000004u) {
            char brand[49] = {};
            ::__cpuid(rcast<int*>(brand + 0),  0x80000002);
            ::__cpuid(rcast<int*>(brand + 16), 0x80000003);
            ::__cpuid(rcast<int*>(brand + 32), 0x80000004);
            brand[48] = '\0';
            cpuBrand = TrimAsciiSpaces(CharString(brand));
        }
#endif
        if (cpuBrand.empty()) {
            cpuBrand = "Unknown CPU";
        }

        const unsigned logicalCores = (std::max)(1u, scast<unsigned>(::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)));
        unsigned physicalCores = 0;
        DWORD bufLen = 0;
        ::GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bufLen);
        if (bufLen > 0) {
            MyArray<uint8_t> infoBuf(bufLen);
            if (::GetLogicalProcessorInformationEx(RelationProcessorCore,
                    rcast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(infoBuf.data()), &bufLen)) {
                size_t offset = 0;
                while (offset + sizeof(LOGICAL_PROCESSOR_RELATIONSHIP) + sizeof(DWORD) <= bufLen) {
                    auto* p = rcast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(infoBuf.data() + offset);
                    if (p->Size == 0 || offset + p->Size > bufLen) break;
                    if (p->Relationship == RelationProcessorCore) {
                        ++physicalCores;
                    }
                    offset += p->Size;
                }
            }
        }

        char cpuBuf[256] = {};
        if (physicalCores > 0) {
            std::snprintf(cpuBuf, sizeof(cpuBuf),
                          "CPU: %s | Cores: %u physical, %u logical",
                          cpuBrand.c_str(), physicalCores, logicalCores);
        } else {
            std::snprintf(cpuBuf, sizeof(cpuBuf),
                          "CPU: %s | Logical cores: %u",
                          cpuBrand.c_str(), logicalCores);
        }
        this->Push(LogLevel::Info, "sys", cpuBuf);
    }

    // 4. System Memory (RAM + PageFile)
    {
        MEMORYSTATUSEX ms = {};
        ms.dwLength = sizeof(ms);
        if (::GlobalMemoryStatusEx(&ms)) {
            const double kGb = 1024.0 * 1024.0 * 1024.0;
            char memBuf[256] = {};
            std::snprintf(memBuf, sizeof(memBuf),
                          "RAM: %.1f GB total (%.1f GB free, %lu%% used) | PageFile: %.1f GB total (%.1f GB free)",
                          scast<double>(ms.ullTotalPhys) / kGb,
                          scast<double>(ms.ullAvailPhys) / kGb,
                          scast<unsigned long>(ms.dwMemoryLoad),
                          scast<double>(ms.ullTotalPageFile) / kGb,
                          scast<double>(ms.ullAvailPageFile) / kGb);
            this->Push(LogLevel::Info, "sys", memBuf);
        }
    }

    // 5. GPUs / Video Adapters via dynamic dxgi.dll (zero hard link dependency)
    {
        using CreateDXGIFactory1Fn = HRESULT (WINAPI*)(REFIID, void**);
        HMODULE hDxgi = ::LoadLibraryW(L"dxgi.dll");
        if (hDxgi) {
            auto pCreateFactory1 = rcast<CreateDXGIFactory1Fn>(::GetProcAddress(hDxgi, "CreateDXGIFactory1"));
            IDXGIFactory1* factory = nullptr;
            if (pCreateFactory1 && SUCCEEDED(pCreateFactory1(__uuidof(IDXGIFactory1), rcast<void**>(&factory))) && factory) {
                UINT adapterIdx = 0;
                IDXGIAdapter1* adapter = nullptr;
                while (factory->EnumAdapters1(adapterIdx, &adapter) != DXGI_ERROR_NOT_FOUND) {
                    DXGI_ADAPTER_DESC1 desc = {};
                    if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                        const CharString gpuName = TrimAsciiSpaces(WideToUtf8Local(desc.Description));
                        const uint64_t vramMb = scast<uint64_t>(desc.DedicatedVideoMemory) / (1024ull * 1024ull);
                        const uint64_t sharedMb = scast<uint64_t>(desc.SharedSystemMemory) / (1024ull * 1024ull);
                        const bool isSw = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;

                        LARGE_INTEGER umdVer = {};
                        char drvBuf[64] = "n/a";
                        if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdVer))) {
                            const unsigned v1 = HIWORD(umdVer.HighPart);
                            const unsigned v2 = LOWORD(umdVer.HighPart);
                            const unsigned v3 = HIWORD(umdVer.LowPart);
                            const unsigned v4 = LOWORD(umdVer.LowPart);
                            std::snprintf(drvBuf, sizeof(drvBuf), "%u.%u.%u.%u", v1, v2, v3, v4);
                        }

                        char gpuBuf[384] = {};
                        std::snprintf(gpuBuf, sizeof(gpuBuf),
                                      "GPU [%u]: %s%s (VID=0x%04X, DID=0x%04X, Rev=0x%02X) | VRAM: %llu MB dedicated, %llu MB shared | Driver: %s",
                                      adapterIdx,
                                      gpuName.empty() ? "Unknown GPU" : gpuName.c_str(),
                                      isSw ? " [SOFTWARE]" : "",
                                      scast<unsigned>(desc.VendorId),
                                      scast<unsigned>(desc.DeviceId),
                                      scast<unsigned>(desc.Revision),
                                      scast<unsigned long long>(vramMb),
                                      scast<unsigned long long>(sharedMb),
                                      drvBuf);
                        this->Push(LogLevel::Info, "sys", gpuBuf);
                    }
                    adapter->Release();
                    adapter = nullptr;
                    ++adapterIdx;
                }
                if (adapterIdx == 0) {
                    this->Push(LogLevel::Warning, "sys", "GPU: No DXGI adapters enumerated");
                }
                factory->Release();
            } else {
                this->Push(LogLevel::Warning, "sys", "GPU: CreateDXGIFactory1 failed");
            }
            ::FreeLibrary(hDxgi);
        } else {
            this->Push(LogLevel::Warning, "sys", "GPU: dxgi.dll unavailable");
        }
    }

    // 6. Display / Monitors / System DPI
    {
        const int priW = ::GetSystemMetrics(SM_CXSCREEN);
        const int priH = ::GetSystemMetrics(SM_CYSCREEN);
        const int monitors = ::GetSystemMetrics(SM_CMONITORS);
        const int virtW = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const int virtH = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);

        UINT dpi = 96;
        using GetDpiForSystemFn = UINT (WINAPI*)();
        if (HMODULE hUser32 = ::GetModuleHandleW(L"user32.dll")) {
            auto pGetDpi = rcast<GetDpiForSystemFn>(::GetProcAddress(hUser32, "GetDpiForSystem"));
            if (pGetDpi) {
                const UINT d = pGetDpi();
                if (d >= 48 && d <= 960) dpi = d;
            }
        }
        if (dpi == 96) {
            if (HDC hdc = ::GetDC(nullptr)) {
                const int d = ::GetDeviceCaps(hdc, LOGPIXELSX);
                if (d >= 48 && d <= 960) dpi = scast<UINT>(d);
                ::ReleaseDC(nullptr, hdc);
            }
        }
        const unsigned dpiPct = scast<unsigned>((dpi * 100u + 48u) / 96u);

        char dispBuf[256] = {};
        std::snprintf(dispBuf, sizeof(dispBuf),
                      "Display: Primary %dx%d @ %u%% (%u DPI) | Monitors: %d | Virtual: %dx%d",
                      priW, priH, dpiPct, dpi, monitors, virtW, virtH);
        this->Push(LogLevel::Info, "sys", dispBuf);
    }

    // 7. Free disk space on app drive (drive root only, no personal user path)
    if (!appDir.empty()) {
        const fs::path rootDrive = appDir.root_path();
        if (!rootDrive.empty()) {
            ULARGE_INTEGER freeAvail = {}, totalBytes = {}, totalFree = {};
            if (::GetDiskFreeSpaceExW(rootDrive.c_str(), &freeAvail, &totalBytes, &totalFree)) {
                const double kGb = 1024.0 * 1024.0 * 1024.0;
                char diskBuf[192] = {};
                std::snprintf(diskBuf, sizeof(diskBuf),
                              "Storage (%s): %.1f GB free / %.1f GB total",
                              rootDrive.u8string().c_str(),
                              scast<double>(freeAvail.QuadPart) / kGb,
                              scast<double>(totalBytes.QuadPart) / kGb);
                this->Push(LogLevel::Info, "sys", diskBuf);
            }
        }
    }
#endif
}

fs::path TelemetryLog::PersistExportReport(const fs::path& logsDir,
                                           bool isError,
                                           const CharString& title,
                                           const CharString& summary,
                                           const MyArray<CharString>& details) {
    const LogLevel lvl = isError ? LogLevel::Error : LogLevel::Info;
    this->Push(lvl, "Export", title + " — " + summary);
    for (const CharString& line : details) {
        if (!line.empty()) {
            this->Push(lvl, "Export", "  " + line);
        }
    }

    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mSessionFileEnabled && mSessionFile.is_open() && !mSessionLogPath.empty()) {
            mSessionFile.flush();
            return mSessionLogPath;
        }
    }

    // Session file logging is disabled (or not initialized): guarantee disk persistence on errors
    // (and whenever a valid logsDir is supplied for an export report).
    if (logsDir.empty()) {
        return fs::path();
    }
    std::error_code ec;
    fs::create_directories(logsDir, ec);
    if (ec) {
        return fs::path();
    }

    const fs::path fallbackPath = logsDir / (isError ? "export_errors.log" : "export_reports.log");
    std::lock_guard<std::mutex> lock(mMutex);
    std::ofstream out(fallbackPath, std::ofstream::out | std::ofstream::app);
    if (!out.is_open()) {
        return fs::path();
    }
    const CharString ts = FormatTimestampMs(NowEpochMs());
    out << "[" << ts << "] [Export:" << LevelToString(lvl) << "] " << title << " — " << summary << "\n";
    for (const CharString& line : details) {
        if (!line.empty()) {
            out << "[" << ts << "] [Export:" << LevelToString(lvl) << "]   " << line << "\n";
        }
    }
    out.flush();
    return fallbackPath;
}

MyArray<TelemetryLogEntry> TelemetryLog::Query(uint64_t sinceId,
                                               int minLevel,
                                               size_t limit,
                                               const CharString& contains,
                                               const CharString& categoryFilter) const {
    MyArray<TelemetryLogEntry> result;
    const CharString needle = ToLowerCopy(contains);
    const CharString catNeedle = ToLowerCopy(categoryFilter);

    std::lock_guard<std::mutex> lock(mMutex);
    for (const auto& e : mEntries) {
        if (e.id <= sinceId) {
            continue;
        }
        if (scast<int>(e.level) < minLevel) {
            continue;
        }
        if (!catNeedle.empty() && ToLowerCopy(e.category) != catNeedle) {
            continue;
        }
        if (!needle.empty()) {
            const CharString hay = ToLowerCopy(e.message);
            if (hay.find(needle) == CharString::npos) {
                continue;
            }
        }
        result.push_back(e);
    }

    if (limit > 0 && result.size() > limit) {
        result.erase(result.begin(), result.begin() + (result.size() - limit));
    }
    return result;
}

void TelemetryLog::Clear() {
    std::lock_guard<std::mutex> lock(mMutex);
    mEntries.clear();
}

void TelemetryLog::SetListener(ListenerFn listener) {
    std::lock_guard<std::mutex> lock(mMutex);
    mListener = std::move(listener);
}

void TelemetryLog::SetStdioMode(bool enabled) {
    std::lock_guard<std::mutex> lock(mMutex);
    mStdioMode = enabled;
}

bool TelemetryLog::IsStdioMode() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mStdioMode;
}

void TelemetryLog::RecordVfxLoadMs(double ms) {
    std::lock_guard<std::mutex> lock(mMutex);
    mMetrics.lastVfxLoadMs = ms;
}

void TelemetryLog::RecordModelLoadMs(double ms) {
    std::lock_guard<std::mutex> lock(mMutex);
    mMetrics.lastModelLoadMs = ms;
}

void TelemetryLog::RecordTextureLoadMs(double ms) {
    std::lock_guard<std::mutex> lock(mMutex);
    mMetrics.lastTextureLoadMs = ms;
}

void TelemetryLog::RecordFrameMs(double ms) {
    std::lock_guard<std::mutex> lock(mMutex);
    mMetrics.lastFrameMs = ms;
    if (ms > 0.001) {
        const double instFps = 1000.0 / ms;
        mMetrics.avgFps = (mMetrics.avgFps <= 0.0) ? instFps : (mMetrics.avgFps * 0.85 + instFps * 0.15);
    }
}

void TelemetryLog::RecordMcpRequest() {
    std::lock_guard<std::mutex> lock(mMutex);
    mMetrics.mcpRequestCount++;
}

AppMetrics TelemetryLog::GetMetrics() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mMetrics;
}

const char* TelemetryLog::LevelToString(LogLevel level) {
    switch (level) {
        case LogLevel::Info:    return "Info";
        case LogLevel::Warning: return "Warning";
        case LogLevel::Error:   return "Error";
        default:                return "Unknown";
    }
}

} // namespace mex
