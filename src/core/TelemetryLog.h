#pragma once
#include "mycommon.h"
#include <deque>
#include <fstream>
#include <functional>
#include <mutex>

namespace mex {

struct TelemetryLogEntry {
    uint64_t    id;
    int64_t     timestampMs;
    LogLevel    level;
    CharString  category;
    CharString  message;
};

struct AppMetrics {
    double      lastVfxLoadMs = 0.0;
    double      lastModelLoadMs = 0.0;
    double      lastTextureLoadMs = 0.0;
    double      lastFrameMs = 0.0;
    double      avgFps = 0.0;
    uint64_t    totalLogCount = 0;
    uint64_t    warningCount = 0;
    uint64_t    errorCount = 0;
    uint64_t    mcpRequestCount = 0;
    CharString  lastError;
};

class TelemetryLog {
    IMPL_SINGLETON(TelemetryLog)

public:
    using ListenerFn = std::function<void(const TelemetryLogEntry&)>;

    static const size_t kMaxEntries = 5000;
    static const size_t kMaxSessionFiles = 20;

    TelemetryLog();
    ~TelemetryLog();

    void                        Push(LogLevel level, const CharString& category, const CharString& message);
    void                        PushUiAction(const CharString& action, const CharString& detail = "");
    MyArray<TelemetryLogEntry>  Query(uint64_t sinceId = 0,
                                      int minLevel = 0,
                                      size_t limit = 200,
                                      const CharString& contains = "",
                                      const CharString& categoryFilter = "") const;
    void                        Clear();

    void                        SetListener(ListenerFn listener);
    void                        SetStdioMode(bool enabled);
    bool                        IsStdioMode() const;

    void                        SetUiActionLoggingEnabled(bool enabled);
    bool                        IsUiActionLoggingEnabled() const;

    bool                        EnableSessionFileLogging(const fs::path& logsDir, bool enable, size_t maxKeepFiles = kMaxSessionFiles);
    bool                        IsSessionFileLoggingEnabled() const;
    fs::path                    GetSessionLogPath() const;
    void                        LogSystemEnvironment(const fs::path& appDir = fs::path());
    fs::path                    PersistExportReport(const fs::path& logsDir,
                                                    bool isError,
                                                    const CharString& title,
                                                    const CharString& summary,
                                                    const MyArray<CharString>& details);

    void                        RecordVfxLoadMs(double ms);
    void                        RecordModelLoadMs(double ms);
    void                        RecordTextureLoadMs(double ms);
    void                        RecordFrameMs(double ms);
    void                        RecordMcpRequest();
    AppMetrics                  GetMetrics() const;

    static const char*          LevelToString(LogLevel level);
    static CharString           FormatTimestampMs(int64_t epochMs);

private:
    void                        RotateOldSessionLogs(const fs::path& logsDir, size_t maxKeepFiles);

private:
    mutable std::mutex              mMutex;
    std::deque<TelemetryLogEntry>   mEntries;
    uint64_t                        mNextId = 1;
    bool                            mStdioMode = false;
    bool                            mUiActionLoggingEnabled = true;
    bool                            mSessionFileEnabled = false;
    bool                            mSystemEnvLogged = false;
    fs::path                        mSessionLogPath;
    std::ofstream                   mSessionFile;
    AppMetrics                      mMetrics;
    ListenerFn                      mListener;
};

} // namespace mex
