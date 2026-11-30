#include "FbxWorkerPool.h"
#include "ExportThreadPool.h"
#include "AppSession.h"
#include "TelemetryLog.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroModel.h"
#include "metro/MetroSkeleton.h"
#include "pugixml.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

namespace mex {
namespace {

static std::atomic<uint64_t> gManifestSeq{ 1 };

static WideString Utf8ToWideLocal(const CharString& s) {
    if (s.empty()) return WideString();
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), scast<int>(s.size()), nullptr, 0);
    if (n <= 0) return WideString();
    WideString out(scast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), scast<int>(s.size()), out.data(), n);
    return out;
}

static CharString GetOutputTextureExtForOpts(const ExtractionOptions& opts) {
    if (opts.txSaveAsDds) return ".dds";
    if (opts.txSaveAsPng) return ".png";
    return ".tga";
}

static CharString SanitizeLineField(const CharString& in) {
    CharString out;
    out.reserve(in.size());
    for (char c : in) {
        if (c == '\t' || c == '\r' || c == '\n') out.push_back(' ');
        else out.push_back(c);
    }
    return out;
}

static void EmitWorkerLine(const CharString& line) {
    static std::mutex sOutMtx;
    std::lock_guard<std::mutex> lock(sOutMtx);
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

static void WriteModelExportOptionsXml(pugi::xml_node root,
                                       const ModelExportOptions& modelOpts,
                                       const size_t fbxOptions,
                                       const bool saveLods) {
    pugi::xml_node n = root.append_child("options");
    n.append_attribute("scale_mode")       = scast<uint32_t>(modelOpts.scaleMode);
    n.append_attribute("exclude_collision") = modelOpts.excludeCollision ? 1 : 0;
    n.append_attribute("relative_tex")     = modelOpts.relativeTexturePaths ? 1 : 0;
    n.append_attribute("export_locators")  = modelOpts.exportLocatorsAndAux ? 1 : 0;
    n.append_attribute("export_uv1_vao")   = modelOpts.exportUv1AndVao ? 1 : 0;
    n.append_attribute("apply_base_face")  = modelOpts.applyBaseFacePose ? 1 : 0;
    n.append_attribute("tex_ext")          = modelOpts.textureExtension.c_str();
    n.append_attribute("bump_mode")        = scast<uint32_t>(modelOpts.bumpExportMode);
    n.append_attribute("pbr_r")            = modelOpts.pbrExportRoughness ? 1 : 0;
    n.append_attribute("pbr_s")            = modelOpts.pbrExportSpecular ? 1 : 0;
    n.append_attribute("pbr_h")            = modelOpts.pbrExportHeight ? 1 : 0;
    n.append_attribute("link_surface")     = modelOpts.linkSurfaceSetMaps ? 1 : 0;
    n.append_attribute("link_helpers")     = modelOpts.linkSynthesizedHelperMaps ? 1 : 0;
    n.append_attribute("save_lods")        = saveLods ? 1 : 0;
    n.append_attribute("fbx_options")      = scast<unsigned long long>(fbxOptions);

    if (modelOpts.animLayers) {
        const AnimLayerExportConfig& al = *modelOpts.animLayers;
        pugi::xml_node an = root.append_child("anim_layers");
        an.append_attribute("partition")     = scast<uint32_t>(al.partitionMode);
        an.append_attribute("explicit_part") = al.explicitPartitionIdx;
        an.append_attribute("root_motion")   = scast<uint32_t>(al.rootMotionMode);
        an.append_attribute("eval_driven")   = al.evalDrivenBones ? 1 : 0;
        an.append_attribute("chunk34")       = al.applyChunk34Subst ? 1 : 0;
        an.append_attribute("base_face")     = al.applyBaseFacePose ? 1 : 0;
        an.append_attribute("face_delta")    = al.applyFaceDelta ? 1 : 0;
        an.append_attribute("hud_delta")     = al.hudDeltaAutoBase ? 1 : 0;
        an.append_attribute("weapon_aux")    = al.applyWeaponAuxOverlay ? 1 : 0;
        an.append_attribute("sample_fps")    = al.sampleFps;
        an.append_attribute("enable_fx")     = al.enableFaceFX ? 1 : 0;
        an.append_attribute("fx_actor")      = al.faceFxActorVfsPath.c_str();
        an.append_attribute("fx_idx")        = al.faceFxAnimIdx;
        an.append_attribute("fx_name")       = al.faceFxAnimName.c_str();
        an.append_attribute("fx_group")      = al.faceFxGroupName.c_str();
        an.append_attribute("fx_lang")       = al.faceFxLang.c_str();
        an.append_attribute("fx_weight")     = al.faceFxWeight;
        an.append_attribute("fx_standalone") = al.faceFxStandalone ? 1 : 0;
        an.append_attribute("fx_loop")       = al.faceFxLoopBodyToSpeech ? 1 : 0;
        an.append_attribute("fx_include_head") = al.faceFxIncludeHeadBone ? 1 : 0;
    }

    if (modelOpts.textureVariantOverrides && !modelOpts.textureVariantOverrides->empty()) {
        pugi::xml_node tv = root.append_child("tex_variants");
        for (const auto& kv : *modelOpts.textureVariantOverrides) {
            pugi::xml_node v = tv.append_child("v");
            v.append_attribute("raw")      = kv.first.c_str();
            v.append_attribute("override") = kv.second.c_str();
        }
    }
}

static void ReadModelExportOptionsXml(pugi::xml_node root,
                                      ModelExportOptions& modelOpts,
                                      AnimLayerExportConfig& outAnimLayers,
                                      MyDict<CharString, CharString>& outTexVariants,
                                      size_t& outFbxOptions,
                                      bool& outSaveLods) {
    pugi::xml_node n = root.child("options");
    if (n) {
        modelOpts.scaleMode                 = scast<ModelScaleMode>(n.attribute("scale_mode").as_uint(0));
        modelOpts.excludeCollision          = n.attribute("exclude_collision").as_int(1) != 0;
        modelOpts.relativeTexturePaths      = n.attribute("relative_tex").as_int(1) != 0;
        modelOpts.exportLocatorsAndAux      = n.attribute("export_locators").as_int(1) != 0;
        modelOpts.exportUv1AndVao           = n.attribute("export_uv1_vao").as_int(1) != 0;
        modelOpts.applyBaseFacePose         = n.attribute("apply_base_face").as_int(1) != 0;
        modelOpts.textureExtension          = n.attribute("tex_ext").as_string(".png");
        modelOpts.bumpExportMode            = scast<BumpExportMode>(n.attribute("bump_mode").as_uint(2));
        modelOpts.pbrExportRoughness        = n.attribute("pbr_r").as_int(1) != 0;
        modelOpts.pbrExportSpecular         = n.attribute("pbr_s").as_int(1) != 0;
        modelOpts.pbrExportHeight           = n.attribute("pbr_h").as_int(1) != 0;
        modelOpts.linkSurfaceSetMaps        = n.attribute("link_surface").as_int(1) != 0;
        modelOpts.linkSynthesizedHelperMaps = n.attribute("link_helpers").as_int(1) != 0;
        outSaveLods                         = n.attribute("save_lods").as_int(0) != 0;
        outFbxOptions                       = scast<size_t>(n.attribute("fbx_options").as_ullong(
                                                  MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation));
    }

    pugi::xml_node an = root.child("anim_layers");
    if (an) {
        outAnimLayers.partitionMode          = scast<AnimPartitionMode>(an.attribute("partition").as_uint(0));
        outAnimLayers.explicitPartitionIdx   = an.attribute("explicit_part").as_int(-1);
        outAnimLayers.rootMotionMode         = scast<RootMotionMode>(an.attribute("root_motion").as_uint(0));
        outAnimLayers.evalDrivenBones        = an.attribute("eval_driven").as_int(1) != 0;
        outAnimLayers.applyChunk34Subst      = an.attribute("chunk34").as_int(1) != 0;
        outAnimLayers.applyBaseFacePose      = an.attribute("base_face").as_int(1) != 0;
        outAnimLayers.applyFaceDelta         = an.attribute("face_delta").as_int(0) != 0;
        outAnimLayers.hudDeltaAutoBase       = an.attribute("hud_delta").as_int(1) != 0;
        outAnimLayers.applyWeaponAuxOverlay  = an.attribute("weapon_aux").as_int(1) != 0;
        outAnimLayers.sampleFps              = an.attribute("sample_fps").as_double(30.0);
        outAnimLayers.enableFaceFX           = an.attribute("enable_fx").as_int(0) != 0;
        outAnimLayers.faceFxActorVfsPath     = an.attribute("fx_actor").as_string("");
        outAnimLayers.faceFxAnimIdx          = an.attribute("fx_idx").as_int(-1);
        outAnimLayers.faceFxAnimName         = an.attribute("fx_name").as_string("");
        outAnimLayers.faceFxGroupName        = an.attribute("fx_group").as_string("");
        outAnimLayers.faceFxLang             = an.attribute("fx_lang").as_string("");
        outAnimLayers.faceFxWeight           = an.attribute("fx_weight").as_float(1.0f);
        outAnimLayers.faceFxStandalone       = an.attribute("fx_standalone").as_int(0) != 0;
        outAnimLayers.faceFxLoopBodyToSpeech = an.attribute("fx_loop").as_int(1) != 0;
        outAnimLayers.faceFxIncludeHeadBone  = an.attribute("fx_include_head").as_int(0) != 0;
        modelOpts.animLayers                 = &outAnimLayers;
    }

    pugi::xml_node tv = root.child("tex_variants");
    if (tv) {
        for (pugi::xml_node v : tv.children("v")) {
            const CharString rk = v.attribute("raw").as_string("");
            const CharString ov = v.attribute("override").as_string("");
            if (!rk.empty() && !ov.empty()) {
                outTexVariants[rk] = ov;
            }
        }
        if (!outTexVariants.empty()) {
            modelOpts.textureVariantOverrides = &outTexVariants;
        }
    }
}

static void WriteSessionXml(pugi::xml_node root) {
    const AppSession& sess = AppSession::Get();
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    pugi::xml_node sn = root.append_child("session");
    sn.append_attribute("source")        = sess.GetSourcePath().u8string().c_str();
    sn.append_attribute("single_vfx")    = sess.IsSingleVFX() ? 1 : 0;
    sn.append_attribute("patch_dir")     = mfs.GetPatchOverlayRoot().u8string().c_str();
    sn.append_attribute("patch_enabled") = mfs.IsPatchOverlayEnabled() ? 1 : 0;
}

struct SpawnedWorker {
    HANDLE      hProcess = nullptr;
    HANDLE      hStdinWrite = nullptr;
    HANDLE      hStdoutRead = nullptr;
    fs::path    manifestPath;
    std::thread readerThread;
    bool        spawned = false;

    void CloseStdin() {
        if (hStdinWrite) {
            ::CloseHandle(hStdinWrite);
            hStdinWrite = nullptr;
        }
    }

    void CloseHandles() {
        CloseStdin();
        if (hStdoutRead) {
            ::CloseHandle(hStdoutRead);
            hStdoutRead = nullptr;
        }
        if (hProcess) {
            ::CloseHandle(hProcess);
            hProcess = nullptr;
        }
    }
};

struct JobObjectGuard {
    HANDLE hJob = nullptr;
    JobObjectGuard() {
        hJob = ::CreateJobObjectW(nullptr, nullptr);
        if (hJob) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli = {};
            jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            ::SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
        }
    }
    ~JobObjectGuard() {
        if (hJob) {
            ::CloseHandle(hJob);
            hJob = nullptr;
        }
    }
    void TerminateAll() {
        if (hJob) {
            ::TerminateJobObject(hJob, 1);
        }
    }
};

