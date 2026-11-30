#include "ExportThreadPool.h"
#include <algorithm>
#include <exception>
#include <mutex>
#include <thread>

namespace mex {

size_t ResolveExportThreadCount(int userMaxThreads) {
    if (userMaxThreads > 0) {
        return std::clamp(scast<size_t>(userMaxThreads), scast<size_t>(1), scast<size_t>(32));
    }
    const unsigned int hw = std::thread::hardware_concurrency();
    if (hw <= 2u) {
        return 1u;
    }
    return std::clamp(scast<size_t>(hw - 1u), scast<size_t>(2), scast<size_t>(12));
}

size_t ResolveFbxWorkerProcessCount(int userMaxThreads) {
    if (userMaxThreads == 1) {
        return 1u;
    }
    if (userMaxThreads > 1) {
        return std::clamp(scast<size_t>(userMaxThreads), scast<size_t>(2), scast<size_t>(8));
    }
    const unsigned int hw = std::thread::hardware_concurrency();
    if (hw <= 2u) {
        return 1u;
    }
    return std::clamp(scast<size_t>(hw / 2u), scast<size_t>(2), scast<size_t>(8));
}

bool ParallelForIndexed(size_t count,
                        size_t maxThreads,
                        const std::atomic<bool>* cancelFlag,
                        const std::function<void(size_t)>& fn) {
    if (count == 0 || !fn) {
        return !(cancelFlag && cancelFlag->load(std::memory_order_relaxed));
    }

    const size_t workers = (std::min)(count, (std::max)(scast<size_t>(1), maxThreads));
    if (workers <= 1) {
        for (size_t i = 0; i < count; ++i) {
            if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
                return false;
            }
            fn(i);
        }
        return !(cancelFlag && cancelFlag->load(std::memory_order_relaxed));
    }

    std::atomic<size_t> nextIdx{ 0 };
    std::mutex errMtx;
    std::exception_ptr firstEx = nullptr;

    MyArray<std::thread> pool;
    pool.reserve(workers);
    for (size_t t = 0; t < workers; ++t) {
        pool.emplace_back([&]() {
            while (true) {
                if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
                    break;
                }
                const size_t idx = nextIdx.fetch_add(1, std::memory_order_relaxed);
                if (idx >= count) {
                    break;
                }
                try {
                    fn(idx);
                } catch (...) {
                    std::lock_guard<std::mutex> lock(errMtx);
                    if (!firstEx) {
                        firstEx = std::current_exception();
                    }
                }
            }
        });
    }

    for (auto& th : pool) {
        if (th.joinable()) {
            th.join();
        }
    }

    if (firstEx) {
        std::rethrow_exception(firstEx);
    }

    return !(cancelFlag && cancelFlag->load(std::memory_order_relaxed));
}

} // namespace mex
