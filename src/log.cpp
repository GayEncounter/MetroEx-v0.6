#include "mycommon.h"
#include "core/TelemetryLog.h"
#include <Windows.h>
#include <sstream>
#include <fstream>
#include <cstdarg>
#include <cstdio>
#include <mutex>

#ifndef NDEBUG
#define LOG_OUTPUT_TO_DEBUG     1
#else
#define LOG_OUTPUT_TO_DEBUG     0
#endif

#define LOG_OUTPUT_TO_STDOUT    0
#define LOG_OUTPUT_TO_FILE      1

static const CharString sLevels[] = {
    "[Info] ",
    "[Warning] ",
    "[Error] "
};

#if LOG_OUTPUT_TO_FILE
static std::ofstream sLogFile;
#endif
static std::mutex sLogFileMutex;

void LogOpen(fs::path& folder) {
#if LOG_OUTPUT_TO_FILE
    std::lock_guard<std::mutex> lock(sLogFileMutex);
    fs::path finalPath = folder / L"log.txt";
    sLogFile.open(finalPath, std::ofstream::out | std::ofstream::trunc);
#endif
}

void LogClose() {
#if LOG_OUTPUT_TO_FILE
    std::lock_guard<std::mutex> lock(sLogFileMutex);
    if (sLogFile.good()) {
        sLogFile.flush();
        sLogFile.close();
    }
#endif
}

void LogPrint(LogLevel level, const CharString& message) {
    std::stringstream s;
    const size_t lvlIdx = scast<size_t>(level) < 3 ? scast<size_t>(level) : 0;
    s << sLevels[lvlIdx] << message << std::endl;

    CharString result = s.str();

#if LOG_OUTPUT_TO_DEBUG
    OutputDebugStringA(result.c_str());
#endif

#if LOG_OUTPUT_TO_FILE
    {
        std::lock_guard<std::mutex> lock(sLogFileMutex);
        if (sLogFile.is_open() && sLogFile.good()) {
            sLogFile << result;
            sLogFile.flush();
        }
    }
#endif

    mex::TelemetryLog::Get().Push(level, "core", message);
}

void LogPrintF(LogLevel level, const char* format, ...) {
    char str_t[4096];
    va_list args;
    va_start(args, format);
    vsnprintf(str_t, sizeof(str_t), format, args);
    va_end(args);

    LogPrint(level, str_t);
}