static bool SpawnSingleWorkerProcess(const fs::path& exePath,
                                     const fs::path& manifestPath,
                                     HANDLE hJob,
                                     SpawnedWorker& outWorker) {
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hStdinRead = nullptr, hStdinWrite = nullptr;
    HANDLE hStdoutRead = nullptr, hStdoutWrite = nullptr;
    if (!::CreatePipe(&hStdinRead, &hStdinWrite, &sa, 0)) {
        return false;
    }
    ::SetHandleInformation(hStdinWrite, HANDLE_FLAG_INHERIT, 0);

    if (!::CreatePipe(&hStdoutRead, &hStdoutWrite, &sa, 0)) {
        ::CloseHandle(hStdinRead);
        ::CloseHandle(hStdinWrite);
        return false;
    }
    ::SetHandleInformation(hStdoutRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = hStdinRead;
    si.hStdOutput = hStdoutWrite;
    si.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);

    WideString cmd = L"\"" + exePath.wstring() + L"\" --export-worker --job \"" + manifestPath.wstring() + L"\"";
    MyArray<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    PROCESS_INFORMATION pi = {};
    const DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED;
    const BOOL created = ::CreateProcessW(
        exePath.c_str(),
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        flags,
        nullptr,
        exePath.parent_path().c_str(),
        &si,
        &pi);

    ::CloseHandle(hStdinRead);
    ::CloseHandle(hStdoutWrite);

    if (!created) {
        ::CloseHandle(hStdinWrite);
        ::CloseHandle(hStdoutRead);
        return false;
    }

    if (hJob) {
        ::AssignProcessToJobObject(hJob, pi.hProcess);
    }
    ::ResumeThread(pi.hThread);
    ::CloseHandle(pi.hThread);

    outWorker.hProcess = pi.hProcess;
    outWorker.hStdinWrite = hStdinWrite;
    outWorker.hStdoutRead = hStdoutRead;
    outWorker.manifestPath = manifestPath;
    outWorker.spawned = true;
    return true;
}

