#pragma once
#include "mycommon.h"
#include <atomic>
#include <functional>

namespace mex {

// Returns optimal in-process worker thread count (0 = Auto -> clamp(cores - 1, 1, 12)).
size_t ResolveExportThreadCount(int userMaxThreads);

// Returns optimal isolated FBX worker process count (0 = Auto -> clamp(cores / 2, 2, 8); 1 = disabled/in-process).
size_t ResolveFbxWorkerProcessCount(int userMaxThreads);

// Executes fn(idx) for idx in [0, count) using up to maxThreads worker threads with atomic work stealing.
// Polls cancelFlag before claiming each item. Returns false if cancelled before completion.
bool ParallelForIndexed(size_t count,
                        size_t maxThreads,
                        const std::atomic<bool>* cancelFlag,
                        const std::function<void(size_t)>& fn);

} // namespace mex