static bool ExecuteWorkerShards(const fs::path& exePath,
                                const MyArray<fs::path>& manifestPaths,
                                const size_t totalTasks,
                                const CharString& logTag,
                                const std::atomic<bool>* cancelFlag,
                                const FbxWorkerProgressFn& onProgress,
                                FbxWorkerBatchResult& outRes,
                                const int cancelGraceMs = 2000,
                                const bool forwardInnerProgressOnly = false) {
    JobObjectGuard jobObj;
    const size_t W = manifestPaths.size();
    MyArray<std::unique_ptr<SpawnedWorker>> workers;
    workers.reserve(W);

    bool allSpawned = true;
    for (size_t wi = 0; wi < W; ++wi) {
        auto w = std::make_unique<SpawnedWorker>();
        if (!SpawnSingleWorkerProcess(exePath, manifestPaths[wi], jobObj.hJob, *w)) {
            allSpawned = false;
            break;
        }
        workers.push_back(std::move(w));
    }

    if (!allSpawned) {
        for (auto& w : workers) {
            w->CloseStdin();
        }
        jobObj.TerminateAll();
        for (auto& w : workers) {
            if (w->hProcess) {
                ::WaitForSingleObject(w->hProcess, 1500);
            }
            w->CloseHandles();
        }
        return false;
    }

    outRes.usedOutOfProcessWorkers = true;
    outRes.workerProcessCount = workers.size();

    std::mutex aggMtx;
    std::atomic<size_t> doneCount{ 0 };
    std::atomic<bool> cancelSent{ false };
    auto lastLogTime = std::chrono::steady_clock::now();
    const size_t logStride = (totalTasks <= 20) ? 1u
                           : ((totalTasks <= 150) ? 10u
                           : ((totalTasks <= 600) ? 25u : 50u));

    // Reader thread per worker streams live progress from stdout pipe
    for (size_t wi = 0; wi < workers.size(); ++wi) {
        SpawnedWorker* wp = workers[wi].get();
        wp->readerThread = std::thread([&, wp]() {
            char buf[4096];
            CharString pending;
            DWORD bytesRead = 0;
            while (wp->hStdoutRead && ::ReadFile(wp->hStdoutRead, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
                pending.append(buf, bytesRead);
                size_t nlPos = 0;
                while ((nlPos = pending.find('\n')) != CharString::npos) {
                    CharString line = pending.substr(0, nlPos);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    pending.erase(0, nlPos + 1);
                    if (line.empty()) continue;

                    // Parse tab-separated protocol:
                    //   PROG\t<done>\t<total>\t<detail>\t<logTag>\t<logMsg>
                    //   OK\t<path>\t<detail> | ERR\t<msg> | CANCELLED | DONE\t...
                    if (line.rfind("PROG\t", 0) == 0) {
                        if (onProgress && !cancelSent.load(std::memory_order_relaxed)) {
                            const size_t p1 = 5;
                            const size_t t1 = line.find('\t', p1);
                            const size_t t2 = (t1 != CharString::npos) ? line.find('\t', t1 + 1) : CharString::npos;
                            const size_t t3 = (t2 != CharString::npos) ? line.find('\t', t2 + 1) : CharString::npos;
                            const size_t t4 = (t3 != CharString::npos) ? line.find('\t', t3 + 1) : CharString::npos;
                            if (t1 != CharString::npos && t2 != CharString::npos) {
                                size_t pDone = 0;
                                size_t pTotal = 1;
                                try {
                                    pDone = scast<size_t>(std::stoull(line.substr(p1, t1 - p1)));
                                    pTotal = scast<size_t>(std::stoull(line.substr(t1 + 1, t2 - t1 - 1)));
                                } catch (...) {}
                                const CharString pDetail = (t3 != CharString::npos) ? line.substr(t2 + 1, t3 - t2 - 1) : line.substr(t2 + 1);
                                const CharString pTag    = (t3 != CharString::npos && t4 != CharString::npos) ? line.substr(t3 + 1, t4 - t3 - 1) : CharString();
                                const CharString pMsg    = (t4 != CharString::npos) ? line.substr(t4 + 1) : CharString();
                                std::lock_guard<std::mutex> lock(aggMtx);
                                onProgress(pDone, pTotal, pDetail, pTag, pMsg);
                            }
                        }
                    } else if (line.rfind("OK\t", 0) == 0) {
                        const size_t t2 = line.find('\t', 3);
                        const CharString pathStr = (t2 != CharString::npos) ? line.substr(3, t2 - 3) : line.substr(3);
                        const CharString detail = (t2 != CharString::npos) ? line.substr(t2 + 1) : fs::u8path(pathStr).filename().u8string();
                        const size_t curDone = doneCount.fetch_add(1, std::memory_order_relaxed) + 1;

                        std::lock_guard<std::mutex> lock(aggMtx);
                        if (!pathStr.empty()) {
                            outRes.writtenFiles.push_back(fs::u8path(pathStr));
                        }
                        if (onProgress && !forwardInnerProgressOnly) {
                            const auto nowT = std::chrono::steady_clock::now();
                            const bool emitLog = (curDone == 1 || curDone == totalTasks ||
                                                  (curDone % logStride == 0) ||
                                                  std::chrono::duration_cast<std::chrono::milliseconds>(nowT - lastLogTime).count() >= 1200);
                            CharString lTag, lMsg;
                            if (emitLog) {
                                lastLogTime = nowT;
                                lTag = logTag;
                                lMsg = "[" + std::to_string(curDone) + "/" + std::to_string(totalTasks) + "] " + detail;
                            }
                            const CharString itemLabel = (logTag == "ANIM")
                                ? ("Аним " + std::to_string(curDone) + "/" + std::to_string(totalTasks) + ": " + detail)
                                : (detail);
                            onProgress(curDone, totalTasks, itemLabel, lTag, lMsg);
                        }
                    } else if (line.rfind("SKIP\t", 0) == 0) {
                        const CharString skipMsg = line.substr(5);
                        const size_t curDone = doneCount.fetch_add(1, std::memory_order_relaxed) + 1;
                        std::lock_guard<std::mutex> lock(aggMtx);
                        outRes.skippedItems.push_back(skipMsg);
                        if (onProgress) {
                            onProgress(curDone, totalTasks, skipMsg, "SKIP", skipMsg);
                        }
                    } else if (line.rfind("ERR\t", 0) == 0) {
                        const CharString errMsg = line.substr(4);
                        const size_t curDone = doneCount.fetch_add(1, std::memory_order_relaxed) + 1;
                        std::lock_guard<std::mutex> lock(aggMtx);
                        outRes.errors.push_back(errMsg);
                        if (onProgress) {
                            onProgress(curDone, totalTasks, errMsg, "ERR", errMsg);
                        }
                    } else if (line == "CANCELLED") {
                        std::lock_guard<std::mutex> lock(aggMtx);
                        outRes.cancelled = true;
                    }
                }
            }
        });
    }

    // Monitor cooperative cancellation while workers execute
    MyArray<HANDLE> procHandles;
    procHandles.reserve(workers.size());
    for (auto& w : workers) {
        procHandles.push_back(w->hProcess);
    }

    auto cancelStartTime = std::chrono::steady_clock::now();
    while (!procHandles.empty()) {
        if (!cancelSent.load(std::memory_order_relaxed) &&
            cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
            cancelSent.store(true, std::memory_order_relaxed);
            cancelStartTime = std::chrono::steady_clock::now();
            outRes.cancelled = true;
            for (auto& w : workers) {
                w->CloseStdin(); // Immediate <1ms EOF signal to every worker's cancel watcher thread
            }
        }

        const DWORD waitRes = ::WaitForMultipleObjects(
            scast<DWORD>(procHandles.size()), procHandles.data(), TRUE, 50);
        if (waitRes == WAIT_OBJECT_0 || waitRes == WAIT_FAILED) {
            break;
        }

        if (cancelSent.load(std::memory_order_relaxed)) {
            const auto msSinceCancel = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - cancelStartTime).count();
            if (msSinceCancel >= cancelGraceMs) {
                // Hard safety net: guarantee instant stop and zero hung worker processes
                jobObj.TerminateAll();
                ::WaitForMultipleObjects(scast<DWORD>(procHandles.size()), procHandles.data(), TRUE, 1000);
                break;
            }
        }
    }

    // Close stdin & join all stdout reader threads cleanly
    for (auto& w : workers) {
        w->CloseStdin();
        if (w->readerThread.joinable()) {
            w->readerThread.join();
        }
        DWORD exitCode = 0;
        if (w->hProcess && ::GetExitCodeProcess(w->hProcess, &exitCode)) {
            if (exitCode != 0 && !outRes.cancelled && !(cancelFlag && cancelFlag->load(std::memory_order_relaxed))) {
                std::lock_guard<std::mutex> lock(aggMtx);
                if (outRes.errors.empty()) {
                    outRes.errors.push_back("FBX worker process exited unexpectedly (code " + std::to_string(exitCode) + ")");
                }
            }
        }
        w->CloseHandles();
    }

    if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
        outRes.cancelled = true;
    }
    outRes.ok = !outRes.cancelled && outRes.errors.empty();
    return true;
}

static FbxWorkerBatchResult RunInProcessFbxAnimBatch(MetroModel* model,
                                                     const MyArray<FbxAnimClipTask>& tasks,
                                                     const size_t fbxOptions,
                                                     const ModelExportOptions& baseModelOpts,
                                                     const ExtractionOptions& opts,
                                                     const FbxWorkerProgressFn& onProgress) {
    FbxWorkerBatchResult res;
    if (!model || tasks.empty()) {
        res.ok = true;
        return res;
    }

    const fs::path texFolder = tasks.front().outPath.parent_path();
    ModelExportOptions sessionOpts = baseModelOpts;
    AnimLayerExportConfig baseLayerCopy = baseModelOpts.animLayers ? *baseModelOpts.animLayers : AnimLayerExportConfig{};
    // If every task forces applyBaseFaceOverride == 0 (pure neutral shared skeleton library),
    // initialize the reusable skeleton session directly in clean bind pose.
    bool allForceNoBaseFace = !tasks.empty();
    for (const FbxAnimClipTask& tk : tasks) {
        if (tk.applyBaseFaceOverride != 0) {
            allForceNoBaseFace = false;
            break;
        }
    }
    if (allForceNoBaseFace) {
        sessionOpts.applyBaseFacePose = false;
        baseLayerCopy.applyBaseFacePose = false;
        sessionOpts.animLayers = &baseLayerCopy;
    }
    bool innerCancelled = false;
    sessionOpts.cancelFlag = opts.cancelFlag;
    sessionOpts.outCancelled = &innerCancelled;
    sessionOpts.progressCb = nullptr;

    FbxSkeletonAnimBatchSession session;
    if (!session.Initialize(model, fbxOptions, sessionOpts, texFolder)) {
        if (innerCancelled || (opts.cancelFlag && opts.cancelFlag->load(std::memory_order_relaxed))) {
            res.cancelled = true;
            return res;
        }
        res.errors.push_back("Failed to initialize reusable FBX skeleton session");
        return res;
    }

    const size_t total = tasks.size();
    const size_t logStride = (total <= 20) ? 1u
                           : ((total <= 150) ? 10u
                           : ((total <= 600) ? 25u : 50u));
    auto lastLogTime = std::chrono::steady_clock::now();

    for (size_t i = 0; i < total; ++i) {
        if (opts.cancelFlag && opts.cancelFlag->load(std::memory_order_relaxed)) {
            res.cancelled = true;
            return res;
        }
        const FbxAnimClipTask& t = tasks[i];
        const CharString clipFileName = t.displayName.empty() ? t.outPath.filename().u8string() : t.displayName;
        if (onProgress) {
            onProgress(i, total, "Аним " + std::to_string(i + 1) + "/" + std::to_string(total) + ": " + clipFileName,
                       CharString(), CharString());
        }

        ModelExportOptions clipOpts = sessionOpts;
        AnimLayerExportConfig clipLayerCfg = baseLayerCopy;
        bool hasOverride = false;
        if (t.faceFxAnimIdx >= 0) {
            clipLayerCfg.enableFaceFX = true;
            clipLayerCfg.faceFxAnimIdx = t.faceFxAnimIdx;
            hasOverride = true;
        }
        if (t.partitionModeOverride >= 0) {
            clipLayerCfg.partitionMode = scast<AnimPartitionMode>(t.partitionModeOverride);
            hasOverride = true;
        }
        if (t.applyBaseFaceOverride >= 0) {
            clipLayerCfg.applyBaseFacePose = (t.applyBaseFaceOverride != 0);
            clipOpts.applyBaseFacePose = (t.applyBaseFaceOverride != 0);
            hasOverride = true;
        }
        if (hasOverride) {
            clipOpts.animLayers = &clipLayerCfg;
        }

        if (t.outPath.has_parent_path()) {
            std::error_code dirEc;
            fs::create_directories(t.outPath.parent_path(), dirEc);
        }

        innerCancelled = false;
        if (session.ExportClip(t.outPath, t.motionIdx, clipOpts)) {
            res.writtenFiles.push_back(t.outPath);
        } else if (innerCancelled || (opts.cancelFlag && opts.cancelFlag->load(std::memory_order_relaxed))) {
            res.cancelled = true;
            return res;
        } else {
            res.errors.push_back("Failed to export animation FBX: " + clipFileName);
        }

        const auto nowT = std::chrono::steady_clock::now();
        const bool emitLog = (i == 0 || i + 1 == total || ((i + 1) % logStride == 0) ||
                              std::chrono::duration_cast<std::chrono::milliseconds>(nowT - lastLogTime).count() >= 1200);
        if (onProgress && emitLog) {
            lastLogTime = nowT;
            onProgress(i + 1, total,
                       "Аним " + std::to_string(i + 1) + "/" + std::to_string(total) + ": " + clipFileName,
                       "ANIM",
                       "[" + std::to_string(i + 1) + "/" + std::to_string(total) + "] " + clipFileName);
        }
    }

    res.ok = !res.cancelled && res.errors.empty();
    return res;
}

} // namespace

fs::path ResolveWorkerExecutablePath() {
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD len = ::GetModuleFileNameW(nullptr, buf, scast<DWORD>(std::size(buf)));
    if (len == 0 || len >= std::size(buf)) {
        return fs::path();
    }
    const fs::path curExe(buf);
    std::error_code ec;
    WideString fnLower = curExe.filename().wstring();
    for (wchar_t& c : fnLower) {
        c = scast<wchar_t>(::towlower(c));
    }
    if (fnLower == L"metroex.exe") {
        return curExe;
    }
    const fs::path sibling = curExe.parent_path() / L"MetroEX.exe";
    if (fs::exists(sibling, ec)) {
        return sibling;
    }
    return fs::path();
}

FbxWorkerBatchResult RunParallelFbxAnimBatch(MetroModel* model,
                                             const CharString& modelVfsPath,
                                             const MyArray<FbxAnimClipTask>& tasks,
                                             const size_t fbxOptions,
                                             const ModelExportOptions& baseModelOpts,
                                             const ExtractionOptions& opts,
                                             const FbxWorkerProgressFn& onProgress) {
    FbxWorkerBatchResult res;
    if (tasks.empty()) {
        res.ok = true;
        return res;
    }

    const size_t maxWorkers = ResolveFbxWorkerProcessCount(opts.exportMaxThreads);
    const fs::path workerExe = ResolveWorkerExecutablePath();
    const bool canSpawn = (tasks.size() >= kFbxAnimWorkerMinClips) &&
                          (maxWorkers >= 2) &&
                          !modelVfsPath.empty() &&
                          !workerExe.empty() &&
                          AppSession::Get().IsLoaded();

    if (!canSpawn) {
        return RunInProcessFbxAnimBatch(model, tasks, fbxOptions, baseModelOpts, opts, onProgress);
    }

    const size_t numWorkers = (std::min)(maxWorkers, (std::max)(scast<size_t>(2), tasks.size() / 8u));
    const fs::path tempDir = fs::temp_directory_path();
    const DWORD pid = ::GetCurrentProcessId();
    const uint64_t seq = gManifestSeq.fetch_add(1, std::memory_order_relaxed);
    const fs::path texFolder = tasks.front().outPath.parent_path();

    MyArray<fs::path> manifestPaths;
    manifestPaths.reserve(numWorkers);

    // RAII cleanup of temporary XML manifests
    struct ManifestCleaner {
        MyArray<fs::path>& paths;
        ~ManifestCleaner() {
            std::error_code ec;
            for (const auto& p : paths) {
                fs::remove(p, ec);
            }
        }
    } cleaner{ manifestPaths };

    // If every task forces applyBaseFaceOverride == 0, propagate that into worker base options
    // so each worker builds its reusable skeleton session in pure neutral bind pose.
    ModelExportOptions workerBaseOpts = baseModelOpts;
    AnimLayerExportConfig workerBaseLayers = baseModelOpts.animLayers ? *baseModelOpts.animLayers : AnimLayerExportConfig{};
    bool allForceNoBaseFace = !tasks.empty();
    for (const FbxAnimClipTask& tk : tasks) {
        if (tk.applyBaseFaceOverride != 0) {
            allForceNoBaseFace = false;
            break;
        }
    }
    if (allForceNoBaseFace) {
        workerBaseOpts.applyBaseFacePose = false;
        workerBaseLayers.applyBaseFacePose = false;
        workerBaseOpts.animLayers = &workerBaseLayers;
    }

    // Round-robin sharding balances long & short clips evenly across all worker processes
    for (size_t wi = 0; wi < numWorkers; ++wi) {
        pugi::xml_document doc;
        pugi::xml_node root = doc.append_child("worker_job");
        root.append_attribute("mode") = "anim_batch";
        WriteSessionXml(root);
        WriteModelExportOptionsXml(root, workerBaseOpts, fbxOptions, false);

        pugi::xml_node mn = root.append_child("model");
        mn.append_attribute("vfs_path")   = modelVfsPath.c_str();
        mn.append_attribute("tex_folder") = texFolder.u8string().c_str();
        if (baseModelOpts.sharedOpaqueAlphaTexKeys && !baseModelOpts.sharedOpaqueAlphaTexKeys->empty()) {
            for (const CharString& sk : *baseModelOpts.sharedOpaqueAlphaTexKeys) {
                mn.append_child("shared_key").append_attribute("k") = sk.c_str();
            }
        }

        pugi::xml_node tn = root.append_child("tasks");
        size_t shardCount = 0;
        for (size_t idx = wi; idx < tasks.size(); idx += numWorkers) {
            const FbxAnimClipTask& t = tasks[idx];
            pugi::xml_node cn = tn.append_child("clip");
            cn.append_attribute("motion_idx") = scast<unsigned long long>(t.motionIdx);
            if (t.faceFxAnimIdx >= 0) {
                cn.append_attribute("fx_idx") = t.faceFxAnimIdx;
            }
            if (t.partitionModeOverride >= 0) {
                cn.append_attribute("part_override") = t.partitionModeOverride;
            }
            if (t.applyBaseFaceOverride >= 0) {
                cn.append_attribute("base_face_override") = t.applyBaseFaceOverride;
            }
            cn.append_attribute("out")        = t.outPath.u8string().c_str();
            cn.append_attribute("name")       = (t.displayName.empty() ? t.outPath.filename().u8string() : t.displayName).c_str();
            ++shardCount;
        }
        if (shardCount == 0) continue;

        const fs::path mp = tempDir / (L"metroex_anim_worker_" + std::to_wstring(pid) + L"_" +
                                       std::to_wstring(seq) + L"_" + std::to_wstring(wi) + L".xml");
        if (!doc.save_file(mp.c_str(), "  ", pugi::format_default, pugi::encoding_utf8)) {
            return RunInProcessFbxAnimBatch(model, tasks, fbxOptions, baseModelOpts, opts, onProgress);
        }
        manifestPaths.push_back(mp);
    }

    if (onProgress) {
        onProgress(0, tasks.size(),
                   "Запуск " + std::to_string(manifestPaths.size()) + " FBX-воркеров (" + std::to_string(tasks.size()) + " клип.)...",
                   "ANIM",
                   "Параллельный экспорт: " + std::to_string(tasks.size()) + " клип(ов) в " +
                   std::to_string(manifestPaths.size()) + " изолированных FBX-воркерах");
    }

    if (!ExecuteWorkerShards(workerExe, manifestPaths, tasks.size(), "ANIM", opts.cancelFlag, onProgress, res)) {
        // Graceful fallback if worker spawn failed
        return RunInProcessFbxAnimBatch(model, tasks, fbxOptions, baseModelOpts, opts, onProgress);
    }

    return res;
}

FbxWorkerBatchResult RunParallelFbxModelBatch(const MyArray<FbxModelExportTask>& tasks,
                                              const ExtractionOptions& opts,
                                              const FbxWorkerProgressFn& onProgress) {
    FbxWorkerBatchResult res;
    if (tasks.empty()) {
        res.ok = true;
        return res;
    }

    const size_t maxWorkers = ResolveFbxWorkerProcessCount(opts.exportMaxThreads);
    const fs::path workerExe = ResolveWorkerExecutablePath();
    const bool canSpawn = (tasks.size() >= kFbxModelWorkerMinModels) &&
                          (maxWorkers >= 2) &&
                          !workerExe.empty() &&
                          AppSession::Get().IsLoaded();
    if (!canSpawn) {
        res.usedOutOfProcessWorkers = false;
        return res;
    }

    const size_t numWorkers = (std::min)(maxWorkers, (std::max)(scast<size_t>(2), tasks.size() / 2u));
    const fs::path tempDir = fs::temp_directory_path();
    const DWORD pid = ::GetCurrentProcessId();
    const uint64_t seq = gManifestSeq.fetch_add(1, std::memory_order_relaxed);

    ModelExportOptions baseModelOpts;
    baseModelOpts.excludeCollision          = opts.mdlExcludeCollision;
    baseModelOpts.scaleMode                 = opts.mdlScaleMode;
    baseModelOpts.relativeTexturePaths      = opts.mdlRelativeTexPaths;
    baseModelOpts.exportLocatorsAndAux      = opts.mdlExportLocators;
    baseModelOpts.exportUv1AndVao           = opts.mdlExportUv1AndVao;
    baseModelOpts.applyBaseFacePose         = opts.mdlApplyBaseFacePose;
    baseModelOpts.textureExtension          = GetOutputTextureExtForOpts(opts);
    baseModelOpts.bumpExportMode            = opts.txBumpMode;
    baseModelOpts.pbrExportRoughness        = opts.txPbrRoughness;
    baseModelOpts.pbrExportSpecular         = opts.txPbrSpecular;
    baseModelOpts.pbrExportHeight           = opts.txPbrHeight;
    baseModelOpts.linkSurfaceSetMaps        = !opts.mdlSaveWithTextures || opts.mdlSaveSurfaceSet;
    baseModelOpts.linkSynthesizedHelperMaps = opts.mdlSaveWithTextures;
    baseModelOpts.animLayers                = &opts.animLayers;
    if (!opts.txMipPolicy.textureVariantOverrides.empty()) {
        baseModelOpts.textureVariantOverrides = &opts.txMipPolicy.textureVariantOverrides;
    }

    size_t baseFbxOpts = MetroModel::FBX_Export_Mesh | MetroModel::FBX_Export_Skeleton;
    if (opts.mdlExcludeCollision) {
        baseFbxOpts |= MetroModel::FBX_Export_ExcludeCollision;
    }

    MyArray<fs::path> manifestPaths;
    manifestPaths.reserve(numWorkers);

    struct ManifestCleaner {
        MyArray<fs::path>& paths;
        ~ManifestCleaner() {
            std::error_code ec;
            for (const auto& p : paths) {
                fs::remove(p, ec);
            }
        }
    } cleaner{ manifestPaths };

    for (size_t wi = 0; wi < numWorkers; ++wi) {
        pugi::xml_document doc;
        pugi::xml_node root = doc.append_child("worker_job");
        root.append_attribute("mode") = "model_batch";
        WriteSessionXml(root);
        WriteModelExportOptionsXml(root, baseModelOpts, baseFbxOpts, opts.mdlSaveLods);

        pugi::xml_node tn = root.append_child("tasks");
        size_t shardCount = 0;
        for (size_t idx = wi; idx < tasks.size(); idx += numWorkers) {
            const FbxModelExportTask& t = tasks[idx];
            pugi::xml_node mn = tn.append_child("mdl");
            mn.append_attribute("vfs_path")  = t.vfsPath.c_str();
            mn.append_attribute("out")       = t.outPath.u8string().c_str();
            mn.append_attribute("save_lods") = t.saveLods ? 1 : 0;
            for (const CharString& sk : t.sharedOpaqueAlphaKeys) {
                mn.append_child("shared_key").append_attribute("k") = sk.c_str();
            }
            for (size_t mi : t.embeddedMotionIndices) {
                mn.append_child("anim").append_attribute("idx") = scast<unsigned long long>(mi);
            }
            ++shardCount;
        }
        if (shardCount == 0) continue;

        const fs::path mp = tempDir / (L"metroex_mdl_worker_" + std::to_wstring(pid) + L"_" +
                                       std::to_wstring(seq) + L"_" + std::to_wstring(wi) + L".xml");
        if (!doc.save_file(mp.c_str(), "  ", pugi::format_default, pugi::encoding_utf8)) {
            res.usedOutOfProcessWorkers = false;
            return res;
        }
        manifestPaths.push_back(mp);
    }

    bool hasHeavyEmbedded = false;
    for (const FbxModelExportTask& t : tasks) {
        if (t.embeddedMotionIndices.size() >= kFbxHeavyEmbeddedMinClips) {
            hasHeavyEmbedded = true;
            break;
        }
    }

    if (onProgress) {
        onProgress(0, tasks.size(),
                   "Запуск " + std::to_string(manifestPaths.size()) + " FBX-воркеров (" + std::to_string(tasks.size()) + " моделей)...",
                   "FBX",
                   "Параллельный экспорт: " + std::to_string(tasks.size()) + " FBX-моделей в " +
                   std::to_string(manifestPaths.size()) + " воркерах");
    }

    if (!ExecuteWorkerShards(workerExe, manifestPaths, tasks.size(), "OK", opts.cancelFlag, onProgress, res,
                             hasHeavyEmbedded ? 250 : 2000, false)) {
        res.usedOutOfProcessWorkers = false;
        return res;
    }

    return res;
}

FbxWorkerBatchResult RunIsolatedHeavyEmbeddedFbx(const CharString& modelVfsPath,
                                                 const fs::path& outPath,
                                                 const size_t fbxOptions,
                                                 const ModelExportOptions& modelOpts,
                                                 const MyArray<size_t>& embeddedMotionIndices,
                                                 const ExtractionOptions& opts,
                                                 const FbxWorkerProgressFn& onProgress) {
    FbxWorkerBatchResult res;
    const size_t totalHeavyTakes = (modelOpts.explicitFaceFxIndices && !modelOpts.explicitFaceFxIndices->empty())
        ? modelOpts.explicitFaceFxIndices->size()
        : embeddedMotionIndices.size();
    if (totalHeavyTakes < kFbxHeavyEmbeddedMinClips ||
        modelVfsPath.empty() ||
        outPath.empty() ||
        !AppSession::Get().IsLoaded()) {
        res.usedOutOfProcessWorkers = false;
        return res;
    }

    const fs::path workerExe = ResolveWorkerExecutablePath();
    if (workerExe.empty()) {
        res.usedOutOfProcessWorkers = false;
        return res;
    }

    const fs::path tempDir = fs::temp_directory_path();
    const DWORD pid = ::GetCurrentProcessId();
    const uint64_t seq = gManifestSeq.fetch_add(1, std::memory_order_relaxed);
    const fs::path mp = tempDir / (L"metroex_emb_worker_" + std::to_wstring(pid) + L"_" +
                                   std::to_wstring(seq) + L".xml");

    MyArray<fs::path> manifestPaths;
    manifestPaths.push_back(mp);

    struct ManifestCleaner {
        MyArray<fs::path>& paths;
        ~ManifestCleaner() {
            std::error_code ec;
            for (const auto& p : paths) {
                fs::remove(p, ec);
            }
        }
    } cleaner{ manifestPaths };

    {
        pugi::xml_document doc;
        pugi::xml_node root = doc.append_child("worker_job");
        root.append_attribute("mode") = "heavy_embedded";
        WriteSessionXml(root);
        WriteModelExportOptionsXml(root, modelOpts, fbxOptions, false);

        pugi::xml_node mn = root.append_child("model");
        mn.append_attribute("vfs_path") = modelVfsPath.c_str();
        mn.append_attribute("out")      = outPath.u8string().c_str();
        if (modelOpts.sharedOpaqueAlphaTexKeys) {
            for (const CharString& sk : *modelOpts.sharedOpaqueAlphaTexKeys) {
                mn.append_child("shared_key").append_attribute("k") = sk.c_str();
            }
        }
        for (size_t mi : embeddedMotionIndices) {
            mn.append_child("anim").append_attribute("idx") = scast<unsigned long long>(mi);
        }
        if (modelOpts.explicitFaceFxIndices) {
            for (int fxi : *modelOpts.explicitFaceFxIndices) {
                mn.append_child("fx").append_attribute("idx") = fxi;
            }
        }

        if (!doc.save_file(mp.c_str(), "  ", pugi::format_default, pugi::encoding_utf8)) {
            res.usedOutOfProcessWorkers = false;
            return res;
        }
    }

    if (!ExecuteWorkerShards(workerExe, manifestPaths, 1u, "OK", opts.cancelFlag, onProgress, res, 150, true)) {
        res.usedOutOfProcessWorkers = false;
        return res;
    }

    if (res.cancelled) {
        // Worker process is already dead — clean up any incomplete/half-written FBX file
        std::error_code rmEc;
        fs::remove(outPath, rmEc);
        res.writtenFiles.clear();
    }

    return res;
}

int RunFbxExportWorkerCli(const fs::path& manifestPath) {
    pugi::xml_document doc;
    if (!doc.load_file(manifestPath.c_str())) {
        EmitWorkerLine("ERR\tFailed to load worker manifest: " + SanitizeLineField(manifestPath.u8string()));
        return 2;
    }

    pugi::xml_node root = doc.child("worker_job");
    if (!root) {
        EmitWorkerLine("ERR\tInvalid worker manifest root");
        return 2;
    }

    // Watch stdin pipe on background thread: closing stdin from parent signals instant cooperative cancel!
    // When fastExitOnCancel is armed (heavy multi-take FBX with dozens/thousands of AnimStacks), exit the
    // isolated child process immediately so Windows reclaims all FBX SDK memory in <5ms instead of hanging
    // for minutes inside Autodesk FBX SDK's O(N^2) mgr->Destroy() connection teardown!
    std::atomic<bool> localCancel{ false };
    std::atomic<bool> workerDone{ false };
    std::atomic<bool> fastExitOnCancel{ false };
    std::thread cancelWatcher([&]() {
        HANDLE hIn = ::GetStdHandle(STD_INPUT_HANDLE);
        if (!hIn || hIn == INVALID_HANDLE_VALUE) return;
        char ch = 0;
        DWORD rd = 0;
        while (!workerDone.load(std::memory_order_relaxed)) {
            if (!::ReadFile(hIn, &ch, 1, &rd, nullptr) || rd == 0) {
                if (!workerDone.load(std::memory_order_relaxed)) {
                    localCancel.store(true, std::memory_order_relaxed);
                    if (fastExitOnCancel.load(std::memory_order_relaxed)) {
                        EmitWorkerLine("CANCELLED");
                        ::_exit(0);
                    }
                }
                break;
            }
            if (ch == 'C' || ch == 'q') {
                localCancel.store(true, std::memory_order_relaxed);
                if (fastExitOnCancel.load(std::memory_order_relaxed)) {
                    EmitWorkerLine("CANCELLED");
                    ::_exit(0);
                }
                break;
            }
        }
    });
    cancelWatcher.detach();

    // Open same VFS / game folder & Legacy 2010 patch overlay
    pugi::xml_node sn = root.child("session");
    if (!sn) {
        EmitWorkerLine("ERR\tMissing session element in worker manifest");
        workerDone.store(true, std::memory_order_relaxed);
        return 2;
    }
    const fs::path srcPath = fs::u8path(sn.attribute("source").as_string(""));
    const bool singleVfx = sn.attribute("single_vfx").as_int(0) != 0;
    const fs::path patchDir = fs::u8path(sn.attribute("patch_dir").as_string(""));
    const bool patchEnabled = sn.attribute("patch_enabled").as_int(0) != 0;

    if (!patchDir.empty()) {
        MetroFileSystem::Get().SetPatchOverlayRoot(patchDir);
        MetroFileSystem::Get().SetPatchOverlayEnabled(patchEnabled);
    }

    const bool opened = singleVfx
        ? AppSession::Get().OpenSingleVFX(srcPath)
        : AppSession::Get().OpenGameFolder(srcPath);
    if (!opened) {
        EmitWorkerLine("ERR\tWorker failed to open VFS source: " + SanitizeLineField(srcPath.u8string()));
        workerDone.store(true, std::memory_order_relaxed);
        return 3;
    }

    ModelExportOptions modelOpts;
    AnimLayerExportConfig animLayers;
    MyDict<CharString, CharString> texVariants;
    size_t fbxOptions = MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation;
    bool saveLods = false;
    ReadModelExportOptionsXml(root, modelOpts, animLayers, texVariants, fbxOptions, saveLods);

    bool innerCancelled = false;
    modelOpts.cancelFlag = &localCancel;
    modelOpts.outCancelled = &innerCancelled;

    const CharString mode = root.attribute("mode").as_string("");
    size_t okCount = 0;
    size_t errCount = 0;

    if (mode == "anim_batch") {
        pugi::xml_node mn = root.child("model");
        const CharString modelVfsPath = mn.attribute("vfs_path").as_string("");
        const fs::path texFolder = fs::u8path(mn.attribute("tex_folder").as_string(""));
        MyArray<CharString> sharedKeys;
        for (pugi::xml_node sk : mn.children("shared_key")) {
            sharedKeys.push_back(sk.attribute("k").as_string(""));
        }
        if (!sharedKeys.empty()) {
            modelOpts.sharedOpaqueAlphaTexKeys = &sharedKeys;
        }

        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const MyHandle hModel = mfs.FindFile(modelVfsPath);
        if (hModel == kInvalidHandle) {
            EmitWorkerLine("ERR\tWorker could not resolve model: " + SanitizeLineField(modelVfsPath));
            workerDone.store(true, std::memory_order_relaxed);
            AppSession::Get().Close();
            return 4;
        }

        MemStream stream = mfs.OpenFileStream(hModel);
        MetroModel mdl;
        if (!stream || !mdl.LoadFromData(stream, hModel)) {
            EmitWorkerLine("ERR\tWorker failed to load model: " + SanitizeLineField(modelVfsPath));
            workerDone.store(true, std::memory_order_relaxed);
            AppSession::Get().Close();
            return 4;
        }

        // Item 2: Reusable FbxScene + Skeleton built ONCE per worker!
        FbxSkeletonAnimBatchSession session;
        if (!session.Initialize(&mdl, fbxOptions, modelOpts, texFolder)) {
            if (innerCancelled || localCancel.load(std::memory_order_relaxed)) {
                EmitWorkerLine("CANCELLED");
            } else {
                EmitWorkerLine("ERR\tWorker failed to initialize FBX batch session for: " + SanitizeLineField(modelVfsPath));
            }
            workerDone.store(true, std::memory_order_relaxed);
            AppSession::Get().Close();
            return localCancel.load(std::memory_order_relaxed) ? 0 : 5;
        }

        pugi::xml_node tn = root.child("tasks");
        for (pugi::xml_node cn : tn.children("clip")) {
            if (localCancel.load(std::memory_order_relaxed)) {
                EmitWorkerLine("CANCELLED");
                break;
            }
            const size_t motionIdx = scast<size_t>(cn.attribute("motion_idx").as_ullong(kInvalidValue));
            const int clipFxIdx = cn.attribute("fx_idx").as_int(-1);
            const int clipPartOverride = cn.attribute("part_override").as_int(-1);
            const int clipBaseFaceOverride = cn.attribute("base_face_override").as_int(-1);
            const fs::path outPath = fs::u8path(cn.attribute("out").as_string(""));
            const CharString clipName = cn.attribute("name").as_string("");
            if (outPath.has_parent_path()) {
                std::error_code dirEc;
                fs::create_directories(outPath.parent_path(), dirEc);
            }

            ModelExportOptions clipOpts = modelOpts;
            AnimLayerExportConfig clipLayers = animLayers;
            if (clipFxIdx >= 0) {
                clipLayers.enableFaceFX = true;
                clipLayers.faceFxAnimIdx = clipFxIdx;
                clipOpts.animLayers = &clipLayers;
            }
            if (clipPartOverride >= 0) {
                clipLayers.partitionMode = scast<AnimPartitionMode>(clipPartOverride);
                clipOpts.animLayers = &clipLayers;
            }
            if (clipBaseFaceOverride >= 0) {
                clipLayers.applyBaseFacePose = (clipBaseFaceOverride != 0);
                clipOpts.applyBaseFacePose = (clipBaseFaceOverride != 0);
                clipOpts.animLayers = &clipLayers;
            }

            innerCancelled = false;
            if (session.ExportClip(outPath, motionIdx, clipOpts)) {
                ++okCount;
                EmitWorkerLine("OK\t" + SanitizeLineField(outPath.u8string()) + "\t" + SanitizeLineField(clipName));
            } else if (innerCancelled || localCancel.load(std::memory_order_relaxed)) {
                EmitWorkerLine("CANCELLED");
                break;
            } else {
                ++errCount;
                EmitWorkerLine("ERR\tFailed to save animation FBX: " + SanitizeLineField(clipName));
            }
        }
        session.Shutdown();
    } else if (mode == "model_batch") {
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        pugi::xml_node tn = root.child("tasks");
        for (pugi::xml_node mn : tn.children("mdl")) {
            if (localCancel.load(std::memory_order_relaxed)) {
                EmitWorkerLine("CANCELLED");
                break;
            }
            const CharString vfsPath = mn.attribute("vfs_path").as_string("");
            const fs::path outPath = fs::u8path(mn.attribute("out").as_string(""));
            const bool itemSaveLods = mn.attribute("save_lods").as_int(saveLods ? 1 : 0) != 0;
            if (outPath.has_parent_path()) {
                std::error_code dirEc;
                fs::create_directories(outPath.parent_path(), dirEc);
            }

            MyArray<CharString> sharedKeys;
            for (pugi::xml_node sk : mn.children("shared_key")) {
                sharedKeys.push_back(sk.attribute("k").as_string(""));
            }
            MyArray<size_t> embeddedAnims;
            for (pugi::xml_node an : mn.children("anim")) {
                embeddedAnims.push_back(scast<size_t>(an.attribute("idx").as_ullong(0)));
            }

            const MyHandle hModel = mfs.FindFile(vfsPath);
            if (hModel == kInvalidHandle) {
                ++errCount;
                EmitWorkerLine("ERR\tModel not found in VFS: " + SanitizeLineField(vfsPath));
                continue;
            }
            MemStream st = mfs.OpenFileStream(hModel);
            MetroModel mdl;
            if (!st || !mdl.LoadFromData(st, hModel)) {
                ++errCount;
                EmitWorkerLine("ERR\tFailed to load model: " + SanitizeLineField(vfsPath));
                continue;
            }
            if (modelOpts.excludeCollision && !mdl.HasRenderableMeshes(true) && mdl.GetSkeleton() == nullptr) {
                const CharString skipReason = "Только коллизия (0 визуальных мешей): " + vfsPath;
                EmitWorkerLine("SKIP\t" + SanitizeLineField(skipReason));
                continue;
            }

            ModelExportOptions perOpts = modelOpts;
            perOpts.sharedOpaqueAlphaTexKeys = sharedKeys.empty() ? nullptr : &sharedKeys;
            size_t itemFbxOpts = fbxOptions;
            if (!embeddedAnims.empty()) {
                itemFbxOpts |= MetroModel::FBX_Export_Animation;
                perOpts.explicitMotionIndices = &embeddedAnims;
            } else {
                itemFbxOpts &= ~MetroModel::FBX_Export_Animation;
                perOpts.explicitMotionIndices = nullptr;
            }

            innerCancelled = false;
            const bool isHeavy = (embeddedAnims.size() >= kFbxHeavyEmbeddedMinClips);
            if (isHeavy) {
                fastExitOnCancel.store(true, std::memory_order_relaxed);
                perOpts.progressCb = [&](size_t done, size_t tot, const CharString& detail, const CharString& lTag, const CharString& lMsg) -> bool {
                    if (localCancel.load(std::memory_order_relaxed)) {
                        EmitWorkerLine("CANCELLED");
                        ::_exit(0);
                    }
                    (void)done; (void)tot; (void)detail; (void)lTag; (void)lMsg;
                    return true;
                };
            }
            const bool savedModel = mdl.SaveAsFBX(outPath, itemFbxOpts, perOpts);
            fastExitOnCancel.store(false, std::memory_order_relaxed);
            if (savedModel) {
                ++okCount;
                const size_t nBones = mdl.GetSkeleton() ? mdl.GetSkeleton()->GetNumBones() : 0;
                CharString info = outPath.filename().u8string() + " (" + std::to_string(mdl.GetNumMeshes()) + " meshes";
                if (nBones > 0) info += ", " + std::to_string(nBones) + " bones";
                if (!embeddedAnims.empty()) info += ", " + std::to_string(embeddedAnims.size()) + " anim(s)";
                info += ")";
                EmitWorkerLine("OK\t" + SanitizeLineField(outPath.u8string()) + "\t" + SanitizeLineField(info));

                if (itemSaveLods) {
                    ModelExportOptions lodOpts = perOpts;
                    lodOpts.explicitMotionIndices = nullptr;
                    lodOpts.overrideSkeleton = mdl.GetSkeleton();
                    const size_t defFaceIdx = mdl.GetDefaultFaceIdleMotionIdx();
                    if (defFaceIdx != kInvalidValue) {
                        lodOpts.overrideBaseFaceMotion = mdl.GetMotion(defFaceIdx);
                    }
                    const size_t lodFbxOpts = itemFbxOpts & ~MetroModel::FBX_Export_Animation;
                    fs::path baseNoExt = outPath;
                    baseNoExt.replace_extension("");
                    for (size_t li = 0; li < 2; ++li) {
                        if (!mdl.HasLodModel(li)) continue;
                        if (localCancel.load(std::memory_order_relaxed)) break;
                        fs::path lodPath = baseNoExt.native() + (li == 0 ? L"_lod1.fbx" : L"_lod2.fbx");
                        innerCancelled = false;
                        if (mdl.GetLodModel(li)->SaveAsFBX(lodPath, lodFbxOpts, lodOpts)) {
                            EmitWorkerLine("OK\t" + SanitizeLineField(lodPath.u8string()) + "\t" + SanitizeLineField(lodPath.filename().u8string()));
                        } else if (innerCancelled || localCancel.load(std::memory_order_relaxed)) {
                            EmitWorkerLine("CANCELLED");
                            break;
                        }
                    }
                }
            } else if (innerCancelled || localCancel.load(std::memory_order_relaxed)) {
                EmitWorkerLine("CANCELLED");
                break;
            } else {
                ++errCount;
                EmitWorkerLine("ERR\tFailed to save FBX model: " + SanitizeLineField(outPath.filename().u8string()));
            }
        }
    } else if (mode == "heavy_embedded") {
        pugi::xml_node mn = root.child("model");
        const CharString vfsPath = mn.attribute("vfs_path").as_string("");
        const fs::path outPath = fs::u8path(mn.attribute("out").as_string(""));
        if (outPath.has_parent_path()) {
            std::error_code dirEc;
            fs::create_directories(outPath.parent_path(), dirEc);
        }

        MyArray<CharString> sharedKeys;
        for (pugi::xml_node sk : mn.children("shared_key")) {
            sharedKeys.push_back(sk.attribute("k").as_string(""));
        }
        MyArray<size_t> embeddedAnims;
        for (pugi::xml_node an : mn.children("anim")) {
            embeddedAnims.push_back(scast<size_t>(an.attribute("idx").as_ullong(0)));
        }
        MyArray<int> explicitFx;
        for (pugi::xml_node fn : mn.children("fx")) {
            explicitFx.push_back(fn.attribute("idx").as_int(-1));
        }

        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const MyHandle hModel = mfs.FindFile(vfsPath);
        if (hModel == kInvalidHandle) {
            EmitWorkerLine("ERR\tModel not found in VFS: " + SanitizeLineField(vfsPath));
            workerDone.store(true, std::memory_order_relaxed);
            AppSession::Get().Close();
            return 4;
        }
        MemStream st = mfs.OpenFileStream(hModel);
        MetroModel mdl;
        if (!st || !mdl.LoadFromData(st, hModel)) {
            EmitWorkerLine("ERR\tFailed to load model: " + SanitizeLineField(vfsPath));
            workerDone.store(true, std::memory_order_relaxed);
            AppSession::Get().Close();
            return 4;
        }

        ModelExportOptions perOpts = modelOpts;
        perOpts.sharedOpaqueAlphaTexKeys = sharedKeys.empty() ? nullptr : &sharedKeys;
        perOpts.explicitMotionIndices = embeddedAnims.empty() ? nullptr : &embeddedAnims;
        perOpts.explicitFaceFxIndices = explicitFx.empty() ? nullptr : &explicitFx;
        const size_t singleMotionArg = (!explicitFx.empty() && !embeddedAnims.empty()) ? embeddedAnims[0] : kInvalidValue;
        perOpts.progressCb = [&](size_t done, size_t tot, const CharString& detail, const CharString& lTag, const CharString& lMsg) -> bool {
            if (localCancel.load(std::memory_order_relaxed)) {
                EmitWorkerLine("CANCELLED");
                ::_exit(0);
            }
            EmitWorkerLine("PROG\t" + std::to_string(done) + "\t" + std::to_string(tot) + "\t" +
                           SanitizeLineField(detail) + "\t" + SanitizeLineField(lTag) + "\t" + SanitizeLineField(lMsg));
            return true;
        };

        innerCancelled = false;
        fastExitOnCancel.store(true, std::memory_order_relaxed);
        const bool savedOk = mdl.SaveAsFBX(outPath, fbxOptions, perOpts, singleMotionArg);
        fastExitOnCancel.store(false, std::memory_order_relaxed);

        if (savedOk) {
            ++okCount;
            EmitWorkerLine("OK\t" + SanitizeLineField(outPath.u8string()) + "\t" + SanitizeLineField(outPath.filename().u8string()));
        } else if (innerCancelled || localCancel.load(std::memory_order_relaxed)) {
            EmitWorkerLine("CANCELLED");
            ::_exit(0);
        } else {
            ++errCount;
            EmitWorkerLine("ERR\tFailed to save FBX model: " + SanitizeLineField(outPath.filename().u8string()));
        }
    } else {
        EmitWorkerLine("ERR\tUnknown worker mode: " + SanitizeLineField(mode));
        workerDone.store(true, std::memory_order_relaxed);
        AppSession::Get().Close();
        return 2;
    }

    EmitWorkerLine("DONE\t" + std::to_string(okCount) + "\t" + std::to_string(errCount));
    workerDone.store(true, std::memory_order_relaxed);
    AppSession::Get().Close();
    return 0;
}

} // namespace mex
