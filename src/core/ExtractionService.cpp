#include "ExtractionService.h"
#include "metro/BumpMapConverter.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroTexturesDatabase.h"
#include "metro/MetroTexture.h"
#include "metro/MetroModel.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroMotion.h"
#include "metro/MetroFaceFX.h"
#include "metro/SkeletonMotionProfile.h"
#include "metro/MetroSound.h"
#include "metro/MetroLocalization.h"
#include "metro/WeaponAttachmentCatalog.h"
#include "core/SceneExport.h"
#include "core/TelemetryLog.h"
#include "core/ExportThreadPool.h"
#include "core/FbxWorkerPool.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <mutex>

namespace mex {

namespace {
    static bool IsCancelRequested(const ExtractionOptions& opts) {
        return opts.cancelFlag && opts.cancelFlag->load(std::memory_order_relaxed);
    }

    static bool EmitProgress(const ExtractionOptions& opts,
                             size_t current,
                             size_t total,
                             ExtractionStage stage,
                             const CharString& itemLabel,
                             const CharString& logTag = CharString(),
                             const CharString& logMessage = CharString(),
                             LogLevel logLevel = LogLevel::Info,
                             float progressOverridePct = -1.0f) {
        if (IsCancelRequested(opts)) {
            return false;
        }
        if (!opts.progressEventCb) {
            return true;
        }
        ExtractionProgressEvent ev;
        ev.current = current;
        ev.total = total;
        ev.progressOverridePct = progressOverridePct;
        ev.stage = stage;
        ev.itemLabel = itemLabel;
        ev.logTag = logTag;
        ev.logMessage = logMessage;
        ev.logLevel = logLevel;
        return opts.progressEventCb(ev) && !IsCancelRequested(opts);
    }

    static CharString FormatWrittenMapsList(const MyArray<fs::path>& writtenFiles, size_t startIdx) {
        if (startIdx >= writtenFiles.size()) return CharString();
        MyArray<CharString> roles;
        auto pushUnique = [&](const CharString& r) {
            for (const auto& x : roles) {
                if (x == r) return;
            }
            roles.push_back(r);
        };
        for (size_t i = startIdx; i < writtenFiles.size(); ++i) {
            CharString stem = writtenFiles[i].stem().u8string();
            for (char& c : stem) c = scast<char>(std::tolower(scast<unsigned char>(c)));
            auto hasSuf = [&](const char* suf) -> bool {
                const size_t n = std::strlen(suf);
                return stem.size() >= n && stem.compare(stem.size() - n, n, suf) == 0;
            };
            if (hasSuf("_normal") || hasSuf("_nm"))        pushUnique("normal");
            else if (hasSuf("_roughness") || hasSuf("_rough")) pushUnique("roughness");
            else if (hasSuf("_specular") || hasSuf("_spec"))   pushUnique("specular");
            else if (hasSuf("_height") || hasSuf("_disp"))     pushUnique("height");
            else if (hasSuf("_bump"))                      pushUnique("bump");
            else if (hasSuf("_alpha"))                     pushUnique("alpha");
            else if (hasSuf("_det") || hasSuf("_detail"))  pushUnique("detail");
            else                                           pushUnique("diffuse");
        }
        CharString out;
        for (size_t i = 0; i < roles.size(); ++i) {
            if (i > 0) out += ", ";
            out += roles[i];
        }
        return out;
    }

    static bool EmitProgressDirect(const ExtractionEventFn& cb,
                                   const std::atomic<bool>* cancelFlag,
                                   size_t current,
                                   size_t total,
                                   ExtractionStage stage,
                                   const CharString& itemLabel,
                                   const CharString& logTag = CharString(),
                                   const CharString& logMessage = CharString(),
                                   LogLevel logLevel = LogLevel::Info) {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
            return false;
        }
        if (!cb) {
            return true;
        }
        ExtractionProgressEvent ev;
        ev.current = current;
        ev.total = total;
        ev.stage = stage;
        ev.itemLabel = itemLabel;
        ev.logTag = logTag;
        ev.logMessage = logMessage;
        ev.logLevel = logLevel;
        return cb(ev) && !(cancelFlag && cancelFlag->load(std::memory_order_relaxed));
    }

    static void RecordError(ExtractionResult& res, const CharString& msg) {
        if (msg.empty()) return;
        if (res.error.empty()) {
            res.error = msg;
        }
        res.errors.push_back(msg);
    }

    static void RecordWarningUnique(ExtractionResult& res, const CharString& msg) {
        if (msg.empty()) return;
        for (const CharString& existing : res.warnings) {
            if (existing == msg) return;
        }
        res.warnings.push_back(msg);
    }

    static void RecordSkipUnique(ExtractionResult& res, const CharString& msg) {
        if (msg.empty()) return;
        for (const CharString& existing : res.skippedItems) {
            if (existing == msg) return;
        }
        res.skippedItems.push_back(msg);
    }

    static bool EnsureDirectoryReady(const fs::path& dir, CharString& outErr) {
        if (dir.empty()) {
            return true;
        }
        std::error_code ec;
        if (fs::exists(dir, ec)) {
            if (!fs::is_directory(dir, ec)) {
                outErr = "Destination path exists and is not a directory: " + dir.u8string();
                return false;
            }
            return true;
        }
        ec.clear();
        fs::create_directories(dir, ec);
        if (ec) {
            outErr = "Failed to create directory '" + dir.u8string() + "': " + ec.message();
            return false;
        }
        return true;
    }

    static CharString ToLowerAsciiExt(const CharString& s) {
        CharString out = s;
        for (char& c : out) {
            c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
        return out;
    }

    static bool EndsWithCIExt(const CharString& s, const char* suffix) {
        const size_t slen = std::strlen(suffix);
        if (s.size() < slen) return false;
        const size_t off = s.size() - slen;
        for (size_t i = 0; i < slen; ++i) {
            if (std::tolower(scast<unsigned char>(s[off + i])) != std::tolower(scast<unsigned char>(suffix[i]))) {
                return false;
            }
        }
        return true;
    }

    static CharString ExtractVfsTextureRelativeKey(const CharString& fullVfsPath) {
        if (fullVfsPath.empty()) return {};
        CharString norm = fullVfsPath;
        for (char& c : norm) {
            if (c == '/') c = '\\';
        }
        const CharString lo = ToLowerAsciiExt(norm);
        const char* prefix = "content\\textures\\";
        const size_t prefixLen = std::strlen(prefix);
        CharString rel;
        if (lo.size() > prefixLen && lo.compare(0, prefixLen, prefix) == 0) {
            rel = norm.substr(prefixLen);
        } else {
            return {};
        }
        const size_t dotPos = rel.find_last_of('.');
        if (dotPos != CharString::npos) {
            rel = rel.substr(0, dotPos);
        }
        return rel;
    }

    static size_t DetectFileTierDim(const CharString& vfsFileName) {
        const CharString ext = ToLowerAsciiExt(fs::path(vfsFileName).extension().u8string());
        if (ext == ".2048" || ext == ".2048c") return 2048;
        if (ext == ".1024" || ext == ".1024c") return 1024;
        if (ext == ".512"  || ext == ".512c")  return 512;
        return 0;
    }

    static CharString GetOutputTextureExtension(const ExtractionOptions& opts, const bool forceTgaFormat) {
        if (forceTgaFormat) return ".tga";
        if (opts.txSaveAsDds) return ".dds";
        if (opts.txSaveAsTga) return ".tga";
        return ".png";
    }

    static bool SaveMetroTextureWithFormat(MetroTexture& texture,
                                           const fs::path& outPath,
                                           const ExtractionOptions& opts,
                                           const size_t mipLevel,
                                           const bool forceTgaFormat,
                                           const bool isSynthesizedLinear = false,
                                           const bool stripAlpha = false) {
        if (forceTgaFormat) {
            return texture.SaveMipAsTGA(outPath, mipLevel, stripAlpha);
        }
        if (opts.txSaveAsDds) {
            return texture.SaveMipAsDDS(outPath, mipLevel, opts.txUseBC3, isSynthesizedLinear, isSynthesizedLinear);
        }
        if (opts.txSaveAsTga) {
            return texture.SaveMipAsTGA(outPath, mipLevel, stripAlpha);
        }
        return texture.SaveMipAsPNG(outPath, mipLevel, stripAlpha);
    }

    static BumpConvertOptions BuildBumpConvertOptions(const ExtractionOptions& opts, const bool skipNormal) {
        BumpConvertOptions bopts;
        bopts.mode = opts.txBumpMode;
        bopts.normalConvention = opts.txNormalConvention;
        bopts.roughnessFormula = opts.txRoughnessFormula;
        const int pct = (std::max)(25, (std::min)(300, opts.txNormalStrengthPct));
        bopts.strengthMultiplier = scast<float>(pct) * 0.01f;
        bopts.exportRoughness = opts.txPbrRoughness;
        bopts.exportSpecular = opts.txPbrSpecular;
        bopts.exportHeight = opts.txPbrHeight;
        bopts.skipNormal = skipNormal;
        return bopts;
    }

    static bool SaveDerivedRgbaImage(const BytesArray& rgba,
                                     const size_t width,
                                     const size_t height,
                                     const bool isNormalMap,
                                     const fs::path& targetPath,
                                     const ExtractionOptions& opts,
                                     const bool forceTgaFormat,
                                     const bool stripAlpha = true) {
        if (rgba.empty() || width == 0 || height == 0) {
            return false;
        }
        const bool needMips = (!forceTgaFormat && opts.txSaveAsDds);
        MetroTexture derivedTex;
        if (!derivedTex.InitFromRGBA(rgba.data(), width, height, needMips, isNormalMap)) {
            return false;
        }
        return SaveMetroTextureWithFormat(derivedTex, targetPath, opts, 0, forceTgaFormat, true, stripAlpha);
    }

    using ModelDiffuseExportIntent = ExtractionService::DiffuseExportIntent;

    static void MergeDiffuseExportIntent(ModelDiffuseExportIntent& dst, const ModelDiffuseExportIntent& src) {
        dst.usedByOpaque = dst.usedByOpaque || src.usedByOpaque;
        dst.usedByAlpha = dst.usedByAlpha || src.usedByAlpha;
        dst.isGasmaskGlass = dst.isGasmaskGlass || src.isGasmaskGlass;
        if (src.isGlass) {
            if (!dst.isGlass || src.glassOpacity < dst.glassOpacity) {
                dst.glassOpacity = src.glassOpacity;
            }
            dst.isGlass = true;
        }
        dst.isBlendedEnvNofade = dst.isBlendedEnvNofade || src.isBlendedEnvNofade;
        if (dst.fxAlphaMode == 0 && src.fxAlphaMode != 0) {
            dst.fxAlphaMode = src.fxAlphaMode;
            dst.fxAvgUv1X = src.fxAvgUv1X;
        }
    }

    static void ScanModelDiffuseIntents(const MetroModel* targetMdl,
                                        const bool excludeCollision,
                                        MyDict<CharString, ModelDiffuseExportIntent>& outIntents,
                                        bool& outHasEyeAdd,
                                        const TextureMipPolicy* mipPolicy = nullptr) {
        if (!targetMdl) return;
        const size_t numMeshes = targetMdl->GetNumMeshes();
        for (size_t i = 0; i < numMeshes; ++i) {
            const MetroMesh* mesh = targetMdl->GetMesh(i);
            if (!mesh || mesh->materials.empty()) continue;
            if (excludeCollision && mesh->isCollision) continue;

            const CharString effectiveTex = mipPolicy
                ? mipPolicy->ResolveTextureName(mesh->materials.front())
                : mesh->materials.front();
            const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
            const MetroShaderMaterialClass cls = MetroModel::ClassifyShaderMaterial(shaderName, effectiveTex);
            if (cls.isEyeAdd) {
                outHasEyeAdd = true;
                continue;
            }

            const CharString norm = TextureMipResolver::NormalizeTextureKey(effectiveTex);
            if (norm.empty()) continue;

            ModelDiffuseExportIntent& intent = outIntents[norm];
            if (ShaderUsesDiffuseAlpha(cls)) {
                intent.usedByAlpha = true;
                if (cls.isGasmaskGlass) {
                    intent.isGasmaskGlass = true;
                }
                if (cls.alphaMode == 3 || cls.alphaMode == 4) {
                    intent.isGlass = true;
                    intent.glassOpacity = cls.opacity;
                } else if (cls.alphaMode == 19) {
                    intent.isBlendedEnvNofade = true;
                }
                if (ShaderIsFxAdditive(cls)) {
                    intent.fxAlphaMode = cls.alphaMode;
                    if (!mesh->vertices.empty()) {
                        double sumUv1X = 0.0;
                        for (const MetroVertex& v : mesh->vertices) {
                            sumUv1X += scast<double>(v.uv1.x);
                        }
                        intent.fxAvgUv1X = scast<float>(sumUv1X / scast<double>(mesh->vertices.size()));
                    }
                }
            } else {
                intent.usedByOpaque = true;
            }
        }
    }

    static bool LoadResolvedModelTextureMip(const CharString& texName,
                                            const ExtractionOptions& opts,
                                            MetroTexture& outTex,
                                            size_t& outMipLevel,
                                            CharString& outBaseStem) {
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const TextureTierInventory inv = TextureMipResolver::ProbeInventory(mfs, texName);
        if (!inv.existsInVfs) {
            return false;
        }
        outBaseStem = fs::path(inv.sourceName).filename().u8string();
        if (outBaseStem.empty()) {
            return false;
        }

        if (opts.txExportSelectedMipOnly) {
            const ResolvedTextureMip resolved = TextureMipResolver::Resolve(inv, opts.txMipPolicy, 0);
            if (resolved.source == MipResolveSource::MissingInVfs || resolved.loadFileHandle == kInvalidHandle) {
                return false;
            }
            if (!opts.txExportFallbackLowerMip && resolved.lackedGlobalTarget &&
                resolved.source == MipResolveSource::MissingFallback) {
                return false;
            }
            if (!TextureMipResolver::LoadStitchedTexture(mfs, inv, resolved, outTex)) {
                return false;
            }
            outMipLevel = resolved.mipOffsetInFile;
            return true;
        }

        TextureMipPolicy maxPolicy;
        maxPolicy.globalTargetDim = 0;
        const ResolvedTextureMip maxResolved = TextureMipResolver::Resolve(inv, maxPolicy, 0);
        if (maxResolved.loadFileHandle == kInvalidHandle) {
            return false;
        }
        if (!TextureMipResolver::LoadStitchedTexture(mfs, inv, maxResolved, outTex)) {
            return false;
        }
        outMipLevel = 0;
        return true;
    }

    static void SaveEyeCorneaHelperTexture(const fs::path& folderPath,
                                           const ExtractionOptions& opts,
                                           MyArray<fs::path>& writtenFiles) {
        const CharString ext = GetOutputTextureExtension(opts, false);
        const fs::path corneaPath = folderPath / MakeEyeCorneaFileName(ext);
        BytesArray rgba(4u * 4u * 4u);
        for (size_t i = 0; i < 16; ++i) {
            rgba[i * 4 + 0] = 255;
            rgba[i * 4 + 1] = 255;
            rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = 20; // Alpha ~ 0.08 (wet transparent cornea compatible with Blender 5.x C++ wm.fbx_import)
        }
        if (SaveDerivedRgbaImage(rgba, 4, 4, false, corneaPath, opts, false, false)) {
            writtenFiles.push_back(corneaPath);
        }
    }

    static void SaveSmartModelDiffuseTexture(const fs::path& folderPath,
                                             const ExtractionOptions& opts,
                                             const CharString& rawTexName,
                                             const ModelDiffuseExportIntent& intent,
                                             MyArray<fs::path>& writtenFiles,
                                             const std::function<void(const CharString&, bool)>& fallbackSave) {
        const bool isShared = intent.usedByOpaque && intent.usedByAlpha;
        const bool wantUnpack = (opts.txBumpMode != BumpExportMode::RawOnly);
        const CharString outExt = GetOutputTextureExtension(opts, false);

        if (isShared) {
            // 1. Opaque meshes get clean 24-bit RGB <stem>.<ext> (never ghosted in Blender)
            fallbackSave(rawTexName, true);

            // 2. Alpha/cutout/glass meshes get 32-bit RGBA <stem>_alpha.<ext>
            MetroTexture tex;
            size_t mipLvl = 0;
            CharString baseStem;
            if (LoadResolvedModelTextureMip(rawTexName, opts, tex, mipLvl, baseStem)) {
                const fs::path alphaPath = folderPath / (baseStem + "_alpha" + outExt);
                BytesArray rgba;
                size_t mw = 0, mh = 0;
                if (wantUnpack && tex.GetRGBAForMip(mipLvl, rgba, mw, mh) && mw > 0 && mh > 0) {
                    BytesArray modRgba;
                    bool modified = false;
                    if (intent.fxAlphaMode != 0) {
                        modified = BumpMapConverter::ConvertFxPackedTexture(rgba.data(), mw, mh, intent.fxAlphaMode, intent.fxAvgUv1X, modRgba);
                    } else if (intent.isGlass || intent.isBlendedEnvNofade) {
                        modified = BumpMapConverter::EnsureGlassTextureAlpha(rgba.data(), mw, mh, intent.isGlass ? intent.glassOpacity : 0.42f, modRgba);
                    }
                    if (modified) {
                        if (SaveDerivedRgbaImage(modRgba, mw, mh, false, alphaPath, opts, false, false)) {
                            writtenFiles.push_back(alphaPath);
                        }
                        return;
                    }
                }
                if (SaveMetroTextureWithFormat(tex, alphaPath, opts, mipLvl, false, false, false)) {
                    writtenFiles.push_back(alphaPath);
                }
            }
            return;
        }

        // Non-shared gasmask_glass (ui_maska_d_*): unpack 4A RG+A refraction map -> frosted RGBA + tangent Normal Map
        if (intent.isGasmaskGlass && wantUnpack) {
            MetroTexture tex;
            size_t mipLvl = 0;
            CharString baseStem;
            if (LoadResolvedModelTextureMip(rawTexName, opts, tex, mipLvl, baseStem)) {
                BytesArray rgba;
                size_t mw = 0, mh = 0;
                if (tex.GetRGBAForMip(mipLvl, rgba, mw, mh) && mw > 0 && mh > 0) {
                    BytesArray frostedRgba, normalRgba;
                    if (BumpMapConverter::ConvertGasmaskGlassMap(rgba.data(), mw, mh, opts.txNormalConvention, frostedRgba, normalRgba)) {
                        const fs::path diffPath = folderPath / (baseStem + outExt);
                        if (SaveDerivedRgbaImage(frostedRgba, mw, mh, false, diffPath, opts, false, false)) {
                            writtenFiles.push_back(diffPath);
                        }
                        if (opts.mdlSaveSurfaceSet) {
                            const fs::path normPath = folderPath / (BumpMapConverter::MakeDerivedStem(baseStem, DerivedMapRole::Normal) + outExt);
                            if (SaveDerivedRgbaImage(normalRgba, mw, mh, true, normPath, opts, false, true)) {
                                writtenFiles.push_back(normPath);
                            }
                        }
                        return;
                    }
                }
            }
        }

        // Non-shared FX/additive packed texture (fx_laser, volumetric_dust, bullettrail, additive glow)
        if (intent.fxAlphaMode != 0 && wantUnpack) {
            MetroTexture tex;
            size_t mipLvl = 0;
            CharString baseStem;
            if (LoadResolvedModelTextureMip(rawTexName, opts, tex, mipLvl, baseStem)) {
                BytesArray rgba;
                size_t mw = 0, mh = 0;
                if (tex.GetRGBAForMip(mipLvl, rgba, mw, mh) && mw > 0 && mh > 0) {
                    BytesArray fxRgba;
                    if (BumpMapConverter::ConvertFxPackedTexture(rgba.data(), mw, mh, intent.fxAlphaMode, intent.fxAvgUv1X, fxRgba)) {
                        const fs::path diffPath = folderPath / (baseStem + outExt);
                        if (SaveDerivedRgbaImage(fxRgba, mw, mh, false, diffPath, opts, false, false)) {
                            writtenFiles.push_back(diffPath);
                            return;
                        }
                    }
                }
            }
        }

        // Non-shared glass or uniform-opaque blended_env_nofade texture (e.g. NVG lenses): ensure alpha transparency
        // when source alpha is uniformly 255 (authored cutouts like act_hair eyelashes are left untouched).
        if ((intent.isGlass || intent.isBlendedEnvNofade) && wantUnpack) {
            MetroTexture tex;
            size_t mipLvl = 0;
            CharString baseStem;
            if (LoadResolvedModelTextureMip(rawTexName, opts, tex, mipLvl, baseStem)) {
                BytesArray rgba;
                size_t mw = 0, mh = 0;
                if (tex.GetRGBAForMip(mipLvl, rgba, mw, mh) && mw > 0 && mh > 0) {
                    BytesArray glassRgba;
                    if (BumpMapConverter::EnsureGlassTextureAlpha(rgba.data(), mw, mh, intent.isGlass ? intent.glassOpacity : 0.42f, glassRgba)) {
                        const fs::path diffPath = folderPath / (baseStem + outExt);
                        if (SaveDerivedRgbaImage(glassRgba, mw, mh, false, diffPath, opts, false, false)) {
                            writtenFiles.push_back(diffPath);
                            return;
                        }
                    }
                }
            }
        }

        // Standard path: 24-bit RGB for pure opaque, 32-bit RGBA for alpha/cutout/blended_env_nofade
        fallbackSave(rawTexName, !intent.usedByAlpha);
    }

    static void SaveDetailTextureClean(const fs::path& folderPath,
                                       const ExtractionOptions& opts,
                                       const CharString& detName,
                                       MyArray<fs::path>& writtenFiles,
                                       const std::function<void(const CharString&, bool)>& fallbackSave) {
        // Detail overlay textures (det_*) rarely carry real alpha; strip uniform 255 alpha to clean 24-bit RGB
        bool stripIfUniform = false;
        MetroTexture tex;
        size_t mipLvl = 0;
        CharString baseStem;
        if (LoadResolvedModelTextureMip(detName, opts, tex, mipLvl, baseStem)) {
            BytesArray rgba;
            size_t mw = 0, mh = 0;
            if (tex.GetRGBAForMip(mipLvl, rgba, mw, mh) && mw > 0 && mh > 0) {
                stripIfUniform = BumpMapConverter::HasOpaqueUniformAlpha(rgba.data(), mw, mh);
            }
        }
        fallbackSave(detName, stripIfUniform);
    }

    static void SaveRawTextureFilesForKey(const CharString& texKey,
                                          const fs::path& baseOutFolder,
                                          MyArray<CharString>& seenRawVfsPaths,
                                          MyArray<fs::path>& writtenFiles) {
        if (texKey.empty()) return;
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const TextureTierInventory inv = TextureMipResolver::ProbeInventory(mfs, texKey);
        if (!inv.existsInVfs) return;

        auto extractRawHandle = [&](MyHandle h) {
            if (h == kInvalidHandle) return;
            const CharString fullPath = mfs.GetFullPath(h);
            const CharString normPath = ToLowerAsciiExt(fullPath);
            for (const auto& s : seenRawVfsPaths) {
                if (s == normPath) return;
            }
            seenRawVfsPaths.push_back(normPath);

            // Mirror content\textures\... into <outFolder>\textures\...
            CharString relFromTextures = fullPath;
            for (char& c : relFromTextures) {
                if (c == '/') c = '\\';
            }
            const CharString lo = ToLowerAsciiExt(relFromTextures);
            const char* prefix = "content\\textures\\";
            const size_t prefixLen = std::strlen(prefix);
            fs::path targetPath;
            if (lo.size() > prefixLen && lo.compare(0, prefixLen, prefix) == 0) {
                targetPath = baseOutFolder / "textures" / fs::path(relFromTextures.substr(prefixLen));
            } else {
                targetPath = baseOutFolder / "textures" / mfs.GetName(h);
            }

            ExtractionOptions rawOpts;
            rawOpts.file = h;
            rawOpts.raw = true;
            ExtractionResult r = ExtractionService::ExtractRawFile(rawOpts, targetPath);
            if (r.ok) {
                writtenFiles.push_back(targetPath);
            }
        };

        for (const TextureVfsTier& t : inv.tiers) {
            if (t.isNativeVfsFile && t.vfsHandle != kInvalidHandle) {
                extractRawHandle(t.vfsHandle);
            }
        }
        // Also copy companion *.bin metadata if present (e.g. *_bump.bin)
        if (!inv.sourceName.empty()) {
            const MyHandle binH = mfs.FindFile("content\\textures\\" + inv.sourceName + ".bin");
            if (binH != kInvalidHandle) {
                extractRawHandle(binH);
            }
        }
    }

    static void ExtractRawModelTextures(const MetroModel* mdl,
                                        const ExtractionOptions& opts,
                                        const fs::path& baseOutFolder,
                                        MyArray<CharString>& seenRawVfsPaths,
                                        MyArray<fs::path>& writtenFiles) {
        if (!mdl) return;
        const MetroTexturesDatabase& texDb = MetroTexturesDatabase::Get();
        auto scanMdl = [&](const MetroModel* targetMdl) {
            if (!targetMdl) return;
            for (size_t i = 0; i < targetMdl->GetNumMeshes(); ++i) {
                const MetroMesh* mesh = targetMdl->GetMesh(i);
                if (!mesh || mesh->materials.empty()) continue;
                if (opts.mdlExcludeCollision && mesh->isCollision) continue;

                const CharString& rawTexName = mesh->materials.front();
                SaveRawTextureFilesForKey(rawTexName, baseOutFolder, seenRawVfsPaths, writtenFiles);

                if (opts.mdlSaveSurfaceSet && (texDb.Good() || texDb.IsReduxMode())) {
                    const HashString textureName(rawTexName);
                    const CharString bumpName = texDb.GetBumpName(textureName);
                    if (!bumpName.empty()) {
                        SaveRawTextureFilesForKey(bumpName, baseOutFolder, seenRawVfsPaths, writtenFiles);
                        const MetroTextureInfo* mtiBump = texDb.GetInfoByName(bumpName);
                        if (mtiBump && !mtiBump->bump_name.empty()) {
                            SaveRawTextureFilesForKey(mtiBump->bump_name, baseOutFolder, seenRawVfsPaths, writtenFiles);
                        }
                        if (mtiBump && !mtiBump->det_name.empty()) {
                            SaveRawTextureFilesForKey(mtiBump->det_name, baseOutFolder, seenRawVfsPaths, writtenFiles);
                        }
                    }
                    const MetroTextureInfo* mti = texDb.GetInfoByName(textureName);
                    if (mti && !mti->det_name.empty()) {
                        SaveRawTextureFilesForKey(mti->det_name, baseOutFolder, seenRawVfsPaths, writtenFiles);
                    }
                }
            }
        };

        scanMdl(mdl);
        if (opts.mdlSaveLods) {
            if (mdl->HasLodModel(0)) scanMdl(mdl->GetLodModel(0));
            if (mdl->HasLodModel(1)) scanMdl(mdl->GetLodModel(1));
        }
    }

    static bool ContainsString(const MyArray<CharString>& arr, const CharString& val) {
        for (const auto& s : arr) {
            if (s == val) return true;
        }
        return false;
    }

    static bool SaveResolvedTextureOrBump(MetroTexture& srcTex,
                                          const size_t mipLevel,
                                          const fs::path& folderPath,
                                          const CharString& baseStem,
                                          const CharString& tierSuffix,
                                          const CharString& normalizedKey,
                                          const bool referencedAsBump,
                                          const bool skipSyntheticNormal,
                                          const ExtractionOptions& opts,
                                          const bool forceTgaFormat,
                                          MyArray<fs::path>& writtenFiles,
                                          const fs::path* explicitSinglePath = nullptr,
                                          const bool stripAlpha = false) {
        const CharString outExt = GetOutputTextureExtension(opts, forceTgaFormat);
        const MetroTextureInfo* mti = normalizedKey.empty()
            ? nullptr
            : MetroTexturesDatabase::Get().GetInfoByName(normalizedKey);

        const bool tryBumpConvert =
            (opts.txBumpMode != BumpExportMode::RawOnly) &&
            !srcTex.IsCubemap() &&
            BumpMapConverter::LooksLikeBumpNameOrMetadata(
                normalizedKey.empty() ? baseStem : normalizedKey, mti, referencedAsBump);

        if (tryBumpConvert) {
            BytesArray rgbaPixels;
            size_t mw = 0, mh = 0;
            if (srcTex.GetRGBAForMip(mipLevel, rgbaPixels, mw, mh) && mw > 0 && mh > 0) {
                const BumpMapKind kind = BumpMapConverter::Classify(
                    normalizedKey.empty() ? baseStem : normalizedKey,
                    mti,
                    srcTex.IsCubemap(),
                    referencedAsBump,
                    rgbaPixels.data(),
                    mw,
                    mh);

                if (kind == BumpMapKind::Packed4AHeightBump) {
                    const float authoredHeight = (mti && mti->bump_height > 0.001f) ? mti->bump_height : 0.0f;
                    const BumpConvertOptions bopts = BuildBumpConvertOptions(opts, skipSyntheticNormal);
                    BumpConvertResult conv;
                    const bool converted = BumpMapConverter::Convert(rgbaPixels.data(), mw, mh, authoredHeight, bopts, conv);

                    // Derive clean output base stem and normal path when an explicit single file path is provided
                    CharString cleanBase = BumpMapConverter::StripBumpSuffix(baseStem);
                    fs::path explicitNormalPath;
                    if (explicitSinglePath && !explicitSinglePath->empty() && tierSuffix.empty()) {
                        const CharString expStem = explicitSinglePath->stem().u8string();
                        if (EndsWithCIExt(expStem, "_normal") && expStem.size() > 7) {
                            cleanBase = expStem.substr(0, expStem.size() - 7);
                            explicitNormalPath = *explicitSinglePath;
                        } else if (EndsWithCIExt(expStem, "_bump") && expStem.size() > 5) {
                            cleanBase = expStem.substr(0, expStem.size() - 5);
                            if (opts.txBumpMode == BumpExportMode::NormalOnly) {
                                explicitNormalPath = *explicitSinglePath;
                            }
                        } else if (!expStem.empty()) {
                            cleanBase = expStem;
                            explicitNormalPath = *explicitSinglePath;
                        }
                    }

                    bool wroteAny = false;
                    if (converted) {
                        if (!conv.normalRgba.empty()) {
                            const fs::path normPath = !explicitNormalPath.empty()
                                ? explicitNormalPath
                                : (folderPath / (cleanBase + "_normal" + tierSuffix + outExt));
                            if (SaveDerivedRgbaImage(conv.normalRgba, mw, mh, true, normPath, opts, forceTgaFormat)) {
                                writtenFiles.push_back(normPath);
                                wroteAny = true;
                            }
                        }
                        if (!conv.roughnessRgba.empty()) {
                            const fs::path roughPath = folderPath / (cleanBase + "_roughness" + tierSuffix + outExt);
                            if (SaveDerivedRgbaImage(conv.roughnessRgba, mw, mh, false, roughPath, opts, forceTgaFormat)) {
                                writtenFiles.push_back(roughPath);
                                wroteAny = true;
                            }
                        }
                        if (!conv.specularRgba.empty()) {
                            const fs::path specPath = folderPath / (cleanBase + "_specular" + tierSuffix + outExt);
                            if (SaveDerivedRgbaImage(conv.specularRgba, mw, mh, false, specPath, opts, forceTgaFormat)) {
                                writtenFiles.push_back(specPath);
                                wroteAny = true;
                            }
                        }
                        if (!conv.heightRgba.empty()) {
                            const fs::path heightPath = folderPath / (cleanBase + "_height" + tierSuffix + outExt);
                            if (SaveDerivedRgbaImage(conv.heightRgba, mw, mh, false, heightPath, opts, forceTgaFormat)) {
                                writtenFiles.push_back(heightPath);
                                wroteAny = true;
                            }
                        }
                    }

                    // Keep original raw 4A _bump alongside derived maps when requested (or if conversion skipped all maps)
                    if (opts.txBumpMode == BumpExportMode::NormalPbrAndRaw || !wroteAny) {
                        const CharString rawStem = BumpMapConverter::MakeDerivedStem(cleanBase, DerivedMapRole::RawBump);
                        const fs::path rawPath = folderPath / (rawStem + tierSuffix + outExt);
                        if (SaveMetroTextureWithFormat(srcTex, rawPath, opts, mipLevel, forceTgaFormat, false)) {
                            writtenFiles.push_back(rawPath);
                            wroteAny = true;
                        }
                    }
                    return wroteAny;
                }
            }
        }

        const fs::path targetPath = (explicitSinglePath && !explicitSinglePath->empty() && tierSuffix.empty())
            ? *explicitSinglePath
            : (folderPath / (baseStem + tierSuffix + outExt));
        if (SaveMetroTextureWithFormat(srcTex, targetPath, opts, mipLevel, forceTgaFormat, false, stripAlpha)) {
            writtenFiles.push_back(targetPath);
            return true;
        }
        return false;
    }
    static CharString SanitizeAnimFileName(const CharString& raw) {
        CharString out = raw;
        for (char& c : out) {
            const unsigned char uc = scast<unsigned char>(c);
            if (uc < 32u || c == '/' || c == '\\' || c == ':' || c == '*' ||
                c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
                c = '_';
            }
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
            out.pop_back();
        }
        if (out.empty()) {
            out = "anim";
        }
        return out;
    }

    static CharString MakeSkeletonAnimsFolderStem(const CharString& skelPath) {
        CharString norm = NormalizeSkeletonKey(skelPath);
        const size_t slash = norm.find_last_of('\\');
        CharString name = (slash != CharString::npos) ? norm.substr(slash + 1) : norm;
        const CharString suffix = ".skeleton.bin";
        if (name.size() > suffix.size() &&
            name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
            name.resize(name.size() - suffix.size());
        } else {
            const size_t dot = name.find_last_of('.');
            if (dot != CharString::npos) {
                name.resize(dot);
            }
        }
        return SanitizeAnimFileName(name);
    }

    static bool ExportFaceFxCompanionAudio(const MetroFaceFX* fx,
                                           size_t faceFxAnimIdx,
                                           const CharString& preferredLang,
                                           const ExtractionOptions& opts,
                                           const fs::path& fbxOutPath,
                                           ExtractionResult& res,
                                           size_t curStep,
                                           size_t totalSteps) {
        if (!fx || !fx->IsLoaded() || faceFxAnimIdx >= fx->GetNumAnims()) {
            return false;
        }
        const FaceFXAnimInfo& info = fx->GetAnimInfo(faceFxAnimIdx);
        CharString resolvedVfs;
        const MyHandle audioHandle = MetroFaceFX::ResolveAudioHandle(info.groupName, info.animName, preferredLang, &resolvedVfs);
        if (audioHandle == kInvalidHandle) {
            const CharString warn = "FaceFX audio not found for '" + info.groupName + "/" + info.animName + "'";
            res.warnings.push_back(warn);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Finalizing, info.animName, "WARN", warn, LogLevel::Warning);
            return false;
        }

        MemStream stream = MetroFileSystem::Get().OpenFileStream(audioHandle);
        if (!stream) {
            const CharString warn = "Failed to open FaceFX audio stream: " + resolvedVfs;
            res.warnings.push_back(warn);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Finalizing, info.animName, "WARN", warn, LogLevel::Warning);
            return false;
        }

        MetroSound sound;
        if (!sound.LoadFromData(stream)) {
            const CharString warn = "Failed to decode FaceFX audio: " + resolvedVfs;
            res.warnings.push_back(warn);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Finalizing, info.animName, "WARN", warn, LogLevel::Warning);
            return false;
        }

        fs::path audioPath = fbxOutPath;
        audioPath.replace_extension(opts.sndSaveAsOgg ? ".ogg" : ".wav");
        SoundExportOptions fxWavOpts = opts.sndWavOptions;
        fxWavOpts.trimSilence = false; // Never shift FaceFX audio start timing relative to lip-sync keyframes
        const bool ok = opts.sndSaveAsOgg ? sound.SaveAsOGG(audioPath) : sound.SaveAsWAV(audioPath, fxWavOpts);
        if (!ok) {
            const CharString warn = "Failed to save FaceFX audio file: " + audioPath.u8string();
            res.warnings.push_back(warn);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Finalizing, audioPath.filename().u8string(), "WARN", warn, LogLevel::Warning);
            return false;
        }

        res.writtenFiles.push_back(audioPath);
        EmitProgress(opts, curStep, totalSteps, ExtractionStage::Finalizing, audioPath.filename().u8string(), "AUDIO",
            "FaceFX voice audio: " + audioPath.filename().u8string());
        return true;
    }

    struct SeparateAnimTaskPlan {
        MyArray<FbxAnimClipTask> sharedTasks; // Pure neutral bind pose (_anims_<skel>/ + _face/ with DeltaRetargetFace)
        MyArray<FbxAnimClipTask> localTasks;  // Model-specific Chunk 34 substs or non-dedup separate files
        fs::path                 sharedSkelDir;
        size_t                   skippedExistingShared = 0;
        size_t                   skippedStaticOtherFace = 0;
    };

    static void BuildSeparateAnimTasksForModel(const MetroModel& mdl,
                                               const MyArray<size_t>& motionIndices,
                                               const fs::path& modelOutPath,
                                               const AnimPackagingMode effectivePkg,
                                               const bool applyChunk34Subst,
                                               const bool canDedupShared,
                                               const fs::path& sharedRoot,
                                               const bool forceSharedOnly,
                                               const bool skipExistingOnDisk,
                                               ExtractionResult& res,
                                               SeparateAnimTaskPlan& outPlan) {
        outPlan = SeparateAnimTaskPlan{};
        const CharString skelPath = mdl.GetSkeletonPath();
        const bool useShared = (canDedupShared || forceSharedOnly) && !skelPath.empty() && !sharedRoot.empty();
        if (useShared) {
            outPlan.sharedSkelDir = sharedRoot / ("_anims_" + MakeSkeletonAnimsFolderStem(skelPath));
        }
        const fs::path sharedFaceDir = outPlan.sharedSkelDir / "_face";
        const fs::path modelSubDir = modelOutPath.empty()
            ? fs::path()
            : (modelOutPath.parent_path() / (modelOutPath.stem().wstring() + L"_anims"));

        MyArray<CharString> usedLocalNames;
        MyArray<CharString> usedSharedBodyNames;
        MyArray<CharString> usedSharedFaceNames;

        auto makeUniquePath = [](const fs::path& dir, const CharString& baseName, MyArray<CharString>& usedNames) -> fs::path {
            CharString candidate = baseName;
            CharString lowerCand = ToLowerAsciiExt(candidate);
            int suffix = 2;
            while (ContainsString(usedNames, lowerCand)) {
                candidate = baseName + "_" + std::to_string(suffix++);
                lowerCand = ToLowerAsciiExt(candidate);
            }
            usedNames.push_back(lowerCand);
            return dir / fs::u8path(candidate + ".fbx");
        };

        for (size_t motionIdx : motionIndices) {
            if (motionIdx >= mdl.GetNumMotions()) continue;

            const CharString clipName = mdl.GetMotionName(motionIdx);
            const CharString clipPath = mdl.GetMotionPath(motionIdx);
            const CharString safeClip = SanitizeAnimFileName(clipName);
            const bool isModelSpecificSubst = !forceSharedOnly && applyChunk34Subst &&
                                              (mdl.ResolveMotionSubstIndex(motionIdx) != motionIdx);

            if (useShared && !isModelSpecificSubst) {
                const bool isFacial = MetroModel::IsFacialMotionName(clipName, clipPath);
                if (isFacial) {
                    const bool isStaticOtherNpcFace =
                        (mdl.GetMotionCategory(motionIdx) == MetroMotionCategory::FaceOtherCharacter) &&
                        !mdl.IsMotionDelta(motionIdx) &&
                        (mdl.GetMotionDuration(motionIdx) <= (1.0f / 29.0f));
                    if (isStaticOtherNpcFace) {
                        ++outPlan.skippedStaticOtherFace;
                        continue;
                    }
                }

                const fs::path& targetDir = isFacial ? sharedFaceDir : outPlan.sharedSkelDir;
                const fs::path animPath = makeUniquePath(targetDir, safeClip, isFacial ? usedSharedFaceNames : usedSharedBodyNames);

                if (skipExistingOnDisk) {
                    std::error_code fEc;
                    if (fs::exists(animPath, fEc) && fs::file_size(animPath, fEc) > 0) {
                        ++outPlan.skippedExistingShared;
                        continue;
                    }
                }

                CharString sdErr;
                if (!EnsureDirectoryReady(targetDir, sdErr)) {
                    RecordError(res, sdErr);
                    continue;
                }

                FbxAnimClipTask task;
                task.motionIdx = motionIdx;
                const bool useDeltaFace = isFacial && (mdl.IsMotionDelta(motionIdx) || mdl.GetMotionDuration(motionIdx) > (1.0f / 29.0f));
                task.partitionModeOverride = scast<int>(useDeltaFace ? AnimPartitionMode::DeltaRetargetFace : AnimPartitionMode::AutoEngine);
                task.applyBaseFaceOverride = 0; // Pure neutral skeleton bind pose for cross-character sharing
                task.outPath = animPath;
                task.displayName = isFacial ? ("_face/" + animPath.filename().u8string()) : animPath.filename().u8string();
                outPlan.sharedTasks.push_back(std::move(task));
            } else {
                fs::path animPath;
                if (effectivePkg == AnimPackagingMode::SeparateSubfolder && !modelSubDir.empty()) {
                    CharString subErr;
                    if (!EnsureDirectoryReady(modelSubDir, subErr)) {
                        RecordError(res, subErr);
                        continue;
                    }
                    animPath = makeUniquePath(modelSubDir, safeClip, usedLocalNames);
                } else {
                    const fs::path parentDir = modelOutPath.empty() ? sharedRoot : modelOutPath.parent_path();
                    const CharString prefixed = modelOutPath.empty()
                        ? safeClip
                        : (modelOutPath.stem().u8string() + "@" + safeClip);
                    CharString subErr;
                    if (!EnsureDirectoryReady(parentDir, subErr)) {
                        RecordError(res, subErr);
                        continue;
                    }
                    animPath = makeUniquePath(parentDir, prefixed, usedLocalNames);
                }

                FbxAnimClipTask task;
                task.motionIdx = motionIdx;
                task.outPath = animPath;
                task.displayName = animPath.filename().u8string();
                outPlan.localTasks.push_back(std::move(task));
            }
        }
    }

} // namespace

ExtractionOptions ExtractionOptions::FromSettings(const MEXSettings& s) {
    ExtractionOptions opts;
    opts.mdlSaveAsObj = (s.extraction.modelFormat == MEXSettings::Extraction::MdlFormat::Obj);
    opts.mdlSaveAsFbx = (s.extraction.modelFormat == MEXSettings::Extraction::MdlFormat::Fbx);
    opts.mdlSaveWithAnims = s.extraction.modelSaveWithAnims;
    opts.mdlAnimsSeparate = (s.extraction.animPackagingMode != AnimPackagingMode::EmbeddedInModelFbx);
    opts.mdlSaveWithTextures = s.extraction.modelSaveWithTextures;
    opts.mdlExcludeCollision = s.extraction.modelExcludeCollision;
    opts.mdlSaveSurfaceSet = s.extraction.modelSaveSurfaceSet;
    opts.mdlSaveLods = s.extraction.modelSaveLods;
    opts.mdlScaleMode = s.extraction.modelScaleMode;
    opts.mdlRelativeTexPaths = s.extraction.modelRelativeTexPaths;
    opts.mdlExportLocators = s.extraction.modelExportLocators;
    opts.mdlExportUv1AndVao = s.extraction.modelExportUv1AndVao;
    opts.mdlBakePoseToObj = s.extraction.modelBakePoseToObj;
    opts.mdlApplyBaseFacePose = s.extraction.modelApplyBaseFacePose;
    opts.mdlBakedPose = nullptr;

    opts.txSaveAsDds = (s.extraction.textureFormat == MEXSettings::Extraction::TexFormat::Dds ||
                        s.extraction.textureFormat == MEXSettings::Extraction::TexFormat::LegacyDds);
    opts.txUseBC3 = (s.extraction.textureFormat == MEXSettings::Extraction::TexFormat::LegacyDds);
    opts.txSaveAsTga = (s.extraction.textureFormat == MEXSettings::Extraction::TexFormat::Tga);
    opts.txSaveAsPng = (s.extraction.textureFormat == MEXSettings::Extraction::TexFormat::Png);
    opts.txExportAllMips = s.extraction.textureExportAllMips;
    opts.txExportSelectedMipOnly = s.extraction.textureExportSelectedMipOnly;
    opts.txExportFallbackLowerMip = s.extraction.textureExportFallbackLowerMip;
    opts.txBumpMode = s.extraction.bumpExportMode;
    opts.txNormalConvention = s.extraction.normalMapConvention;
    opts.txRoughnessFormula = s.extraction.roughnessFormula;
    opts.txNormalStrengthPct = s.extraction.bumpNormalStrengthPct;
    opts.txPbrRoughness = s.extraction.pbrExportRoughness;
    opts.txPbrSpecular = s.extraction.pbrExportSpecular;
    opts.txPbrHeight = s.extraction.pbrExportHeight;
    opts.txMipPolicy.globalTargetDim = (s.ui.textureMipGlobalTarget > 0) ? scast<size_t>(s.ui.textureMipGlobalTarget) : 0;
    opts.txMipPolicy.missingTierFallbackDim = (s.ui.textureMipMissingFallback > 0) ? scast<size_t>(s.ui.textureMipMissingFallback) : 0;
    opts.txMipPolicy.syncBumpWithAlbedo = s.ui.textureMipSyncBump;

    opts.sndSaveAsOgg = (s.extraction.soundFormat == MEXSettings::Extraction::SndFormat::Ogg);
    opts.sndSaveAsWav = (s.extraction.soundFormat == MEXSettings::Extraction::SndFormat::Wav);
    opts.sndWavOptions = s.BuildSoundExportOptions();
    opts.rawExportIncludeTextures = s.extraction.rawExportIncludeTextures;
    opts.folderSkipAuxMeshFiles = s.extraction.folderSkipAuxMeshFiles;
    opts.folderAttachmentsMode = s.extraction.folderAttachmentsMode;
    opts.preserveArchivePaths = s.extraction.preserveArchivePaths;
    opts.exportMaxThreads = s.extraction.exportMaxThreads;

    opts.animSelectionPolicy = s.extraction.animSelectionPolicy;
    opts.animClipContentFilter = s.extraction.animClipContentFilter;
    opts.animPackagingMode = s.extraction.animPackagingMode;
    opts.animAutoAllMaxThreshold = (s.extraction.animAutoAllMaxThreshold > 0)
        ? scast<size_t>(s.extraction.animAutoAllMaxThreshold) : 150u;
    opts.folderDeduplicateSkeletonAnims = s.extraction.folderDeduplicateSkeletonAnims;
    opts.animInheritViewportLayers = s.extraction.animInheritViewportLayers;
    opts.animLayers = s.BuildDefaultAnimLayerConfig();
    return opts;
}

MyArray<size_t> ExtractionService::ResolveModelMotionIndices(const MetroModel* mdl,
                                                             const ExtractionOptions& opts,
                                                             bool* outNeedsPromptOrSkipped,
                                                             CharString* outReason) {
    if (outNeedsPromptOrSkipped) *outNeedsPromptOrSkipped = false;
    if (outReason) outReason->clear();

    MyArray<size_t> resolved;
    if (!mdl || mdl->GetNumMotions() == 0) {
        return resolved;
    }

    const size_t numMotions = mdl->GetNumMotions();
    auto pushUniqueValid = [&](const MyArray<size_t>& src) {
        MyArray<uint8_t> seen(numMotions, 0u);
        for (size_t idx : src) {
            if (idx < numMotions && !seen[idx]) {
                seen[idx] = 1u;
                resolved.push_back(idx);
            }
        }
    };

    // 1. Explicit per-model selection (e.g. chosen in DlgMotionSelector or passed by caller) always wins.
    if (!opts.explicitMotionIndices.empty()) {
        pushUniqueValid(opts.explicitMotionIndices);
    } else {
        switch (opts.animSelectionPolicy) {
            case AnimSelectionPolicy::CurrentOnly: {
                if (opts.activeViewportMotionIdx < numMotions) {
                    resolved.push_back(opts.activeViewportMotionIdx);
                } else if (outReason) {
                    *outReason = "CurrentOnly policy: no active motion selected in viewport";
                }
            } break;

            case AnimSelectionPolicy::InspectorFiltered: {
                pushUniqueValid(opts.inspectorFilteredMotionIndices);
                if (resolved.empty() && opts.activeViewportMotionIdx < numMotions) {
                    resolved.push_back(opts.activeViewportMotionIdx);
                }
                if (resolved.empty() && outReason) {
                    *outReason = "InspectorFiltered policy: no motions matched current filter";
                }
            } break;

            case AnimSelectionPolicy::AllSkeletonClips: {
                resolved.reserve(numMotions);
                for (size_t i = 0; i < numMotions; ++i) {
                    resolved.push_back(i);
                }
            } break;

            case AnimSelectionPolicy::AskEveryTime: {
                if (outNeedsPromptOrSkipped) *outNeedsPromptOrSkipped = true;
                if (outReason) {
                    *outReason = "AskEveryTime policy: no explicit clip selection provided — animations skipped";
                }
            } break;

            case AnimSelectionPolicy::SkeletonProfile:
            default: {
                const SkeletonMotionProfile* profile = MEXSettings::Get().FindSkeletonMotionProfile(mdl->GetSkeletonPath());
                if (profile && !profile->IsEmpty()) {
                    resolved = profile->ResolveIndices(mdl);
                    if (resolved.empty() && outReason) {
                        *outReason = "Skeleton profile matched 0 clips for " + mdl->GetSkeletonPath();
                    }
                } else if (numMotions <= opts.animAutoAllMaxThreshold) {
                    resolved.reserve(numMotions);
                    for (size_t i = 0; i < numMotions; ++i) {
                        resolved.push_back(i);
                    }
                } else {
                    if (outNeedsPromptOrSkipped) *outNeedsPromptOrSkipped = true;
                    if (outReason) {
                        *outReason = "Skeleton '" + MakeSkeletonAnimsFolderStem(mdl->GetSkeletonPath()) +
                                     "' has " + std::to_string(numMotions) + " clips (> " +
                                     std::to_string(opts.animAutoAllMaxThreshold) +
                                     ") and no saved skeleton profile — animations skipped";
                    }
                }
            } break;
        }
    }

    // Apply clip content filter (BodyOnly / FaceOnly) when active
    if (opts.animClipContentFilter != AnimClipContentFilter::All && !resolved.empty()) {
        MyArray<size_t> filtered;
        filtered.reserve(resolved.size());
        for (size_t idx : resolved) {
            if (idx >= numMotions) continue;
            const bool isFace = MetroModel::IsFacialMotionName(mdl->GetMotionName(idx), mdl->GetMotionPath(idx));
            if (opts.animClipContentFilter == AnimClipContentFilter::BodyOnly && isFace) continue;
            if (opts.animClipContentFilter == AnimClipContentFilter::FaceOnly && !isFace) continue;
            filtered.push_back(idx);
        }
        resolved.swap(filtered);
    }

    return resolved;
}

CharString ExtractionService::FormatOptionsAuditSummary(const ExtractionOptions& opts) {
    if (opts.raw) {
        return CharString("RAW (без конвертации) · Текстуры: ") + (opts.rawExportIncludeTextures ? "ВКЛ" : "ВЫКЛ");
    }

    CharString out;
    // Model format & scale
    out += opts.mdlSaveAsObj ? "OBJ" : "FBX";
    switch (opts.mdlScaleMode) {
        case ModelScaleMode::Meters:      out += " (1:1 м)"; break;
        case ModelScaleMode::Centimeters: out += " (см x100)"; break;
        case ModelScaleMode::Legacy10x:   out += " (Legacy x10)"; break;
    }

    // Animations
    if (!opts.mdlSaveAsObj) {
        if (opts.mdlSaveWithAnims) {
            AnimPackagingMode pkg = opts.animPackagingMode;
            if (opts.mdlAnimsSeparate && pkg == AnimPackagingMode::EmbeddedInModelFbx) {
                pkg = AnimPackagingMode::SeparateFilesNextToModel;
            }
            const char* polStr = "SkeletonProfile";
            switch (opts.animSelectionPolicy) {
                case AnimSelectionPolicy::CurrentOnly:       polStr = "CurrentOnly"; break;
                case AnimSelectionPolicy::InspectorFiltered: polStr = "InspectorFiltered"; break;
                case AnimSelectionPolicy::AllSkeletonClips:  polStr = "AllSkeletonClips"; break;
                case AnimSelectionPolicy::AskEveryTime:      polStr = "AskEveryTime"; break;
                case AnimSelectionPolicy::SkeletonProfile:   polStr = "SkeletonProfile"; break;
            }
            const char* pkgStr = "EmbeddedInModelFbx";
            switch (pkg) {
                case AnimPackagingMode::EmbeddedInModelFbx:       pkgStr = "EmbeddedInFBX"; break;
                case AnimPackagingMode::SeparateFilesNextToModel: pkgStr = "SeparateFiles"; break;
                case AnimPackagingMode::SeparateSubfolder:        pkgStr = "SeparateSubfolder"; break;
            }
            out += CharString(" · Аним: ВКЛ (") + polStr + " / " + pkgStr;
            if (opts.animClipContentFilter == AnimClipContentFilter::BodyOnly) out += ", BodyOnly";
            else if (opts.animClipContentFilter == AnimClipContentFilter::FaceOnly) out += ", FaceOnly";
            if (opts.batch || !opts.sharedAnimsRootOverride.empty()) {
                out += opts.folderDeduplicateSkeletonAnims ? ", дедуп=ВКЛ" : ", дедуп=ВЫКЛ";
            }
            out += ")";
        } else {
            out += " · Аним: ВЫКЛ";
        }
    }
    if (opts.preserveArchivePaths) {
        out += " · Пути архива: ВКЛ";
    }

    // Textures & PBR
    if (opts.mdlSaveWithTextures) {
        const char* fmtStr = opts.txSaveAsDds ? "DDS" : (opts.txSaveAsPng ? "PNG" : "TGA");
        const char* bumpStr = "Normal+PBR";
        if (opts.txBumpMode == BumpExportMode::RawOnly) bumpStr = "RawBump";
        else if (opts.txBumpMode == BumpExportMode::NormalOnly) bumpStr = "NormalOnly";
        out += CharString(" · Текстуры: ") + fmtStr + " (" + bumpStr;
        if (opts.txBumpMode == BumpExportMode::NormalAndPbr) {
            CharString maps;
            if (opts.txPbrRoughness) maps += "R";
            if (opts.txPbrSpecular)  maps += (maps.empty() ? "S" : "+S");
            if (opts.txPbrHeight)    maps += (maps.empty() ? "H" : "+H");
            if (!maps.empty()) out += " " + maps;
        }
        if (opts.mdlSaveSurfaceSet) out += ", SurfaceSet";
        if (opts.txExportAllMips) out += ", AllMips";
        else if (opts.txExportSelectedMipOnly) out += ", SelectedMip";
        out += ")";
    } else {
        out += " · Текстуры: ВЫКЛ";
    }

    // Attachments / LODs / Aux
    if (opts.batch || opts.folderAttachmentsMode != FolderAttachmentsMode::Off) {
        const char* attStr = "ВЫКЛ";
        if (opts.folderAttachmentsMode == FolderAttachmentsMode::ViewportOrDefault) attStr = "Вьюпорт/Штатные";
        else if (opts.folderAttachmentsMode == FolderAttachmentsMode::CanonicalDefault) attStr = "Базовые";
        else if (opts.folderAttachmentsMode == FolderAttachmentsMode::AllCompatible) attStr = "Все";
        out += CharString(" · Аттачи: ") + attStr;
        if (opts.batch) {
            out += opts.folderSkipAuxMeshFiles ? " · Пропуск .mesh: ВКЛ" : " · Пропуск .mesh: ВЫКЛ";
        }
    }
    if (opts.mdlSaveLods) out += " · LODs: ВКЛ";
    if (opts.mdlExportUv1AndVao) out += " · UV1/VAO";
    if (opts.mdlExportLocators) out += " · Локаторы";
    const size_t nThreads = ResolveExportThreadCount(opts.exportMaxThreads);
    const size_t nFbxW = ResolveFbxWorkerProcessCount(opts.exportMaxThreads);
    out += " · Потоки: " + std::to_string(nThreads) + "/FBX:" + std::to_string(nFbxW);
    return out;
}

CharString ExtractionService::MakeFileOutputName(MyHandle file, const ExtractionOptions& opts) {
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    CharString name = mfs.GetName(file);
    if (name.empty()) {
        return name;
    }

    switch (opts.type) {
        case MetroAssetType::Texture: {
            const CharString::size_type dotPos = name.find_last_of('.');
            CharString stem = (dotPos != CharString::npos) ? name.substr(0, dotPos) : name;
            const CharString ext = GetOutputTextureExtension(opts, false);

            if (opts.txBumpMode != BumpExportMode::RawOnly) {
                const CharString relKey = ExtractVfsTextureRelativeKey(mfs.GetFullPath(file));
                const MetroTextureInfo* mti = relKey.empty()
                    ? nullptr
                    : MetroTexturesDatabase::Get().GetInfoByName(relKey);
                if (BumpMapConverter::LooksLikeBumpNameOrMetadata(relKey.empty() ? stem : relKey, mti, false)) {
                    stem = BumpMapConverter::MakeDerivedStem(stem, DerivedMapRole::Normal);
                }
            }
            name = stem + ext;
        } break;

        case MetroAssetType::Model: {
            const CharString::size_type dotPos = name.find_last_of('.');
            if (dotPos != CharString::npos) {
                const size_t replaceLen = name.size() - dotPos;
                if (opts.mdlSaveAsObj) {
                    name = name.replace(dotPos, replaceLen, ".obj");
                } else {
                    name = name.replace(dotPos, replaceLen, ".fbx");
                }
            }
        } break;

        case MetroAssetType::Sound: {
            if (name.size() >= 3) {
                if (opts.sndSaveAsOgg) {
                    name[name.size() - 3] = 'o';
                    name[name.size() - 2] = 'g';
                    name[name.size() - 1] = 'g';
                } else {
                    name[name.size() - 3] = 'w';
                    name[name.size() - 2] = 'a';
                    name[name.size() - 1] = 'v';
                }
            }
        } break;

        case MetroAssetType::Localization: {
            if (name.size() >= 3) {
                name[name.size() - 3] = 'x';
                name[name.size() - 2] = 'm';
                name[name.size() - 1] = 'l';
            }
        } break;

        default:
            break;
    }

    return name;
}

ExtractionResult ExtractionService::ExtractRawFile(const ExtractionOptions& opts, const fs::path& outPath) {
    ExtractionResult res;
    if (outPath.empty() || opts.file == kInvalidHandle) {
        RecordError(res, "Invalid file handle or output path");
        return res;
    }

    const CharString outFileName = outPath.filename().u8string();
    if (!EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    CharString dirErr;
    if (outPath.has_parent_path() && !EnsureDirectoryReady(outPath.parent_path(), dirErr)) {
        RecordError(res, dirErr);
        EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName, "ERR", dirErr, LogLevel::Error);
        return res;
    }

    MemStream stream = MetroFileSystem::Get().OpenFileStream(opts.file);
    if (!stream) {
        RecordError(res, "Failed to open VFS file stream: " + outFileName);
        EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    if (!EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    std::ofstream file(outPath, std::ofstream::binary);
    if (!file.good()) {
        RecordError(res, "Failed to create output file: " + outPath.u8string());
        EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    const bool hasCustomLength = opts.customLength != kInvalidValue;
    const bool hasCustomOffset = opts.customOffset != kInvalidValue;

    size_t lengthToWrite = hasCustomLength ? opts.customLength : stream.Remains();
    if (hasCustomOffset) {
        stream.SetCursor(opts.customOffset);
        if (!hasCustomLength) {
            lengthToWrite = stream.Length() - opts.customOffset;
        }
    }

    if (lengthToWrite > stream.Remains()) {
        lengthToWrite = stream.Remains();
    }

    file.write(rcast<const char*>(stream.GetDataAtCursor()), scast<std::streamsize>(lengthToWrite));
    file.flush();
    if (!file.good()) {
        file.close();
        RecordError(res, "Failed while writing output file: " + outPath.u8string());
        EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }
    file.close();

    res.ok = true;
    res.filesProcessed = 1;
    res.writtenFiles.push_back(outPath);
    EmitProgress(opts, 2, 2, ExtractionStage::Finalizing, outFileName, "OK",
        outFileName + " (" + std::to_string((lengthToWrite + 1023) / 1024) + " KB)");
    return res;
}

ExtractionResult ExtractionService::ExtractTexture(const ExtractionOptions& opts, const fs::path& outPath) {
    ExtractionResult res;
    if (outPath.empty() || opts.file == kInvalidHandle) {
        RecordError(res, "Invalid texture handle or output path");
        return res;
    }

    const CharString outFileName = outPath.filename().u8string();
    if (!EmitProgress(opts, 0, 3, ExtractionStage::Preparing, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    const fs::path folderPath = outPath.has_parent_path() ? outPath.parent_path() : fs::path(".");
    CharString dirErr;
    if (!EnsureDirectoryReady(folderPath, dirErr)) {
        RecordError(res, dirErr);
        EmitProgress(opts, 0, 3, ExtractionStage::Preparing, outFileName, "ERR", dirErr, LogLevel::Error);
        return res;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const CharString fullPath = mfs.GetFullPath(opts.file);
    const CharString relKey = ExtractVfsTextureRelativeKey(fullPath);

    if (!EmitProgress(opts, 1, 3, ExtractionStage::Textures, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    if (!relKey.empty()) {
        const TextureTierInventory inv = TextureMipResolver::ProbeInventory(mfs, relKey);
        if (inv.existsInVfs) {
            const CharString baseStem = fs::path(inv.sourceName).filename().u8string();

            // Mode 1: Export all mipmaps into outPath's parent directory
            if (opts.txExportAllMips) {
                TextureSaveHelper(folderPath, opts, relKey, false, 0, res.writtenFiles, false, false);
                res.filesProcessed = res.writtenFiles.size();
                res.ok = !res.writtenFiles.empty();
                if (!res.ok) {
                    RecordError(res, "Failed to export texture mip tiers: " + outPath.u8string());
                    EmitProgress(opts, 2, 3, ExtractionStage::Textures, outFileName, "ERR", res.error, LogLevel::Error);
                } else {
                    EmitProgress(opts, 3, 3, ExtractionStage::Finalizing, outFileName, "OK",
                        baseStem + " (" + std::to_string(res.writtenFiles.size()) + " mip/PBR files)");
                }
                return res;
            }

            // Mode 2: Export selected mipmap via active TextureMipPolicy (with optional fallback)
            if (opts.txExportSelectedMipOnly) {
                const size_t clickedDim = DetectFileTierDim(mfs.GetName(opts.file));
                TextureMipPolicy effPolicy = opts.txMipPolicy;
                if (effPolicy.globalTargetDim == 0 && clickedDim > 0) {
                    effPolicy.globalTargetDim = clickedDim;
                }
                const ResolvedTextureMip resolved = TextureMipResolver::Resolve(inv, effPolicy, 0);
                if (resolved.source == MipResolveSource::MissingInVfs || resolved.loadFileHandle == kInvalidHandle) {
                    RecordError(res, "Selected mipmap tier not available in VFS: " + baseStem);
                    EmitProgress(opts, 2, 3, ExtractionStage::Textures, outFileName, "ERR", res.error, LogLevel::Error);
                    return res;
                }
                if (!opts.txExportFallbackLowerMip && resolved.lackedGlobalTarget && resolved.source == MipResolveSource::MissingFallback) {
                    res.ok = true;
                    res.filesProcessed = 0;
                    res.skippedCount = 1;
                    EmitProgress(opts, 3, 3, ExtractionStage::Finalizing, outFileName, "SKIP",
                        baseStem + " (lower mip fallback disabled)");
                    return res;
                }
                MetroTexture stitched;
                if (!TextureMipResolver::LoadStitchedTexture(mfs, inv, resolved, stitched)) {
                    RecordError(res, "Failed to decode stitched Metro texture: " + baseStem);
                    EmitProgress(opts, 2, 3, ExtractionStage::Textures, outFileName, "ERR", res.error, LogLevel::Error);
                    return res;
                }
                const bool saved = SaveResolvedTextureOrBump(
                    stitched, resolved.mipOffsetInFile, folderPath, baseStem, "", relKey,
                    false, false, opts, false, res.writtenFiles, &outPath);
                res.filesProcessed = res.writtenFiles.size();
                res.ok = saved && !res.writtenFiles.empty();
                if (!res.ok) {
                    RecordError(res, "Failed to write texture output: " + outPath.u8string());
                    EmitProgress(opts, 2, 3, ExtractionStage::Textures, outFileName, "ERR", res.error, LogLevel::Error);
                } else {
                    EmitProgress(opts, 3, 3, ExtractionStage::Finalizing, outFileName,
                        res.writtenFiles.size() > 1 ? "PBR" : "OK",
                        outFileName + " (" + std::to_string(res.writtenFiles.size()) + " file(s))");
                }
                return res;
            }

            // Mode 3 (Default): Anchor at clicked file's resolution (or max) AND stitch lower mips for full DDS mip chains
            const size_t clickedDim = DetectFileTierDim(mfs.GetName(opts.file));
            TextureMipPolicy singlePolicy;
            singlePolicy.globalTargetDim = clickedDim;
            singlePolicy.missingTierFallbackDim = 0;
            const ResolvedTextureMip resolved = TextureMipResolver::Resolve(inv, singlePolicy, 0);
            if (resolved.loadFileHandle != kInvalidHandle) {
                MetroTexture stitched;
                if (TextureMipResolver::LoadStitchedTexture(mfs, inv, resolved, stitched)) {
                    const bool saved = SaveResolvedTextureOrBump(
                        stitched, resolved.mipOffsetInFile, folderPath, baseStem, "", relKey,
                        false, false, opts, false, res.writtenFiles, &outPath);
                    res.filesProcessed = res.writtenFiles.size();
                    res.ok = saved && !res.writtenFiles.empty();
                    if (!res.ok) {
                        RecordError(res, "Failed to write texture output: " + outPath.u8string());
                        EmitProgress(opts, 2, 3, ExtractionStage::Textures, outFileName, "ERR", res.error, LogLevel::Error);
                    } else {
                        EmitProgress(opts, 3, 3, ExtractionStage::Finalizing, outFileName,
                            res.writtenFiles.size() > 1 ? "PBR" : "OK",
                            outFileName + " (" + std::to_string(res.writtenFiles.size()) + " file(s))");
                    }
                    return res;
                }
            }
        }
    }

    // Fallback for standalone textures outside content\textures\ or non-standard names
    MemStream stream = mfs.OpenFileStream(opts.file);
    if (!stream) {
        RecordError(res, "Failed to open texture stream: " + outFileName);
        EmitProgress(opts, 2, 3, ExtractionStage::Textures, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    MetroTexture texture;
    if (!texture.LoadFromData(stream, opts.file)) {
        RecordError(res, "Failed to decode Metro texture: " + outFileName);
        EmitProgress(opts, 2, 3, ExtractionStage::Textures, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    const CharString fallbackStem = outPath.stem().u8string();
    const bool saved = SaveResolvedTextureOrBump(
        texture, 0, folderPath, fallbackStem, "", relKey,
        false, false, opts, false, res.writtenFiles, &outPath);
    if (!saved || res.writtenFiles.empty()) {
        RecordError(res, "Failed to write texture output: " + outPath.u8string());
        EmitProgress(opts, 2, 3, ExtractionStage::Textures, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    res.ok = true;
    res.filesProcessed = res.writtenFiles.size();
    EmitProgress(opts, 3, 3, ExtractionStage::Finalizing, outFileName, "OK",
        outFileName + " (" + std::to_string(res.writtenFiles.size()) + " file(s))");
    return res;
}

ExtractionResult ExtractionService::ExtractSurfaceSet(const ExtractionOptions& opts,
                                                      const MetroSurfaceDescription& surface,
                                                      const fs::path& outFolder) {
    ExtractionResult res;
    if (outFolder.empty()) {
        RecordError(res, "Output folder is empty");
        return res;
    }

    CharString dirErr;
    if (!EnsureDirectoryReady(outFolder, dirErr)) {
        RecordError(res, dirErr);
        EmitProgress(opts, 0, 1, ExtractionStage::Preparing, outFolder.u8string(), "ERR", dirErr, LogLevel::Error);
        return res;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    ExtractionOptions setCtx = opts;
    setCtx.type = MetroAssetType::Texture;
    setCtx.progressEventCb = nullptr;

    struct SlotSpec {
        CharString path;
        bool isBump;
        bool isAlbedo;
        const char* label;
    };
    MyArray<SlotSpec> slots;
    if (!surface.albedoPath.empty())    slots.push_back({ surface.albedoPath, false, true, "albedo" });
    if (!surface.bumpPath.empty())      slots.push_back({ surface.bumpPath, true, false, "bump/PBR" });
    if (!surface.normalmapPath.empty()) slots.push_back({ surface.normalmapPath, false, false, "normal" });
    if (!surface.detailPath.empty())    slots.push_back({ surface.detailPath, false, false, "detail" });

    const size_t totalSteps = (std::max)(scast<size_t>(1), slots.size());
    if (!EmitProgress(opts, 0, totalSteps, ExtractionStage::Preparing, "Surface set (" + std::to_string(slots.size()) + " maps)")) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    const bool hasNativeNormal = !surface.normalmapPath.empty() && mfs.FindFile(surface.normalmapPath) != kInvalidHandle;
    size_t albedoOverride = 0;

    for (size_t idx = 0; idx < slots.size(); ++idx) {
        const SlotSpec& sl = slots[idx];
        const CharString shortName = fs::path(sl.path).filename().u8string();
        if (!EmitProgress(opts, idx, totalSteps, ExtractionStage::Textures, shortName + " (" + sl.label + ")")) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }

        const size_t beforeCnt = res.writtenFiles.size();
        const CharString relKey = ExtractVfsTextureRelativeKey(sl.path);
        if (!relKey.empty()) {
            if (sl.isAlbedo) {
                albedoOverride = setCtx.txMipPolicy.GetOverride(relKey);
            }
            const size_t inherited = (sl.isBump && setCtx.txMipPolicy.syncBumpWithAlbedo) ? albedoOverride : 0;
            TextureSaveHelper(outFolder, setCtx, relKey, false, inherited, res.writtenFiles, sl.isBump, sl.isBump && hasNativeNormal);
        } else {
            const MyHandle file = mfs.FindFile(sl.path);
            if (file != kInvalidHandle) {
                setCtx.file = file;
                CharString nameWithExt = MakeFileOutputName(file, setCtx);
                ExtractionResult sub = ExtractTexture(setCtx, outFolder / nameWithExt);
                if (sub.ok) {
                    res.writtenFiles.insert(res.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
                } else if (!sub.error.empty()) {
                    RecordError(res, sub.error);
                    EmitProgress(opts, idx + 1, totalSteps, ExtractionStage::Textures, shortName, "ERR", sub.error, LogLevel::Error);
                }
            }
        }

        const size_t added = res.writtenFiles.size() - beforeCnt;
        if (added > 0) {
            EmitProgress(opts, idx + 1, totalSteps, ExtractionStage::Textures, shortName,
                sl.isBump ? "PBR" : "OK",
                shortName + " -> " + std::to_string(added) + " map(s)");
        }
    }

    res.filesProcessed = res.writtenFiles.size();
    res.ok = !res.cancelled && res.errors.empty() && !res.writtenFiles.empty();
    if (!res.ok && res.error.empty()) {
        RecordError(res, "No surface set textures were extracted (check destination write permissions)");
    }
    if (res.ok) {
        EmitProgress(opts, totalSteps, totalSteps, ExtractionStage::Finalizing, "Surface set complete", "OK",
            "Saved " + std::to_string(res.writtenFiles.size()) + " surface map(s)");
    }
    return res;
}

void ExtractionService::TextureSaveHelper(const fs::path& folderPath,
                                          const ExtractionOptions& opts,
                                          const CharString& name,
                                          const bool forceTgaFormat,
                                          const size_t inheritedOverrideDim,
                                          MyArray<fs::path>& writtenFiles,
                                          const bool referencedAsBump,
                                          const bool skipSyntheticNormal,
                                          const bool stripAlpha) {
    if (name.empty()) {
        return;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const TextureTierInventory inv = TextureMipResolver::ProbeInventory(mfs, name);
    if (!inv.existsInVfs) {
        return;
    }

    const CharString baseStem = fs::path(inv.sourceName).filename().u8string();
    if (baseStem.empty()) {
        return;
    }

    // Mode 1: Export ALL mipmaps (every native VFS tier + embedded sub-mips >=128 for standalone DDS, plus canonical base max file)
    if (opts.txExportAllMips) {
        bool wroteBase = false;
        for (const TextureVfsTier& t : inv.tiers) {
            if (IsCancelRequested(opts)) return;
            if (!t.isNativeVfsFile || t.vfsHandle == kInvalidHandle) continue;
            MemStream st = mfs.OpenFileStream(t.vfsHandle);
            if (!st) continue;
            MetroTexture tex;
            if (!tex.LoadFromData(st, t.vfsHandle)) continue;

            // For DDS exports, stitch lower VFS tiers into each native tier so e.g. _1024.dds gets a full 11-mip chain
            MetroTexture stitchedTier;
            MetroTexture* tierTexPtr = &tex;
            if (opts.txSaveAsDds && !forceTgaFormat) {
                ResolvedTextureMip tierRes;
                tierRes.effectiveDim = t.dim;
                tierRes.loadFileDim = t.dim;
                tierRes.loadFileHandle = t.vfsHandle;
                tierRes.mipOffsetInFile = 0;
                if (TextureMipResolver::LoadStitchedTexture(mfs, inv, tierRes, stitchedTier)) {
                    tierTexPtr = &stitchedTier;
                }
            }

            const CharString tierSuffix = "_" + std::to_string(t.dim);
            SaveResolvedTextureOrBump(
                *tierTexPtr, 0, folderPath, baseStem, tierSuffix, inv.sourceName,
                referencedAsBump, skipSyntheticNormal, opts, forceTgaFormat, writtenFiles, nullptr, stripAlpha);

            if (!wroteBase) {
                if (SaveResolvedTextureOrBump(
                        *tierTexPtr, 0, folderPath, baseStem, "", inv.sourceName,
                        referencedAsBump, skipSyntheticNormal, opts, forceTgaFormat, writtenFiles, nullptr, stripAlpha)) {
                    wroteBase = true;
                }
            }

            if (tex.GetNumMips() > 1) {
                size_t d = t.dim >> 1;
                for (size_t m = 1; m < tex.GetNumMips() && d >= 128; ++m, d >>= 1) {
                    if (inv.HasNativeTier(d)) continue;
                    const CharString subSuffix = "_" + std::to_string(d);
                    SaveResolvedTextureOrBump(
                        tex, m, folderPath, baseStem, subSuffix, inv.sourceName,
                        referencedAsBump, skipSyntheticNormal, opts, forceTgaFormat, writtenFiles, nullptr, stripAlpha);
                }
            }
        }
        return;
    }

    // Mode 2: Export ONLY selected mipmap (using active TextureMipPolicy + optional fallback to lower if higher missing)
    if (opts.txExportSelectedMipOnly) {
        const ResolvedTextureMip resolved = TextureMipResolver::Resolve(inv, opts.txMipPolicy, inheritedOverrideDim);
        if (resolved.source == MipResolveSource::MissingInVfs || resolved.loadFileHandle == kInvalidHandle) {
            return;
        }
        if (!opts.txExportFallbackLowerMip && resolved.lackedGlobalTarget && resolved.source == MipResolveSource::MissingFallback) {
            return;
        }
        MetroTexture tex;
        if (!TextureMipResolver::LoadStitchedTexture(mfs, inv, resolved, tex)) {
            return;
        }
        SaveResolvedTextureOrBump(
            tex, resolved.mipOffsetInFile, folderPath, baseStem, "", inv.sourceName,
            referencedAsBump, skipSyntheticNormal, opts, forceTgaFormat, writtenFiles, nullptr, stripAlpha);
        return;
    }

    // Mode 3 (Default): Export highest available stitched resolution
    TextureMipPolicy maxPolicy;
    maxPolicy.globalTargetDim = 0;
    const ResolvedTextureMip maxResolved = TextureMipResolver::Resolve(inv, maxPolicy, 0);
    if (maxResolved.loadFileHandle == kInvalidHandle) {
        return;
    }
    MetroTexture tex;
    if (!TextureMipResolver::LoadStitchedTexture(mfs, inv, maxResolved, tex)) {
        return;
    }
    SaveResolvedTextureOrBump(
        tex, 0, folderPath, baseStem, "", inv.sourceName,
        referencedAsBump, skipSyntheticNormal, opts, forceTgaFormat, writtenFiles, nullptr, stripAlpha);
}

ExtractionResult ExtractionService::ExtractModelTextures(const MetroModel* model,
                                                         const ExtractionOptions& opts,
                                                         const fs::path& outFolder) {
    ExtractionResult res;
    if (!model || outFolder.empty()) {
        RecordError(res, "Invalid model or output folder");
        return res;
    }

    CharString dirErr;
    if (!EnsureDirectoryReady(outFolder, dirErr)) {
        RecordError(res, dirErr);
        EmitProgress(opts, 0, 1, ExtractionStage::Preparing, outFolder.u8string(), "ERR", dirErr, LogLevel::Error);
        return res;
    }

    MyDict<CharString, ModelDiffuseExportIntent> diffuseIntents;
    bool hasEyeAdd = false;
    ScanModelDiffuseIntents(model, opts.mdlExcludeCollision, diffuseIntents, hasEyeAdd, &opts.txMipPolicy);

    // Pre-count unique diffuse textures for smooth progress
    MyArray<CharString> plannedUnique;
    const size_t numMeshes = model->GetNumMeshes();
    for (size_t i = 0; i < numMeshes; ++i) {
        const MetroMesh* mesh = model->GetMesh(i);
        if (!mesh || mesh->materials.empty()) continue;
        if (opts.mdlExcludeCollision && mesh->isCollision) continue;
        const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
        if (MetroModel::ClassifyShaderMaterial(shaderName).isEyeAdd) continue;
        const CharString norm = TextureMipResolver::NormalizeTextureKey(mesh->materials.front());
        if (!norm.empty() && !ContainsString(plannedUnique, norm)) {
            plannedUnique.push_back(norm);
        }
    }

    const size_t totalSteps = (std::max)(scast<size_t>(1), plannedUnique.size() + (hasEyeAdd ? 1u : 0u));
    if (!EmitProgress(opts, 0, totalSteps, ExtractionStage::Preparing,
            "Scanning model textures (" + std::to_string(plannedUnique.size()) + " materials)")) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    MyArray<CharString> seen;
    auto alreadySeen = [&](const CharString& key) -> bool {
        const CharString norm = TextureMipResolver::NormalizeTextureKey(key);
        for (const auto& s : seen) {
            if (s == norm) return true;
        }
        seen.push_back(norm);
        return false;
    };

    struct ModelTexJob {
        CharString               texName;
        CharString               shortTex;
        ModelDiffuseExportIntent intent;
        size_t                   albedoOverride = 0;
        CharString               bumpName;
        bool                     hasNativeNm = false;
        CharString               nativeNmName;
        CharString               bumpDetName;
        CharString               diffDetName;
    };

    const MetroTexturesDatabase& texDb = MetroTexturesDatabase::Get();
    MyArray<ModelTexJob> jobs;
    for (size_t i = 0; i < numMeshes; ++i) {
        const MetroMesh* mesh = model->GetMesh(i);
        if (!mesh || mesh->materials.empty()) continue;
        if (opts.mdlExcludeCollision && mesh->isCollision) continue;

        const CharString rawTex = mesh->materials.front();
        const CharString texName = opts.txMipPolicy.ResolveTextureName(rawTex);
        const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
        const MetroShaderMaterialClass cls = MetroModel::ClassifyShaderMaterial(shaderName, texName);
        if (cls.isEyeAdd) continue;

        if (texName.empty() || alreadySeen(texName)) continue;

        ModelTexJob job;
        job.texName = texName;
        job.shortTex = fs::path(texName).filename().u8string();
        job.albedoOverride = opts.txMipPolicy.GetOverride(texName);
        const CharString normKey = TextureMipResolver::NormalizeTextureKey(texName);
        const auto iit = diffuseIntents.find(normKey);
        if (iit != diffuseIntents.end()) job.intent = iit->second;

        const CharString bumpName = texDb.GetBumpName(texName);
        if (!bumpName.empty() && !alreadySeen(bumpName)) {
            job.bumpName = bumpName;
            const MetroTextureInfo* mtiBump = texDb.GetInfoByName(bumpName);
            job.hasNativeNm = (mtiBump != nullptr && !mtiBump->bump_name.empty());
            if (job.hasNativeNm && !alreadySeen(mtiBump->bump_name)) {
                job.nativeNmName = mtiBump->bump_name;
            }
            if (opts.mdlSaveSurfaceSet && mtiBump && !mtiBump->det_name.empty() && !alreadySeen(mtiBump->det_name)) {
                job.bumpDetName = mtiBump->det_name;
            }
        }
        if (opts.mdlSaveSurfaceSet) {
            const MetroTextureInfo* mti = texDb.GetInfoByName(texName);
            if (mti && !mti->det_name.empty() && !alreadySeen(mti->det_name)) {
                job.diffDetName = mti->det_name;
            }
        }
        jobs.push_back(std::move(job));
    }

    const size_t maxThreads = ResolveExportThreadCount(opts.exportMaxThreads);
    std::mutex outMtx;
    std::atomic<size_t> doneSteps{ 0 };
    std::atomic<bool> localCancel{ false };

    ParallelForIndexed(jobs.size(), maxThreads, opts.cancelFlag, [&](size_t jIdx) {
        if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(opts)) {
            localCancel.store(true, std::memory_order_relaxed);
            return;
        }
        const ModelTexJob& job = jobs[jIdx];
        MyArray<fs::path> localWritten;
        auto localSaveDirect = [&](const CharString& texKey, const bool stripAlpha) {
            TextureSaveHelper(outFolder, opts, texKey, false, 0, localWritten, false, false, stripAlpha);
        };

        SaveSmartModelDiffuseTexture(outFolder, opts, job.texName, job.intent, localWritten, localSaveDirect);

        bool convertedBump = false;
        if (!job.bumpName.empty() && !IsCancelRequested(opts)) {
            const size_t inherited = opts.txMipPolicy.syncBumpWithAlbedo ? job.albedoOverride : 0;
            const size_t beforeBump = localWritten.size();
            TextureSaveHelper(outFolder, opts, job.bumpName, false, inherited, localWritten, true, job.hasNativeNm);
            convertedBump = (localWritten.size() > beforeBump);
            if (!job.nativeNmName.empty() && !IsCancelRequested(opts)) {
                TextureSaveHelper(outFolder, opts, job.nativeNmName, false, inherited, localWritten, false, false);
            }
            if (!job.bumpDetName.empty() && !IsCancelRequested(opts)) {
                SaveDetailTextureClean(outFolder, opts, job.bumpDetName, localWritten, localSaveDirect);
            }
        }
        if (!job.diffDetName.empty() && !IsCancelRequested(opts)) {
            SaveDetailTextureClean(outFolder, opts, job.diffDetName, localWritten, localSaveDirect);
        }

        const size_t curDone = doneSteps.fetch_add(1, std::memory_order_relaxed) + 1;
        std::lock_guard<std::mutex> lock(outMtx);
        const size_t beforeCnt = res.writtenFiles.size();
        res.writtenFiles.insert(res.writtenFiles.end(), localWritten.begin(), localWritten.end());
        const size_t added = res.writtenFiles.size() - beforeCnt;
        const CharString mapList = FormatWrittenMapsList(res.writtenFiles, beforeCnt);
        if (added > 0) {
            if (!EmitProgress(opts, curDone, totalSteps, ExtractionStage::Textures, job.shortTex,
                    convertedBump ? "PBR" : "TEX",
                    job.shortTex + " -> " + (mapList.empty() ? (std::to_string(added) + " map(s)") : (mapList + " (" + std::to_string(added) + ")")))) {
                localCancel.store(true, std::memory_order_relaxed);
            }
        } else if (!EmitProgress(opts, curDone, totalSteps, ExtractionStage::Textures, job.shortTex)) {
            localCancel.store(true, std::memory_order_relaxed);
        }
    });

    if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(opts)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    size_t stepIdx = jobs.size();

    if (hasEyeAdd) {
        if (!EmitProgress(opts, stepIdx, totalSteps, ExtractionStage::Textures, "act_eyeball_cornea")) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }
        SaveEyeCorneaHelperTexture(outFolder, opts, res.writtenFiles);
        ++stepIdx;
        EmitProgress(opts, stepIdx, totalSteps, ExtractionStage::Textures, "act_eyeball_cornea", "OK",
            "Generated cornea helper (RGBA)");
    }

    res.filesProcessed = res.writtenFiles.size();
    res.ok = !res.cancelled && !res.writtenFiles.empty();
    if (!res.ok && !res.cancelled) {
        RecordError(res, "No matching model textures were extracted");
    } else if (res.ok) {
        EmitProgress(opts, totalSteps, totalSteps, ExtractionStage::Finalizing, "Textures exported", "OK",
            "Saved " + std::to_string(res.writtenFiles.size()) + " texture file(s)");
    }
    return res;
}

fs::path ExtractionService::ResolveArchiveRelativeModelPath(const fs::path& rootFolder,
                                                            MyHandle file,
                                                            const ExtractionOptions& opts) {
    const CharString outName = MakeFileOutputName(file, opts);
    if (rootFolder.empty() || file == kInvalidHandle) {
        return rootFolder / fs::u8path(outName);
    }
    const CharString fullPath = MetroFileSystem::Get().GetFullPath(file);
    fs::path relPath = fs::u8path(fullPath);
    fs::path targetDir = relPath.has_parent_path() ? (rootFolder / relPath.parent_path()) : rootFolder;
    return targetDir / fs::u8path(outName);
}

ExtractionResult ExtractionService::ExtractModel(const ExtractionOptions& opts, const fs::path& outPath) {
    const fs::path* sharedRoot = !opts.sharedAnimsRootOverride.empty() ? &opts.sharedAnimsRootOverride : nullptr;
    ExtractionResult res = ExtractModelInternal(opts, outPath, nullptr, nullptr, nullptr, nullptr, sharedRoot);
    if (res.ok && !res.cancelled && !res.writtenFiles.empty() && !opts.raw && opts.folderAttachmentsMode != FolderAttachmentsMode::Off) {
        ExportModelAttachmentsSubfolder(opts.file, outPath, opts, res);
        if (res.cancelled) {
            res.ok = false;
            if (res.error.empty()) {
                res.error = "Export cancelled by user";
            }
        }
    }
    return res;
}

ExtractionResult ExtractionService::ExtractModelInternal(const ExtractionOptions& opts,
                                                         const fs::path& outPath,
                                                         const MyArray<CharString>* extraSharedOpaqueAlphaKeys,
                                                         const MyDict<CharString, DiffuseExportIntent>* folderCombinedIntents,
                                                         MyArray<CharString>* folderDedupKeys,
                                                         MyArray<CharString>* folderExportedSkelKeys,
                                                         const fs::path* folderSharedAnimsRoot) {
    ExtractionResult res;
    if (outPath.empty() || opts.file == kInvalidHandle) {
        RecordError(res, "Invalid model handle or output path");
        return res;
    }

    const CharString outFileName = outPath.filename().u8string();
    const CharString srcModelName = MetroFileSystem::Get().GetName(opts.file);
    if (!opts.batch) {
        const CharString cfgSummary = FormatOptionsAuditSummary(opts);
        TelemetryLog::Get().Push(LogLevel::Info, "Export",
            "Start model export: " + srcModelName + " -> " + outPath.u8string() + " | " + cfgSummary);
        if (!EmitProgress(opts, 0, 10, ExtractionStage::Preparing, "Загрузка " + outFileName, "CFG", cfgSummary)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }
    } else if (!EmitProgress(opts, 0, 10, ExtractionStage::Preparing, "Загрузка " + outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    CharString dirErr;
    if (outPath.has_parent_path() && !EnsureDirectoryReady(outPath.parent_path(), dirErr)) {
        RecordError(res, dirErr);
        EmitProgress(opts, 0, 10, ExtractionStage::Preparing, outFileName, "ERR", dirErr, LogLevel::Error);
        return res;
    }

    MemStream stream = MetroFileSystem::Get().OpenFileStream(opts.file);
    if (!stream) {
        RecordError(res, "Failed to open model stream: " + outFileName);
        EmitProgress(opts, 0, 10, ExtractionStage::Preparing, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    MetroModel mdl;
    if (!mdl.LoadFromData(stream, opts.file)) {
        RecordError(res, "Failed to load Metro model: " + outFileName);
        EmitProgress(opts, 0, 10, ExtractionStage::Preparing, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    if (opts.mdlExcludeCollision && !mdl.HasRenderableMeshes(true) && mdl.GetSkeleton() == nullptr) {
        const CharString vfsFull = MetroFileSystem::Get().GetFullPath(opts.file);
        const CharString skipReason = "Только коллизия (0 визуальных мешей): " + (vfsFull.empty() ? srcModelName : vfsFull);
        res.ok = true;
        res.filesProcessed = 0;
        res.skippedCount = 1;
        RecordSkipUnique(res, skipReason);
        EmitProgress(opts, 10, 10, ExtractionStage::Finalizing, outFileName, "SKIP", skipReason);
        return res;
    }

    // Pre-compute total progress steps for smooth single-model progress bar
    MyArray<CharString> plannedTexKeys;
    if (opts.mdlSaveWithTextures) {
        auto countModelTex = [&](const MetroModel* m) {
            if (!m) return;
            for (size_t i = 0; i < m->GetNumMeshes(); ++i) {
                const MetroMesh* mesh = m->GetMesh(i);
                if (!mesh || mesh->materials.empty()) continue;
                if (opts.mdlExcludeCollision && mesh->isCollision) continue;
                const CharString effTex = opts.txMipPolicy.ResolveTextureName(mesh->materials.front());
                const CharString sh = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
                if (MetroModel::ClassifyShaderMaterial(sh, effTex).isEyeAdd) continue;
                const CharString norm = TextureMipResolver::NormalizeTextureKey(effTex);
                if (!norm.empty() && !ContainsString(plannedTexKeys, norm)) {
                    plannedTexKeys.push_back(norm);
                }
            }
        };
        countModelTex(&mdl);
        if (opts.mdlSaveLods) {
            if (mdl.HasLodModel(0)) countModelTex(mdl.GetLodModel(0));
            if (mdl.HasLodModel(1)) countModelTex(mdl.GetLodModel(1));
        }
    }

    // Stage 4: resolve animation selection & packaging deterministically (zero heuristic)
    AnimPackagingMode effectivePkg = opts.animPackagingMode;
    if (opts.mdlAnimsSeparate && effectivePkg == AnimPackagingMode::EmbeddedInModelFbx) {
        effectivePkg = AnimPackagingMode::SeparateFilesNextToModel;
    }

    MyArray<size_t> selectedMotionIndices;
    bool animSelectionSkipped = false;
    CharString animSelectionReason;
    if (!opts.mdlSaveAsObj && opts.mdlSaveWithAnims && mdl.GetNumMotions() > 0) {
        selectedMotionIndices = ResolveModelMotionIndices(&mdl, opts, &animSelectionSkipped, &animSelectionReason);
        if (animSelectionSkipped && !animSelectionReason.empty()) {
            res.warnings.push_back(animSelectionReason);
            EmitProgress(opts, 0, 10, ExtractionStage::Preparing, outFileName, "WARN", animSelectionReason, LogLevel::Warning);
        }
    }

    const bool separateAnimsActive = (!opts.mdlSaveAsObj && opts.mdlSaveWithAnims &&
                                      effectivePkg != AnimPackagingMode::EmbeddedInModelFbx &&
                                      !selectedMotionIndices.empty());
    const size_t separateAnimCount = separateAnimsActive ? selectedMotionIndices.size() : 0;
    const size_t lodCount = opts.mdlSaveLods
        ? ((mdl.HasLodModel(0) ? 1u : 0u) + (mdl.HasLodModel(1) ? 1u : 0u)) : 0;
    const size_t totalSteps = 2u + lodCount + separateAnimCount + plannedTexKeys.size();
    size_t curStep = 1u;

    {
        const size_t numBones = mdl.GetSkeleton() ? mdl.GetSkeleton()->GetNumBones() : 0;
        const size_t totalSkelMotions = mdl.GetNumMotions();
        CharString mdlStart = srcModelName + " (" + std::to_string(mdl.GetNumMeshes()) + " меш.";
        if (numBones > 0) {
            mdlStart += ", " + std::to_string(numBones) + " кост.";
            const CharString skelStem = MakeSkeletonAnimsFolderStem(mdl.GetSkeletonPath());
            if (!skelStem.empty()) {
                mdlStart += ", скелет " + skelStem;
            }
        }
        if (!opts.mdlSaveAsObj && opts.mdlSaveWithAnims && totalSkelMotions > 0) {
            mdlStart += ", аним: " + std::to_string(selectedMotionIndices.size()) + "/" + std::to_string(totalSkelMotions);
            if (!selectedMotionIndices.empty()) {
                mdlStart += (effectivePkg == AnimPackagingMode::EmbeddedInModelFbx) ? " [в FBX]" : " [отдельно]";
            }
        }
        if (opts.mdlSaveWithTextures && !plannedTexKeys.empty()) {
            mdlStart += ", текс: " + std::to_string(plannedTexKeys.size());
        }
        mdlStart += ")";
        TelemetryLog::Get().Push(LogLevel::Info, "Export", "Model: " + mdlStart);
        if (!EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "MDL", mdlStart)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }
    }

    MyArray<CharString> sharedOpaqueAlphaKeys;
    CollectSharedOpaqueAlphaTextureKeys(&mdl, opts.mdlExcludeCollision, opts.mdlSaveLods, sharedOpaqueAlphaKeys);
    if (extraSharedOpaqueAlphaKeys) {
        for (const CharString& k : *extraSharedOpaqueAlphaKeys) {
            if (!ContainsString(sharedOpaqueAlphaKeys, k)) {
                sharedOpaqueAlphaKeys.push_back(k);
            }
        }
    }

    ModelExportOptions modelOpts;
    modelOpts.excludeCollision          = opts.mdlExcludeCollision;
    modelOpts.scaleMode                 = opts.mdlScaleMode;
    modelOpts.relativeTexturePaths      = opts.mdlRelativeTexPaths;
    modelOpts.exportLocatorsAndAux      = opts.mdlExportLocators;
    modelOpts.exportUv1AndVao           = opts.mdlExportUv1AndVao;
    modelOpts.bakePoseToObj             = opts.mdlBakePoseToObj;
    modelOpts.applyBaseFacePose         = opts.mdlApplyBaseFacePose;
    modelOpts.textureExtension          = GetOutputTextureExtension(opts, false);
    modelOpts.bumpExportMode            = opts.txBumpMode;
    modelOpts.pbrExportRoughness        = opts.txPbrRoughness;
    modelOpts.pbrExportSpecular         = opts.txPbrSpecular;
    modelOpts.pbrExportHeight           = opts.txPbrHeight;
    modelOpts.linkSurfaceSetMaps        = !opts.mdlSaveWithTextures || opts.mdlSaveSurfaceSet;
    modelOpts.linkSynthesizedHelperMaps = opts.mdlSaveWithTextures;
    modelOpts.bakedPose                 = opts.mdlBakedPose;
    modelOpts.sharedOpaqueAlphaTexKeys  = &sharedOpaqueAlphaKeys;
    modelOpts.animLayers                = &opts.animLayers;
    modelOpts.overrideFaceFX            = opts.runtimeFaceFX;
    if (!opts.txMipPolicy.textureVariantOverrides.empty()) {
        modelOpts.textureVariantOverrides = &opts.txMipPolicy.textureVariantOverrides;
    }

    bool innerCancelled = false;
    modelOpts.cancelFlag = opts.cancelFlag;
    modelOpts.outCancelled = &innerCancelled;
    if (opts.progressEventCb) {
        modelOpts.progressCb = [&](size_t done, size_t tot, const CharString& detail, const CharString& lTag, const CharString& lMsg) -> bool {
            if (IsCancelRequested(opts)) {
                innerCancelled = true;
                return false;
            }
            const float frac = (tot > 0) ? Clamp(scast<float>(done) / scast<float>(tot), 0.0f, 0.99f) : 0.0f;
            const float smoothPct = (totalSteps > 0)
                ? Clamp(((scast<float>(curStep) + frac) * 100.0f) / scast<float>(totalSteps), 0.0f, 99.5f)
                : -1.0f;
            const LogLevel lvl = (lTag == "WARN") ? LogLevel::Warning : ((lTag == "ERR") ? LogLevel::Error : LogLevel::Info);
            return EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry,
                                detail.empty() ? outFileName : detail, lTag, lMsg, lvl, smoothPct);
        };
    }

    ModelExportOptions lodModelOpts = modelOpts;
    lodModelOpts.progressCb = nullptr;
    lodModelOpts.overrideSkeleton = mdl.GetSkeleton();
    const size_t defFaceIdx = mdl.GetDefaultFaceIdleMotionIdx();
    if (defFaceIdx != kInvalidValue) {
        lodModelOpts.overrideBaseFaceMotion = mdl.GetMotion(defFaceIdx);
    }

    fs::path baseNoExt = outPath;
    baseNoExt.replace_extension("");

    if (opts.mdlSaveAsObj) {
        if (!mdl.SaveAsOBJ(outPath, modelOpts)) {
            if (innerCancelled || IsCancelRequested(opts)) {
                res.cancelled = true;
                res.error = "Export cancelled by user";
                return res;
            }
            RecordError(res, "Failed to save OBJ model: " + outPath.u8string());
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
            return res;
        }
        res.writtenFiles.push_back(outPath);
        ++curStep;
        EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "OK",
            outFileName + " (" + std::to_string(mdl.GetNumMeshes()) + " meshes)");

        if (opts.mdlSaveLods) {
            if (mdl.HasLodModel(0)) {
                if (IsCancelRequested(opts)) { res.cancelled = true; res.error = "Export cancelled by user"; return res; }
                fs::path lodPath = baseNoExt.native() + L"_lod1.obj";
                if (mdl.GetLodModel(0)->SaveAsOBJ(lodPath, lodModelOpts)) {
                    res.writtenFiles.push_back(lodPath);
                } else if (innerCancelled || IsCancelRequested(opts)) {
                    res.cancelled = true; res.error = "Export cancelled by user"; return res;
                }
                ++curStep;
                EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, lodPath.filename().u8string(), "OK", lodPath.filename().u8string());
            }
            if (mdl.HasLodModel(1)) {
                if (IsCancelRequested(opts)) { res.cancelled = true; res.error = "Export cancelled by user"; return res; }
                fs::path lodPath = baseNoExt.native() + L"_lod2.obj";
                if (mdl.GetLodModel(1)->SaveAsOBJ(lodPath, lodModelOpts)) {
                    res.writtenFiles.push_back(lodPath);
                } else if (innerCancelled || IsCancelRequested(opts)) {
                    res.cancelled = true; res.error = "Export cancelled by user"; return res;
                }
                ++curStep;
                EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, lodPath.filename().u8string(), "OK", lodPath.filename().u8string());
            }
        }
    } else {
        size_t fbxOptions = MetroModel::FBX_Export_Mesh | MetroModel::FBX_Export_Skeleton;
        if (opts.mdlExcludeCollision) {
            fbxOptions |= MetroModel::FBX_Export_ExcludeCollision;
        }
        if (opts.mdlSaveWithAnims &&
            effectivePkg == AnimPackagingMode::EmbeddedInModelFbx &&
            !selectedMotionIndices.empty()) {
            fbxOptions |= MetroModel::FBX_Export_Animation;
            modelOpts.explicitMotionIndices = &selectedMotionIndices;
        }

        bool savedPrimaryFbx = false;
        bool isolatedCancelled = false;
        CharString isolatedErr;
        if (opts.mdlSaveWithAnims &&
            effectivePkg == AnimPackagingMode::EmbeddedInModelFbx &&
            selectedMotionIndices.size() >= kFbxHeavyEmbeddedMinClips &&
            opts.file != kInvalidHandle) {
            const CharString modelVfsPath = MetroFileSystem::Get().GetFullPath(opts.file);
            FbxWorkerBatchResult isoRes = RunIsolatedHeavyEmbeddedFbx(
                modelVfsPath, outPath, fbxOptions, modelOpts, selectedMotionIndices, opts,
                [&](size_t done, size_t tot, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                    if (IsCancelRequested(opts)) return;
                    const float frac = (tot > 0) ? Clamp(scast<float>(done) / scast<float>(tot), 0.0f, 0.99f) : 0.0f;
                    const float smoothPct = (totalSteps > 0)
                        ? Clamp(((scast<float>(curStep) + frac) * 100.0f) / scast<float>(totalSteps), 0.0f, 99.5f)
                        : -1.0f;
                    const LogLevel lvl = (lTag == "WARN") ? LogLevel::Warning : ((lTag == "ERR") ? LogLevel::Error : LogLevel::Info);
                    EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry,
                                 detail.empty() ? outFileName : detail, lTag, lMsg, lvl, smoothPct);
                });
            if (isoRes.usedOutOfProcessWorkers) {
                savedPrimaryFbx = isoRes.ok;
                isolatedCancelled = isoRes.cancelled;
                if (!isoRes.errors.empty()) isolatedErr = isoRes.errors.front();
            } else {
                savedPrimaryFbx = mdl.SaveAsFBX(outPath, fbxOptions, modelOpts);
            }
        } else {
            savedPrimaryFbx = mdl.SaveAsFBX(outPath, fbxOptions, modelOpts);
        }

        if (!savedPrimaryFbx) {
            modelOpts.explicitMotionIndices = nullptr;
            if (isolatedCancelled || innerCancelled || IsCancelRequested(opts)) {
                res.cancelled = true;
                res.error = "Export cancelled by user";
                return res;
            }
            RecordError(res, isolatedErr.empty() ? ("Failed to save FBX model: " + outPath.u8string()) : isolatedErr);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
            return res;
        }
        modelOpts.explicitMotionIndices = nullptr;
        modelOpts.progressCb = nullptr;
        res.writtenFiles.push_back(outPath);
        ++curStep;
        const size_t numBones = mdl.GetSkeleton() ? mdl.GetSkeleton()->GetNumBones() : 0;
        CharString mdlInfo = outFileName + " (" + std::to_string(mdl.GetNumMeshes()) + " meshes";
        if (numBones > 0) {
            mdlInfo += ", " + std::to_string(numBones) + " bones";
        }
        if ((fbxOptions & MetroModel::FBX_Export_Animation) != 0) {
            mdlInfo += ", " + std::to_string(selectedMotionIndices.size()) + " anim(s)";
        }
        mdlInfo += ")";
        EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "OK", mdlInfo);

        if (opts.mdlSaveLods) {
            const size_t lodOpts = fbxOptions & ~MetroModel::FBX_Export_Animation;
            if (mdl.HasLodModel(0)) {
                if (IsCancelRequested(opts)) { res.cancelled = true; res.error = "Export cancelled by user"; return res; }
                fs::path lodPath = baseNoExt.native() + L"_lod1.fbx";
                if (mdl.GetLodModel(0)->SaveAsFBX(lodPath, lodOpts, lodModelOpts)) {
                    res.writtenFiles.push_back(lodPath);
                } else if (innerCancelled || IsCancelRequested(opts)) {
                    res.cancelled = true; res.error = "Export cancelled by user"; return res;
                }
                ++curStep;
                EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, lodPath.filename().u8string(), "OK", lodPath.filename().u8string());
            }
            if (mdl.HasLodModel(1)) {
                if (IsCancelRequested(opts)) { res.cancelled = true; res.error = "Export cancelled by user"; return res; }
                fs::path lodPath = baseNoExt.native() + L"_lod2.fbx";
                if (mdl.GetLodModel(1)->SaveAsFBX(lodPath, lodOpts, lodModelOpts)) {
                    res.writtenFiles.push_back(lodPath);
                } else if (innerCancelled || IsCancelRequested(opts)) {
                    res.cancelled = true; res.error = "Export cancelled by user"; return res;
                }
                ++curStep;
                EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, lodPath.filename().u8string(), "OK", lodPath.filename().u8string());
            }
        }

        if (separateAnimsActive) {
            const size_t animFbxOpts = MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation;
            const fs::path effectiveSharedRoot = folderSharedAnimsRoot
                ? *folderSharedAnimsRoot
                : opts.sharedAnimsRootOverride;
            const CharString skelKey = NormalizeSkeletonKey(mdl.GetSkeletonPath());
            const bool canDedupShared = opts.folderDeduplicateSkeletonAnims &&
                                        !effectiveSharedRoot.empty() && !skelKey.empty();
            if (canDedupShared && folderExportedSkelKeys && !ContainsString(*folderExportedSkelKeys, skelKey)) {
                folderExportedSkelKeys->push_back(skelKey);
            }

            SeparateAnimTaskPlan plan;
            BuildSeparateAnimTasksForModel(
                mdl, selectedMotionIndices, outPath, effectivePkg,
                opts.animLayers.applyChunk34Subst, canDedupShared,
                effectiveSharedRoot, false, true, res, plan);

            size_t exportedAnimCount = 0;
            const CharString modelVfsPath = MetroFileSystem::Get().GetFullPath(opts.file);
            auto runAnimSubBatch = [&](const MyArray<FbxAnimClipTask>& batchTasks, const ModelExportOptions& batchMdlOpts) -> bool {
                if (batchTasks.empty()) return true;
                const size_t stepBase = curStep;
                FbxWorkerBatchResult animRes = RunParallelFbxAnimBatch(
                    &mdl, modelVfsPath, batchTasks, animFbxOpts, batchMdlOpts, opts,
                    [&](size_t done, size_t, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                        const LogLevel lvl = (lTag == "ERR") ? LogLevel::Error : LogLevel::Info;
                        EmitProgress(opts, (std::min)(stepBase + done, totalSteps), totalSteps,
                                     ExtractionStage::Geometry, detail, lTag, lMsg, lvl);
                    });
                if (animRes.cancelled || IsCancelRequested(opts)) {
                    res.cancelled = true;
                    res.error = "Export cancelled by user";
                    return false;
                }
                res.writtenFiles.insert(res.writtenFiles.end(), animRes.writtenFiles.begin(), animRes.writtenFiles.end());
                exportedAnimCount += animRes.writtenFiles.size();
                for (const CharString& e : animRes.errors) {
                    res.warnings.push_back(e);
                }
                curStep = (std::min)(stepBase + batchTasks.size(), totalSteps);
                return true;
            };

            if (!plan.sharedTasks.empty()) {
                ModelExportOptions sharedMdlOpts = modelOpts;
                AnimLayerExportConfig sharedLayers = opts.animLayers;
                sharedLayers.applyBaseFacePose = false;
                sharedMdlOpts.applyBaseFacePose = false;
                sharedMdlOpts.animLayers = &sharedLayers;
                if (!runAnimSubBatch(plan.sharedTasks, sharedMdlOpts)) {
                    return res;
                }
            }
            if (!plan.localTasks.empty()) {
                if (!runAnimSubBatch(plan.localTasks, modelOpts)) {
                    return res;
                }
            }

            const size_t totalSkipped = plan.skippedExistingShared + plan.skippedStaticOtherFace;
            if (totalSkipped > 0) {
                res.skippedCount += totalSkipped;
                curStep = (std::min)(curStep + totalSkipped, totalSteps);
            }

            if (exportedAnimCount > 0) {
                EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "ANIM",
                    std::to_string(exportedAnimCount) + " animation FBX file(s) saved" +
                    (!plan.sharedTasks.empty() ? (" -> " + plan.sharedSkelDir.filename().u8string()) : ""));
            }
            if (plan.skippedExistingShared > 0) {
                EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "SKIP",
                    "Skipped " + std::to_string(plan.skippedExistingShared) + " existing shared clip(s) in " +
                    plan.sharedSkelDir.filename().u8string());
            }
            if (plan.skippedStaticOtherFace > 0) {
                EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "SKIP",
                    "Skipped " + std::to_string(plan.skippedStaticOtherFace) + " static 1-frame other-NPC face pose(s) in _face/");
            }
        }
    }

    if (opts.mdlSaveWithTextures) {
        fs::path folderPath = outPath.parent_path();
        const MetroTexturesDatabase& texDb = MetroTexturesDatabase::Get();

        MyDict<CharString, ModelDiffuseExportIntent> diffuseIntents;
        bool hasEyeAdd = false;
        ScanModelDiffuseIntents(&mdl, opts.mdlExcludeCollision, diffuseIntents, hasEyeAdd, &opts.txMipPolicy);
        if (opts.mdlSaveLods) {
            if (mdl.HasLodModel(0)) ScanModelDiffuseIntents(mdl.GetLodModel(0), opts.mdlExcludeCollision, diffuseIntents, hasEyeAdd, &opts.txMipPolicy);
            if (mdl.HasLodModel(1)) ScanModelDiffuseIntents(mdl.GetLodModel(1), opts.mdlExcludeCollision, diffuseIntents, hasEyeAdd, &opts.txMipPolicy);
        }

        // If folder pre-scan collected combined intents across sibling models in this directory,
        // merge them so glass/gasmask/fx alpha flags are preserved regardless of model export order
        // (prevents an opaque-only sibling model from overwriting a glass sibling's *_alpha texture).
        if (folderCombinedIntents && !folderCombinedIntents->empty()) {
            for (auto& kv : diffuseIntents) {
                const auto fit = folderCombinedIntents->find(kv.first);
                if (fit != folderCombinedIntents->end()) {
                    MergeDiffuseExportIntent(kv.second, fit->second);
                }
            }
        }
        for (const CharString& sharedKey : sharedOpaqueAlphaKeys) {
            auto iit = diffuseIntents.find(sharedKey);
            if (iit != diffuseIntents.end()) {
                iit->second.usedByOpaque = true;
                iit->second.usedByAlpha = true;
            }
        }

        MyArray<CharString> exportedTexKeys;
        auto isUniqueTex = [&](const CharString& k) -> bool {
            const CharString norm = TextureMipResolver::NormalizeTextureKey(k);
            if (ContainsString(exportedTexKeys, norm)) return false;
            exportedTexKeys.push_back(norm);
            return true;
        };
        auto markFolderDedup = [&](const CharString& dedupTag) -> bool {
            if (!folderDedupKeys) return true;
            if (ContainsString(*folderDedupKeys, dedupTag)) return false;
            folderDedupKeys->push_back(dedupTag);
            return true;
        };
        struct MdlTexTask {
            CharString               rawTexName;
            CharString               shortTex;
            ModelDiffuseExportIntent intent;
            size_t                   albedoOverride = 0;
            bool                     exportDiff = false;
            CharString               bumpName;
            bool                     exportBump = false;
            bool                     hasNativeNm = false;
            CharString               nativeNmName;
            CharString               bumpDetName;
            CharString               diffDetName;
        };

        MyArray<MdlTexTask> texTasks;
        auto collectTexturesFromModel = [&](const MetroModel* targetMdl) {
            if (!targetMdl) return;
            for (size_t i = 0; i < targetMdl->GetNumMeshes(); ++i) {
                const MetroMesh* mesh = targetMdl->GetMesh(i);
                if (!mesh || mesh->materials.empty()) continue;
                if (opts.mdlExcludeCollision && mesh->isCollision) continue;
                const CharString rawTexName = opts.txMipPolicy.ResolveTextureName(mesh->materials.front());
                const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
                if (MetroModel::ClassifyShaderMaterial(shaderName, rawTexName).isEyeAdd) continue;
                if (!isUniqueTex(rawTexName)) continue;

                MdlTexTask task;
                task.rawTexName = rawTexName;
                task.shortTex = fs::path(rawTexName).filename().u8string();
                task.albedoOverride = opts.txMipPolicy.GetOverride(rawTexName);
                const HashString textureName(rawTexName);
                const CharString normKey = TextureMipResolver::NormalizeTextureKey(rawTexName);
                const auto iit = diffuseIntents.find(normKey);
                if (iit != diffuseIntents.end()) task.intent = iit->second;

                const CharString diffTag = "diff|" + normKey +
                    (task.intent.usedByOpaque ? "|O" : "") +
                    (task.intent.usedByAlpha ? "|A" : "") +
                    (task.intent.isGasmaskGlass ? "|GM" : "") +
                    (task.intent.isGlass ? "|G" : "") +
                    (task.intent.isBlendedEnvNofade ? "|BN" : "") +
                    (task.intent.fxAlphaMode != 0 ? ("|FX" + std::to_string(task.intent.fxAlphaMode)) : "");
                task.exportDiff = markFolderDedup(diffTag);

                if (opts.mdlSaveSurfaceSet && (texDb.Good() || texDb.IsReduxMode())) {
                    const CharString bumpName = texDb.GetBumpName(textureName);
                    if (!bumpName.empty() && isUniqueTex(bumpName)) {
                        const CharString bumpNorm = TextureMipResolver::NormalizeTextureKey(bumpName);
                        const MetroTextureInfo* mtiBump = texDb.GetInfoByName(bumpName);
                        task.bumpName = bumpName;
                        task.hasNativeNm = (mtiBump != nullptr && !mtiBump->bump_name.empty());
                        task.exportBump = markFolderDedup("bump|" + bumpNorm);
                        if (task.hasNativeNm && isUniqueTex(mtiBump->bump_name)) {
                            const CharString nmNorm = TextureMipResolver::NormalizeTextureKey(mtiBump->bump_name);
                            if (markFolderDedup("nm|" + nmNorm)) {
                                task.nativeNmName = mtiBump->bump_name;
                            }
                        }
                        if (mtiBump && !mtiBump->det_name.empty() && isUniqueTex(mtiBump->det_name)) {
                            const CharString detNorm = TextureMipResolver::NormalizeTextureKey(mtiBump->det_name);
                            if (markFolderDedup("det|" + detNorm)) {
                                task.bumpDetName = mtiBump->det_name;
                            }
                        }
                    }
                    const MetroTextureInfo* mti = texDb.GetInfoByName(textureName);
                    if (mti && !mti->det_name.empty() && isUniqueTex(mti->det_name)) {
                        const CharString detNorm = TextureMipResolver::NormalizeTextureKey(mti->det_name);
                        if (markFolderDedup("det|" + detNorm)) {
                            task.diffDetName = mti->det_name;
                        }
                    }
                }
                texTasks.push_back(std::move(task));
            }
        };

        collectTexturesFromModel(&mdl);
        if (opts.mdlSaveLods) {
            if (mdl.HasLodModel(0)) collectTexturesFromModel(mdl.GetLodModel(0));
            if (mdl.HasLodModel(1)) collectTexturesFromModel(mdl.GetLodModel(1));
        }

        const size_t totalTexPlanned = texTasks.size();
        const size_t stepBase = curStep;
        const size_t maxThreads = ResolveExportThreadCount(opts.exportMaxThreads);
        std::mutex texOutMtx;
        std::atomic<size_t> doneTex{ 0 };
        std::atomic<bool> cancelledInTex{ false };

        ParallelForIndexed(texTasks.size(), maxThreads, opts.cancelFlag, [&](size_t ti) {
            if (cancelledInTex.load(std::memory_order_relaxed) || IsCancelRequested(opts)) {
                cancelledInTex.store(true, std::memory_order_relaxed);
                return;
            }
            const MdlTexTask& task = texTasks[ti];
            MyArray<fs::path> localWritten;
            auto localSaveDirect = [&](const CharString& texKey, const bool stripAlpha) {
                TextureSaveHelper(folderPath, opts, texKey, false, 0, localWritten, false, false, stripAlpha);
            };

            if (task.exportDiff) {
                SaveSmartModelDiffuseTexture(folderPath, opts, task.rawTexName, task.intent, localWritten, localSaveDirect);
            }

            bool convertedBump = false;
            if (!IsCancelRequested(opts)) {
                const size_t inherited = opts.txMipPolicy.syncBumpWithAlbedo ? task.albedoOverride : 0;
                if (task.exportBump && !task.bumpName.empty()) {
                    const size_t beforeBump = localWritten.size();
                    TextureSaveHelper(folderPath, opts, task.bumpName, false, inherited, localWritten, true, task.hasNativeNm);
                    convertedBump = (localWritten.size() > beforeBump);
                }
                if (!task.nativeNmName.empty() && !IsCancelRequested(opts)) {
                    TextureSaveHelper(folderPath, opts, task.nativeNmName, false, inherited, localWritten, false, false);
                }
                if (!task.bumpDetName.empty() && !IsCancelRequested(opts)) {
                    SaveDetailTextureClean(folderPath, opts, task.bumpDetName, localWritten, localSaveDirect);
                }
                if (!task.diffDetName.empty() && !IsCancelRequested(opts)) {
                    SaveDetailTextureClean(folderPath, opts, task.diffDetName, localWritten, localSaveDirect);
                }
            }

            const size_t ordDone = doneTex.fetch_add(1, std::memory_order_relaxed) + 1;
            const CharString texDetail = "Текстура " + std::to_string((std::min)(ordDone, totalTexPlanned)) + "/" +
                                         std::to_string(totalTexPlanned) + ": " + task.shortTex;
            std::lock_guard<std::mutex> lock(texOutMtx);
            const size_t beforeCnt = res.writtenFiles.size();
            res.writtenFiles.insert(res.writtenFiles.end(), localWritten.begin(), localWritten.end());
            const size_t added = res.writtenFiles.size() - beforeCnt;
            if (added > 0) {
                const CharString mapList = FormatWrittenMapsList(res.writtenFiles, beforeCnt);
                CharString texMsg = task.shortTex + " -> " +
                    (mapList.empty() ? (std::to_string(added) + " texture(s)") : (mapList + " (" + std::to_string(added) + ")"));
                if (!EmitProgress(opts, (std::min)(stepBase + ordDone, totalSteps), totalSteps, ExtractionStage::Textures,
                                  texDetail, convertedBump ? "PBR" : "TEX", texMsg)) {
                    cancelledInTex.store(true, std::memory_order_relaxed);
                }
            } else {
                if (task.exportDiff && !TextureMipResolver::ProbeInventory(MetroFileSystem::Get(), task.rawTexName).existsInVfs) {
                    const CharString warnMsg = "Текстура отсутствует в архиве игры (VFS): " + task.rawTexName + " (модель " + srcModelName + ")";
                    RecordWarningUnique(res, warnMsg);
                    if (!EmitProgress(opts, (std::min)(stepBase + ordDone, totalSteps), totalSteps, ExtractionStage::Textures,
                                      texDetail, "WARN", warnMsg, LogLevel::Warning)) {
                        cancelledInTex.store(true, std::memory_order_relaxed);
                    }
                } else if (!EmitProgress(opts, (std::min)(stepBase + ordDone, totalSteps), totalSteps, ExtractionStage::Textures, texDetail)) {
                    cancelledInTex.store(true, std::memory_order_relaxed);
                }
            }
        });

        curStep = (std::min)(stepBase + texTasks.size(), totalSteps);
        if (cancelledInTex.load(std::memory_order_relaxed) || IsCancelRequested(opts)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }

        if (hasEyeAdd && markFolderDedup("helper|cornea")) {
            SaveEyeCorneaHelperTexture(folderPath, opts, res.writtenFiles);
            EmitProgress(opts, totalSteps, totalSteps, ExtractionStage::Textures, "act_eyeball_cornea", "OK",
                "Generated cornea helper (RGBA)");
        }
    }

    res.ok = true;
    res.filesProcessed = 1;
    EmitProgress(opts, totalSteps, totalSteps, ExtractionStage::Finalizing, outFileName);
    return res;
}

ExtractionResult ExtractionService::ExtractViewportScene(const SceneExportSpec& spec,
                                                         const ExtractionOptions& opts,
                                                         const fs::path& outPath) {
    ExtractionResult res;
    if (outPath.empty() || spec.parts.empty()) {
        RecordError(res, "Invalid viewport scene specification or output path");
        return res;
    }

    const CharString outFileName = outPath.filename().u8string();
    const CharString cfgSummary = FormatOptionsAuditSummary(opts);
    TelemetryLog::Get().Push(LogLevel::Info, "Export",
        "Start viewport scene export: " + outPath.u8string() + " (" + std::to_string(spec.parts.size()) + " part(s)) | " + cfgSummary);
    if (!EmitProgress(opts, 0, 10, ExtractionStage::Preparing, "Загрузка сцены: " + outFileName, "CFG", cfgSummary)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    CharString dirErr;
    if (outPath.has_parent_path() && !EnsureDirectoryReady(outPath.parent_path(), dirErr)) {
        RecordError(res, dirErr);
        EmitProgress(opts, 0, 10, ExtractionStage::Preparing, outFileName, "ERR", dirErr, LogLevel::Error);
        return res;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    MyArray<std::unique_ptr<MetroModel>> ownedModels(spec.parts.size());
    MyArray<MetroModel*> rawModels(spec.parts.size(), nullptr);
    size_t loadedCount = 0;

    for (size_t i = 0; i < spec.parts.size(); ++i) {
        if (IsCancelRequested(opts)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }
        const SceneExportPart& part = spec.parts[i];
        if (!part.enabled) continue;

        MyHandle h = part.vfsHandle;
        if (h == kInvalidHandle && !part.vfsPath.empty()) {
            h = mfs.FindFile(part.vfsPath);
        }
        if (h == kInvalidHandle) {
            RecordError(res, "Scene part not found in VFS: " + (part.vfsPath.empty() ? part.displayName : part.vfsPath));
            continue;
        }
        MemStream st = mfs.OpenFileStream(h);
        auto mdl = std::make_unique<MetroModel>();
        if (!st || !mdl->LoadFromData(st, h)) {
            RecordError(res, "Failed to load scene part: " + (part.displayName.empty() ? part.vfsPath : part.displayName));
            continue;
        }
        rawModels[i] = mdl.get();
        ownedModels[i] = std::move(mdl);
        ++loadedCount;
    }

    if (loadedCount == 0 || !rawModels[0]) {
        if (res.errors.empty()) {
            RecordError(res, "Primary scene model failed to load");
        }
        EmitProgress(opts, 0, 1, ExtractionStage::Preparing, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    // Collect unified diffuse intents & shared opaque+alpha keys across ALL enabled models in the scene
    MyDict<CharString, ModelDiffuseExportIntent> sceneIntents;
    bool hasEyeAdd = false;
    MyArray<CharString> plannedTexKeys;
    for (size_t i = 0; i < spec.parts.size(); ++i) {
        if (!spec.parts[i].enabled || !rawModels[i]) continue;
        MetroModel* baseMdl = rawModels[i];
        const MetroModel* activeMdl = baseMdl;
        if (spec.parts[i].lodIndex == 1 && baseMdl->HasLodModel(0)) activeMdl = baseMdl->GetLodModel(0);
        else if (spec.parts[i].lodIndex == 2 && baseMdl->HasLodModel(1)) activeMdl = baseMdl->GetLodModel(1);

        ScanModelDiffuseIntents(activeMdl, opts.mdlExcludeCollision, sceneIntents, hasEyeAdd, &opts.txMipPolicy);
        if (opts.mdlSaveWithTextures) {
            for (size_t m = 0; m < activeMdl->GetNumMeshes(); ++m) {
                const MetroMesh* mesh = activeMdl->GetMesh(m);
                if (!mesh || mesh->materials.empty()) continue;
                if (opts.mdlExcludeCollision && mesh->isCollision) continue;
                const CharString effTex = opts.txMipPolicy.ResolveTextureName(mesh->materials.front());
                const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
                if (MetroModel::ClassifyShaderMaterial(shaderName, effTex).isEyeAdd) continue;
                const CharString norm = TextureMipResolver::NormalizeTextureKey(effTex);
                if (!norm.empty() && !ContainsString(plannedTexKeys, norm)) {
                    plannedTexKeys.push_back(norm);
                }
            }
        }
    }

    MyArray<CharString> sharedOpaqueAlphaKeys;
    for (const auto& kv : sceneIntents) {
        if (kv.second.usedByOpaque && kv.second.usedByAlpha) {
            sharedOpaqueAlphaKeys.push_back(kv.first);
        }
    }

    const size_t totalSteps = 1 + (opts.mdlSaveWithTextures ? (plannedTexKeys.size() + (hasEyeAdd ? 1u : 0u)) : 0u);
    size_t curStep = 0;

    if (!EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry,
            "Building scene (" + std::to_string(loadedCount) + " part(s)): " + outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    ModelExportOptions modelOpts;
    modelOpts.excludeCollision = opts.mdlExcludeCollision;
    modelOpts.scaleMode = opts.mdlScaleMode;
    modelOpts.relativeTexturePaths = opts.mdlRelativeTexPaths;
    modelOpts.exportLocatorsAndAux = opts.mdlExportLocators;
    modelOpts.exportUv1AndVao = opts.mdlExportUv1AndVao;
    modelOpts.bakePoseToObj = (spec.poseMode == ScenePoseMode::CurrentFrameBaked);
    modelOpts.applyBaseFacePose = opts.mdlApplyBaseFacePose;
    modelOpts.textureExtension = GetOutputTextureExtension(opts, false);
    modelOpts.bumpExportMode = opts.txBumpMode;
    modelOpts.pbrExportRoughness = opts.txPbrRoughness;
    modelOpts.pbrExportSpecular = opts.txPbrSpecular;
    modelOpts.pbrExportHeight = opts.txPbrHeight;
    modelOpts.linkSurfaceSetMaps = opts.mdlSaveSurfaceSet;
    modelOpts.linkSynthesizedHelperMaps = opts.mdlSaveWithTextures;
    modelOpts.sharedOpaqueAlphaTexKeys = sharedOpaqueAlphaKeys.empty() ? nullptr : &sharedOpaqueAlphaKeys;
    if (!opts.txMipPolicy.textureVariantOverrides.empty()) {
        modelOpts.textureVariantOverrides = &opts.txMipPolicy.textureVariantOverrides;
    }

    bool sceneCancelled = false;
    modelOpts.cancelFlag = opts.cancelFlag;
    modelOpts.outCancelled = &sceneCancelled;

    CharString geomErr;
    if (!ExportViewportSceneGeometry(spec, rawModels, modelOpts, opts.mdlSaveAsObj, outPath, geomErr)) {
        if (sceneCancelled || IsCancelRequested(opts)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }
        RecordError(res, geomErr.empty() ? ("Failed to export viewport scene: " + outFileName) : geomErr);
        EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }
    res.writtenFiles.push_back(outPath);
    if (opts.mdlSaveAsObj) {
        fs::path mtlPath = outPath;
        mtlPath.replace_extension(".mtl");
        if (fs::exists(mtlPath)) {
            res.writtenFiles.push_back(mtlPath);
        }
    }
    ++curStep;
    EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outFileName, "OK",
        outFileName + " (" + std::to_string(loadedCount) + " part(s))");

    // Extract deduplicated textures across ALL enabled scene models
    if (opts.mdlSaveWithTextures) {
        const fs::path folderPath = outPath.parent_path();
        const MetroTexturesDatabase& texDb = MetroTexturesDatabase::Get();
        MyArray<CharString> exportedTexKeys;
        auto isUniqueTex = [&](const CharString& k) -> bool {
            const CharString norm = TextureMipResolver::NormalizeTextureKey(k);
            if (ContainsString(exportedTexKeys, norm)) return false;
            exportedTexKeys.push_back(norm);
            return true;
        };
        struct SceneTexJob {
            CharString               rawTexName;
            CharString               shortTex;
            ModelDiffuseExportIntent intent;
            size_t                   albedoOverride = 0;
            CharString               bumpName;
            bool                     hasNativeNm = false;
            CharString               nativeNmName;
            CharString               bumpDetName;
            CharString               diffDetName;
        };

        MyArray<SceneTexJob> texJobs;
        for (size_t pi = 0; pi < spec.parts.size(); ++pi) {
            if (!spec.parts[pi].enabled || !rawModels[pi]) continue;
            MetroModel* baseMdl = rawModels[pi];
            const MetroModel* activeMdl = baseMdl;
            if (spec.parts[pi].lodIndex == 1 && baseMdl->HasLodModel(0)) activeMdl = baseMdl->GetLodModel(0);
            else if (spec.parts[pi].lodIndex == 2 && baseMdl->HasLodModel(1)) activeMdl = baseMdl->GetLodModel(1);

            for (size_t mi = 0; mi < activeMdl->GetNumMeshes(); ++mi) {
                const MetroMesh* mesh = activeMdl->GetMesh(mi);
                if (!mesh || mesh->materials.empty()) continue;
                if (opts.mdlExcludeCollision && mesh->isCollision) continue;
                const CharString rawTexName = opts.txMipPolicy.ResolveTextureName(mesh->materials.front());
                const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
                if (MetroModel::ClassifyShaderMaterial(shaderName, rawTexName).isEyeAdd) continue;
                if (!isUniqueTex(rawTexName)) continue;

                SceneTexJob job;
                job.rawTexName = rawTexName;
                job.shortTex = fs::path(rawTexName).filename().u8string();
                job.albedoOverride = opts.txMipPolicy.GetOverride(rawTexName);
                const HashString textureName(rawTexName);
                const CharString normKey = TextureMipResolver::NormalizeTextureKey(rawTexName);
                const auto iit = sceneIntents.find(normKey);
                if (iit != sceneIntents.end()) job.intent = iit->second;

                if (opts.mdlSaveSurfaceSet && (texDb.Good() || texDb.IsReduxMode())) {
                    const CharString bumpName = texDb.GetBumpName(textureName);
                    if (!bumpName.empty() && isUniqueTex(bumpName)) {
                        job.bumpName = bumpName;
                        const MetroTextureInfo* mtiBump = texDb.GetInfoByName(bumpName);
                        job.hasNativeNm = (mtiBump != nullptr && !mtiBump->bump_name.empty());
                        if (job.hasNativeNm && isUniqueTex(mtiBump->bump_name)) {
                            job.nativeNmName = mtiBump->bump_name;
                        }
                        if (mtiBump && !mtiBump->det_name.empty() && isUniqueTex(mtiBump->det_name)) {
                            job.bumpDetName = mtiBump->det_name;
                        }
                    }
                    const MetroTextureInfo* mti = texDb.GetInfoByName(textureName);
                    if (mti && !mti->det_name.empty() && isUniqueTex(mti->det_name)) {
                        job.diffDetName = mti->det_name;
                    }
                }
                texJobs.push_back(std::move(job));
            }
        }

        const size_t stepBase = curStep;
        const size_t maxThreads = ResolveExportThreadCount(opts.exportMaxThreads);
        std::mutex texMtx;
        std::atomic<size_t> doneTex{ 0 };
        std::atomic<bool> cancelledInTex{ false };

        ParallelForIndexed(texJobs.size(), maxThreads, opts.cancelFlag, [&](size_t ji) {
            if (cancelledInTex.load(std::memory_order_relaxed) || IsCancelRequested(opts)) {
                cancelledInTex.store(true, std::memory_order_relaxed);
                return;
            }
            const SceneTexJob& job = texJobs[ji];
            MyArray<fs::path> localWritten;
            auto localSaveDirect = [&](const CharString& texKey, const bool stripAlpha) {
                TextureSaveHelper(folderPath, opts, texKey, false, 0, localWritten, false, false, stripAlpha);
            };

            SaveSmartModelDiffuseTexture(folderPath, opts, job.rawTexName, job.intent, localWritten, localSaveDirect);

            bool convertedBump = false;
            if (!IsCancelRequested(opts)) {
                const size_t inherited = opts.txMipPolicy.syncBumpWithAlbedo ? job.albedoOverride : 0;
                if (!job.bumpName.empty()) {
                    const size_t beforeBump = localWritten.size();
                    TextureSaveHelper(folderPath, opts, job.bumpName, false, inherited, localWritten, true, job.hasNativeNm);
                    convertedBump = (localWritten.size() > beforeBump);
                }
                if (!job.nativeNmName.empty() && !IsCancelRequested(opts)) {
                    TextureSaveHelper(folderPath, opts, job.nativeNmName, false, inherited, localWritten, false, false);
                }
                if (!job.bumpDetName.empty() && !IsCancelRequested(opts)) {
                    SaveDetailTextureClean(folderPath, opts, job.bumpDetName, localWritten, localSaveDirect);
                }
                if (!job.diffDetName.empty() && !IsCancelRequested(opts)) {
                    SaveDetailTextureClean(folderPath, opts, job.diffDetName, localWritten, localSaveDirect);
                }
            }

            const size_t ordDone = doneTex.fetch_add(1, std::memory_order_relaxed) + 1;
            std::lock_guard<std::mutex> lock(texMtx);
            const size_t beforeCnt = res.writtenFiles.size();
            res.writtenFiles.insert(res.writtenFiles.end(), localWritten.begin(), localWritten.end());
            const size_t added = res.writtenFiles.size() - beforeCnt;
            if (added > 0) {
                const CharString mapList = FormatWrittenMapsList(res.writtenFiles, beforeCnt);
                if (!EmitProgress(opts, (std::min)(stepBase + ordDone, totalSteps), totalSteps, ExtractionStage::Textures, job.shortTex,
                        convertedBump ? "PBR" : "TEX",
                        job.shortTex + " -> " + (mapList.empty() ? (std::to_string(added) + " texture(s)") : (mapList + " (" + std::to_string(added) + ")")))) {
                    cancelledInTex.store(true, std::memory_order_relaxed);
                }
            } else if (!EmitProgress(opts, (std::min)(stepBase + ordDone, totalSteps), totalSteps, ExtractionStage::Textures, job.shortTex)) {
                cancelledInTex.store(true, std::memory_order_relaxed);
            }
        });

        curStep = (std::min)(stepBase + texJobs.size(), totalSteps);
        if (cancelledInTex.load(std::memory_order_relaxed) || IsCancelRequested(opts)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }

        if (hasEyeAdd) {
            SaveEyeCorneaHelperTexture(folderPath, opts, res.writtenFiles);
            EmitProgress(opts, totalSteps, totalSteps, ExtractionStage::Textures, "act_eyeball_cornea", "OK",
                "Generated cornea helper (RGBA)");
        }
    }

    // Export companion FaceFX voice audio beside the scene FBX when ActiveClipAnim includes FaceFX speech
    if (!opts.mdlSaveAsObj && spec.poseMode == ScenePoseMode::ActiveClipAnim &&
        spec.primaryAnimLayers.enableFaceFX && spec.primaryAnimLayers.exportFaceFxAudio &&
        !IsCancelRequested(opts) && rawModels[0] && rawModels[0]->GetSkeleton()) {
        MetroFaceFX ownedSceneFx;
        const MetroFaceFX* fxPtr = spec.runtimePrimaryFaceFX;
        if (!fxPtr || !fxPtr->IsLoaded()) {
            bool loadedFx = false;
            if (!spec.primaryAnimLayers.faceFxActorVfsPath.empty()) {
                const MyHandle fxH = mfs.FindFile(spec.primaryAnimLayers.faceFxActorVfsPath);
                if (fxH != kInvalidHandle) {
                    MemStream fxSt = mfs.OpenFileStream(fxH);
                    if (fxSt && ownedSceneFx.LoadFromData(fxSt, spec.primaryAnimLayers.faceFxActorVfsPath)) {
                        ownedSceneFx.BindToSkeleton(rawModels[0]->GetSkeleton());
                        loadedFx = true;
                    }
                }
            }
            if (!loadedFx && MetroFaceFX::FindAndLoadForSkeleton(rawModels[0]->GetSkeleton(), ownedSceneFx, spec.primaryAnimLayers.faceFxLang)) {
                ownedSceneFx.BindToSkeleton(rawModels[0]->GetSkeleton());
                loadedFx = true;
            }
            if (loadedFx) {
                fxPtr = &ownedSceneFx;
            }
        }
        int fxIdx = spec.primaryAnimLayers.faceFxAnimIdx;
        if (fxIdx < 0 && fxPtr && fxPtr->IsLoaded() && !spec.primaryAnimLayers.faceFxAnimName.empty()) {
            fxIdx = fxPtr->FindAnim(spec.primaryAnimLayers.faceFxAnimName);
        }
        if (fxPtr && fxPtr->IsLoaded() && fxIdx >= 0 && scast<size_t>(fxIdx) < fxPtr->GetNumAnims()) {
            ExportFaceFxCompanionAudio(fxPtr, scast<size_t>(fxIdx), spec.primaryAnimLayers.faceFxLang,
                                       opts, outPath, res, totalSteps, totalSteps);
        }
    }

    res.ok = res.errors.empty();
    if (!res.ok) {
        res.error = "Completed with " + std::to_string(res.errors.size()) + " warning/error(s). First: " + res.errors.front();
    }
    res.filesProcessed = loadedCount;
    EmitProgress(opts, totalSteps, totalSteps, ExtractionStage::Finalizing, outFileName,
        res.ok ? "OK" : "ERR",
        "Viewport scene complete: " + std::to_string(loadedCount) + " part(s), " + std::to_string(res.writtenFiles.size()) + " file(s)");
    return res;
}

ExtractionResult ExtractionService::ExtractMotion(MetroModel* model,
                                                  size_t motionIdx,
                                                  const fs::path& outPath,
                                                  const ModelExportOptions* overrideOpts,
                                                  const ExtractionEventFn& progressEventCb,
                                                  const std::atomic<bool>* cancelFlag) {
    ExtractionResult res;
    if (!model || motionIdx >= model->GetNumMotions() || outPath.empty()) {
        RecordError(res, "Invalid model, motion index, or output path");
        return res;
    }

    const CharString outFileName = outPath.filename().u8string();
    if (!EmitProgressDirect(progressEventCb, cancelFlag, 0, 2, ExtractionStage::Preparing, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    CharString dirErr;
    if (outPath.has_parent_path() && !EnsureDirectoryReady(outPath.parent_path(), dirErr)) {
        RecordError(res, dirErr);
        EmitProgressDirect(progressEventCb, cancelFlag, 0, 2, ExtractionStage::Preparing, outFileName, "ERR", dirErr, LogLevel::Error);
        return res;
    }

    ModelExportOptions animOpts;
    AnimLayerExportConfig defaultAnimLayers;
    if (overrideOpts) {
        animOpts = *overrideOpts;
    } else {
        const MEXSettings& s = MEXSettings::Get();
        animOpts.scaleMode = s.extraction.modelScaleMode;
        animOpts.exportLocatorsAndAux = s.extraction.modelExportLocators;
        animOpts.applyBaseFacePose = s.extraction.modelApplyBaseFacePose;
        defaultAnimLayers = s.BuildDefaultAnimLayerConfig();
        animOpts.animLayers = &defaultAnimLayers;
    }

    if (!EmitProgressDirect(progressEventCb, cancelFlag, 1, 2, ExtractionStage::Geometry, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    const size_t fbxOptions = MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation;
    if (!model->SaveAsFBX(outPath, fbxOptions, animOpts, motionIdx)) {
        RecordError(res, "Failed to export motion to FBX: " + outPath.u8string());
        EmitProgressDirect(progressEventCb, cancelFlag, 1, 2, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    res.ok = true;
    res.filesProcessed = 1;
    res.writtenFiles.push_back(outPath);
    EmitProgressDirect(progressEventCb, cancelFlag, 2, 2, ExtractionStage::Finalizing, outFileName, "OK",
        "Animation exported: " + outFileName);
    return res;
}

ExtractionResult ExtractionService::ExtractMotionsBatch(MetroModel* model,
                                                        const MotionBatchExportSpec& spec,
                                                        const ExtractionOptions& opts,
                                                        const fs::path& outPathOrFolder) {
    ExtractionResult res;
    if (!model || !model->GetSkeleton() || outPathOrFolder.empty()) {
        RecordError(res, "Invalid animated model or output path");
        return res;
    }

    const bool wantsFaceFx = spec.animLayers.enableFaceFX &&
                             (!spec.faceFxAnimIndices.empty() ||
                              spec.animLayers.faceFxAnimIdx >= 0 ||
                              !spec.animLayers.faceFxAnimName.empty());

    // Resolve FaceFX actor on demand when needed (so both FBX and optional companion audio work in headless/GUI)
    MetroFaceFX ownedFaceFx;
    const MetroFaceFX* fxPtr = spec.runtimeFaceFX ? spec.runtimeFaceFX : opts.runtimeFaceFX;
    if (wantsFaceFx && (!fxPtr || !fxPtr->IsLoaded())) {
        bool loadedFx = false;
        if (!spec.animLayers.faceFxActorVfsPath.empty()) {
            const MyHandle fxH = MetroFileSystem::Get().FindFile(spec.animLayers.faceFxActorVfsPath);
            if (fxH != kInvalidHandle) {
                MemStream fxStream = MetroFileSystem::Get().OpenFileStream(fxH);
                if (fxStream && ownedFaceFx.LoadFromData(fxStream, spec.animLayers.faceFxActorVfsPath)) {
                    ownedFaceFx.BindToSkeleton(model->GetSkeleton());
                    loadedFx = true;
                }
            }
        }
        if (!loadedFx && MetroFaceFX::FindAndLoadForSkeleton(model->GetSkeleton(), ownedFaceFx, spec.animLayers.faceFxLang)) {
            ownedFaceFx.BindToSkeleton(model->GetSkeleton());
            loadedFx = true;
        }
        if (loadedFx) {
            fxPtr = &ownedFaceFx;
        }
    }

    AnimLayerExportConfig resolvedLayers = spec.animLayers;
    MyArray<int> validFaceFxIndices;
    if (wantsFaceFx && fxPtr && fxPtr->IsLoaded()) {
        const size_t nFx = fxPtr->GetNumAnims();
        MyArray<uint8_t> seenFx(nFx, 0u);
        if (!spec.faceFxAnimIndices.empty()) {
            for (int fxi : spec.faceFxAnimIndices) {
                if (fxi >= 0 && scast<size_t>(fxi) < nFx && !seenFx[scast<size_t>(fxi)]) {
                    seenFx[scast<size_t>(fxi)] = 1u;
                    validFaceFxIndices.push_back(fxi);
                }
            }
        } else {
            if (resolvedLayers.faceFxAnimIdx < 0 && !resolvedLayers.faceFxAnimName.empty()) {
                resolvedLayers.faceFxAnimIdx = fxPtr->FindAnim(resolvedLayers.faceFxAnimName);
            }
            if (resolvedLayers.faceFxAnimIdx >= 0 && scast<size_t>(resolvedLayers.faceFxAnimIdx) < nFx) {
                validFaceFxIndices.push_back(resolvedLayers.faceFxAnimIdx);
            }
        }
        if (!validFaceFxIndices.empty()) {
            resolvedLayers.faceFxAnimIdx = validFaceFxIndices.front();
        }
    }

    const bool hasFaceFx = resolvedLayers.enableFaceFX && !validFaceFxIndices.empty() && fxPtr && fxPtr->IsLoaded();
    const bool isStandaloneFaceFx = hasFaceFx && (resolvedLayers.faceFxStandalone || spec.motionIndices.empty());
    const bool isBatchFaceFx = hasFaceFx && (validFaceFxIndices.size() > 1);

    // Filter valid unique motion indices
    MyArray<size_t> validMotions;
    if (!isStandaloneFaceFx) {
        const size_t nM = model->GetNumMotions();
        MyArray<uint8_t> seen(nM, 0u);
        for (size_t idx : spec.motionIndices) {
            if (idx < nM && !seen[idx]) {
                seen[idx] = 1u;
                validMotions.push_back(idx);
            }
        }
    }

    if (!isStandaloneFaceFx && validMotions.empty()) {
        RecordError(res, wantsFaceFx ? "Requested FaceFX clip or actor could not be resolved"
                                     : "No valid animations selected for export");
        return res;
    }

    const bool wantFxAudio = hasFaceFx && (spec.exportFaceFxAudio || resolvedLayers.exportFaceFxAudio);
    const bool isSharedLibrary = (!hasFaceFx && spec.exportAsSharedSkeletonLibrary);
    const bool outLooksLikeFbxFile = (ToLowerAsciiExt(outPathOrFolder.extension().u8string()) == ".fbx");
    const bool multiSeparateFaceFx = (hasFaceFx && spec.separateFiles && (isBatchFaceFx || !outLooksLikeFbxFile));
    const bool multiSeparateMotions = (!hasFaceFx && (isSharedLibrary || (validMotions.size() > 1 && spec.separateFiles)));
    const bool multiSeparate = multiSeparateFaceFx || multiSeparateMotions;

    const size_t plannedClipWork = multiSeparateFaceFx
        ? validFaceFxIndices.size()
        : (multiSeparateMotions ? validMotions.size() : 1u);
    const size_t plannedAudioWork = wantFxAudio ? validFaceFxIndices.size() : 0u;
    const size_t totalSteps = plannedClipWork +
                              (spec.includeMesh && spec.saveTextures ? 1u : 0u) +
                              plannedAudioWork + 1u;
    size_t curStep = 0;

    if (!EmitProgress(opts, curStep, totalSteps, ExtractionStage::Preparing, outPathOrFolder.filename().u8string())) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    MyArray<CharString> sharedOpaqueAlphaKeys;
    if (spec.includeMesh && !isSharedLibrary) {
        CollectSharedOpaqueAlphaTextureKeys(model, opts.mdlExcludeCollision, false, sharedOpaqueAlphaKeys);
    }

    ModelExportOptions modelOpts;
    modelOpts.excludeCollision          = opts.mdlExcludeCollision;
    modelOpts.scaleMode                 = opts.mdlScaleMode;
    modelOpts.relativeTexturePaths      = opts.mdlRelativeTexPaths;
    modelOpts.exportLocatorsAndAux      = opts.mdlExportLocators;
    modelOpts.exportUv1AndVao           = opts.mdlExportUv1AndVao;
    modelOpts.applyBaseFacePose         = isSharedLibrary ? false : resolvedLayers.applyBaseFacePose;
    modelOpts.textureExtension          = GetOutputTextureExtension(opts, false);
    modelOpts.bumpExportMode            = opts.txBumpMode;
    modelOpts.pbrExportRoughness        = opts.txPbrRoughness;
    modelOpts.pbrExportSpecular         = opts.txPbrSpecular;
    modelOpts.pbrExportHeight           = opts.txPbrHeight;
    modelOpts.linkSurfaceSetMaps        = !spec.saveTextures || opts.mdlSaveSurfaceSet;
    modelOpts.linkSynthesizedHelperMaps = spec.saveTextures;
    modelOpts.sharedOpaqueAlphaTexKeys  = (spec.includeMesh && !isSharedLibrary) ? &sharedOpaqueAlphaKeys : nullptr;
    resolvedLayers.faceFxStandalone     = isStandaloneFaceFx;
    if (isSharedLibrary) {
        resolvedLayers.applyBaseFacePose = false;
        resolvedLayers.enableFaceFX = false;
    }
    modelOpts.animLayers                = &resolvedLayers;
    modelOpts.overrideFaceFX            = fxPtr;
    if (!opts.txMipPolicy.textureVariantOverrides.empty()) {
        modelOpts.textureVariantOverrides = &opts.txMipPolicy.textureVariantOverrides;
    }

    bool animBatchCancelled = false;
    modelOpts.cancelFlag = opts.cancelFlag;
    modelOpts.outCancelled = &animBatchCancelled;
    if (!multiSeparate && opts.progressEventCb) {
        modelOpts.progressCb = [&](size_t done, size_t tot, const CharString& detail, const CharString& lTag, const CharString& lMsg) -> bool {
            if (IsCancelRequested(opts)) {
                animBatchCancelled = true;
                return false;
            }
            const float frac = (tot > 0) ? Clamp(scast<float>(done) / scast<float>(tot), 0.0f, 0.99f) : 0.0f;
            const float smoothPct = (totalSteps > 0)
                ? Clamp(((scast<float>(curStep) + frac) * 100.0f) / scast<float>(totalSteps), 0.0f, 99.5f)
                : -1.0f;
            const LogLevel lvl = (lTag == "WARN") ? LogLevel::Warning : ((lTag == "ERR") ? LogLevel::Error : LogLevel::Info);
            return EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry,
                                detail, lTag, lMsg, lvl, smoothPct);
        };
    }

    size_t fbxOptions = MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation;
    if (spec.includeMesh && !isSharedLibrary) {
        fbxOptions |= MetroModel::FBX_Export_Mesh;
        if (opts.mdlExcludeCollision) {
            fbxOptions |= MetroModel::FBX_Export_ExcludeCollision;
        }
    }

    fs::path texTargetFolder;
    MyArray<std::pair<int, fs::path>> exportedFxAudioPairs;

    if (multiSeparateFaceFx) {
        CharString dirErr;
        if (!EnsureDirectoryReady(outPathOrFolder, dirErr)) {
            RecordError(res, dirErr);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Preparing, outPathOrFolder.u8string(), "ERR", dirErr, LogLevel::Error);
            return res;
        }
        texTargetFolder = outPathOrFolder;

        const size_t bodyMotionForLayer = (!isStandaloneFaceFx && !validMotions.empty()) ? validMotions[0] : kInvalidValue;
        const CharString bodyPrefix = (bodyMotionForLayer != kInvalidValue)
            ? (SanitizeAnimFileName(model->GetMotionName(bodyMotionForLayer)) + "_")
            : CharString();

        MyArray<CharString> usedNames;
        MyArray<FbxAnimClipTask> fxTasks;
        fxTasks.reserve(validFaceFxIndices.size());

        for (int fxIdx : validFaceFxIndices) {
            if (IsCancelRequested(opts)) {
                res.cancelled = true;
                res.error = "Export cancelled by user";
                return res;
            }
            const FaceFXAnimInfo& fi = fxPtr->GetAnimInfo(scast<size_t>(fxIdx));
            const CharString safeFx = SanitizeAnimFileName(!fi.animName.empty() ? fi.animName : ("facefx_" + std::to_string(fxIdx)));
            CharString stem = bodyPrefix + safeFx;
            CharString lowerStem = ToLowerAsciiExt(stem);
            int dupIdx = 2;
            while (ContainsString(usedNames, lowerStem)) {
                stem = bodyPrefix + safeFx + "_" + std::to_string(dupIdx++);
                lowerStem = ToLowerAsciiExt(stem);
            }
            usedNames.push_back(lowerStem);

            FbxAnimClipTask task;
            task.motionIdx = bodyMotionForLayer;
            task.faceFxAnimIdx = fxIdx;
            task.outPath = outPathOrFolder / fs::u8path(stem + ".fbx");
            task.displayName = task.outPath.filename().u8string();
            exportedFxAudioPairs.push_back({ fxIdx, task.outPath });
            fxTasks.push_back(std::move(task));
        }

        const size_t stepBase = curStep;
        const CharString modelVfsPath = (opts.file != kInvalidHandle) ? MetroFileSystem::Get().GetFullPath(opts.file) : CharString();
        FbxWorkerBatchResult batchRes = RunParallelFbxAnimBatch(
            model, modelVfsPath, fxTasks, fbxOptions, modelOpts, opts,
            [&](size_t done, size_t, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                const LogLevel lvl = (lTag == "ERR") ? LogLevel::Error : LogLevel::Info;
                EmitProgress(opts, (std::min)(stepBase + done, totalSteps), totalSteps,
                             ExtractionStage::Geometry, detail, lTag, lMsg, lvl);
            });
        if (batchRes.cancelled || IsCancelRequested(opts)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }
        res.writtenFiles.insert(res.writtenFiles.end(), batchRes.writtenFiles.begin(), batchRes.writtenFiles.end());
        res.filesProcessed += batchRes.writtenFiles.size();
        for (const CharString& err : batchRes.errors) {
            RecordError(res, err);
        }
        curStep = (std::min)(stepBase + fxTasks.size(), totalSteps);
    } else if (isSharedLibrary) {
        CharString dirErr;
        if (!EnsureDirectoryReady(outPathOrFolder, dirErr)) {
            RecordError(res, dirErr);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Preparing, outPathOrFolder.u8string(), "ERR", dirErr, LogLevel::Error);
            return res;
        }

        SeparateAnimTaskPlan plan;
        BuildSeparateAnimTasksForModel(
            *model, validMotions, fs::path(), AnimPackagingMode::SeparateSubfolder,
            false, true, outPathOrFolder, true, spec.skipExistingSharedClips, res, plan);

        if (!plan.sharedTasks.empty()) {
            const size_t stepBase = curStep;
            const CharString modelVfsPath = (opts.file != kInvalidHandle) ? MetroFileSystem::Get().GetFullPath(opts.file) : CharString();
            FbxWorkerBatchResult batchRes = RunParallelFbxAnimBatch(
                model, modelVfsPath, plan.sharedTasks, fbxOptions, modelOpts, opts,
                [&](size_t done, size_t, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                    const LogLevel lvl = (lTag == "ERR") ? LogLevel::Error : LogLevel::Info;
                    EmitProgress(opts, (std::min)(stepBase + done, totalSteps), totalSteps,
                                 ExtractionStage::Geometry, detail, lTag, lMsg, lvl);
                });
            if (batchRes.cancelled || IsCancelRequested(opts)) {
                res.cancelled = true;
                res.error = "Export cancelled by user";
                return res;
            }
            res.writtenFiles.insert(res.writtenFiles.end(), batchRes.writtenFiles.begin(), batchRes.writtenFiles.end());
            res.filesProcessed += batchRes.writtenFiles.size();
            for (const CharString& err : batchRes.errors) {
                RecordError(res, err);
            }
            curStep = (std::min)(stepBase + plan.sharedTasks.size(), totalSteps);
        }

        const size_t totalSkipped = plan.skippedExistingShared + plan.skippedStaticOtherFace;
        res.skippedCount += totalSkipped;
        if (plan.skippedExistingShared > 0) {
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry,
                plan.sharedSkelDir.filename().u8string(), "SKIP",
                "Skipped " + std::to_string(plan.skippedExistingShared) + " existing clip(s) already on disk in " +
                plan.sharedSkelDir.filename().u8string());
        }
        if (plan.skippedStaticOtherFace > 0) {
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry,
                "_face", "SKIP",
                "Skipped " + std::to_string(plan.skippedStaticOtherFace) + " static 1-frame other-NPC face pose(s)");
        }
    } else if (multiSeparateMotions) {
        CharString dirErr;
        if (!EnsureDirectoryReady(outPathOrFolder, dirErr)) {
            RecordError(res, dirErr);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Preparing, outPathOrFolder.u8string(), "ERR", dirErr, LogLevel::Error);
            return res;
        }
        texTargetFolder = outPathOrFolder;

        MyArray<CharString> usedNames;
        MyArray<FbxAnimClipTask> animTasks;
        animTasks.reserve(validMotions.size());
        const CharString prefix = spec.fileNamePrefix.empty() ? CharString() : (SanitizeAnimFileName(spec.fileNamePrefix) + "@");
        for (size_t mi : validMotions) {
            if (IsCancelRequested(opts)) {
                res.cancelled = true;
                res.error = "Export cancelled by user";
                return res;
            }
            const CharString safeClip = SanitizeAnimFileName(model->GetMotionName(mi));
            CharString stem = prefix + safeClip;
            CharString lowerStem = ToLowerAsciiExt(stem);
            int dupIdx = 2;
            while (ContainsString(usedNames, lowerStem)) {
                stem = prefix + safeClip + "_" + std::to_string(dupIdx++);
                lowerStem = ToLowerAsciiExt(stem);
            }
            usedNames.push_back(lowerStem);

            FbxAnimClipTask task;
            task.motionIdx = mi;
            task.outPath = outPathOrFolder / fs::u8path(stem + ".fbx");
            task.displayName = task.outPath.filename().u8string();
            animTasks.push_back(std::move(task));
        }

        const size_t stepBase = curStep;
        const CharString modelVfsPath = (opts.file != kInvalidHandle) ? MetroFileSystem::Get().GetFullPath(opts.file) : CharString();
        FbxWorkerBatchResult batchRes = RunParallelFbxAnimBatch(
            model, modelVfsPath, animTasks, fbxOptions, modelOpts, opts,
            [&](size_t done, size_t, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                const LogLevel lvl = (lTag == "ERR") ? LogLevel::Error : LogLevel::Info;
                EmitProgress(opts, (std::min)(stepBase + done, totalSteps), totalSteps,
                             ExtractionStage::Geometry, detail, lTag, lMsg, lvl);
            });

        if (batchRes.cancelled || IsCancelRequested(opts)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }
        res.writtenFiles.insert(res.writtenFiles.end(), batchRes.writtenFiles.begin(), batchRes.writtenFiles.end());
        res.filesProcessed += batchRes.writtenFiles.size();
        for (const CharString& err : batchRes.errors) {
            RecordError(res, err);
        }
        curStep = (std::min)(stepBase + animTasks.size(), totalSteps);
    } else {
        fs::path targetFbxPath = outPathOrFolder;
        if (fs::is_directory(targetFbxPath) || !EndsWithCIExt(targetFbxPath.filename().u8string(), ".fbx")) {
            CharString dirErr;
            if (!EnsureDirectoryReady(targetFbxPath, dirErr)) {
                RecordError(res, dirErr);
                return res;
            }
            CharString baseName;
            if (isBatchFaceFx) {
                baseName = spec.fileNamePrefix.empty() ? CharString("facefx_batch") : (SanitizeAnimFileName(spec.fileNamePrefix) + "_facefx");
            } else if (isStandaloneFaceFx && fxPtr && fxPtr->IsLoaded() &&
                resolvedLayers.faceFxAnimIdx >= 0 && scast<size_t>(resolvedLayers.faceFxAnimIdx) < fxPtr->GetNumAnims()) {
                baseName = SanitizeAnimFileName(fxPtr->GetAnimInfo(scast<size_t>(resolvedLayers.faceFxAnimIdx)).animName) + "_facefx";
            } else if (validMotions.size() == 1) {
                baseName = SanitizeAnimFileName(model->GetMotionName(validMotions[0]));
            } else {
                baseName = spec.fileNamePrefix.empty() ? CharString("animations") : (SanitizeAnimFileName(spec.fileNamePrefix) + "_anims");
            }
            targetFbxPath = targetFbxPath / fs::u8path(baseName + ".fbx");
        } else if (targetFbxPath.has_parent_path()) {
            CharString dirErr;
            if (!EnsureDirectoryReady(targetFbxPath.parent_path(), dirErr)) {
                RecordError(res, dirErr);
                return res;
            }
        }

        texTargetFolder = targetFbxPath.parent_path();
        if (hasFaceFx) {
            if (validFaceFxIndices.size() == 1) {
                exportedFxAudioPairs.push_back({ validFaceFxIndices[0], targetFbxPath });
            } else {
                for (int fxIdx : validFaceFxIndices) {
                    const FaceFXAnimInfo& fi = fxPtr->GetAnimInfo(scast<size_t>(fxIdx));
                    const CharString safeFx = SanitizeAnimFileName(!fi.animName.empty() ? fi.animName : ("facefx_" + std::to_string(fxIdx)));
                    exportedFxAudioPairs.push_back({ fxIdx, targetFbxPath.parent_path() / fs::u8path(safeFx + ".fbx") });
                }
            }
        }
        const CharString outName = targetFbxPath.filename().u8string();

        if (!EmitProgress(opts, ++curStep, totalSteps, ExtractionStage::Geometry, outName)) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }

        bool savedOk = false;
        bool isolatedCancelled = false;
        CharString isolatedErr;
        if (isBatchFaceFx) {
            modelOpts.explicitFaceFxIndices = &validFaceFxIndices;
            const size_t bodyArg = (!isStandaloneFaceFx && !validMotions.empty()) ? validMotions[0] : kInvalidValue;
            if (validFaceFxIndices.size() >= kFbxHeavyEmbeddedMinClips && opts.file != kInvalidHandle) {
                MyArray<size_t> bodyWrap;
                if (bodyArg != kInvalidValue) bodyWrap.push_back(bodyArg);
                const CharString modelVfsPath = MetroFileSystem::Get().GetFullPath(opts.file);
                FbxWorkerBatchResult isoRes = RunIsolatedHeavyEmbeddedFbx(
                    modelVfsPath, targetFbxPath, fbxOptions, modelOpts, bodyWrap, opts,
                    [&](size_t done, size_t tot, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                        if (IsCancelRequested(opts)) return;
                        const float frac = (tot > 0) ? Clamp(scast<float>(done) / scast<float>(tot), 0.0f, 0.99f) : 0.0f;
                        const float smoothPct = (totalSteps > 0)
                            ? Clamp(((scast<float>(curStep) + frac) * 100.0f) / scast<float>(totalSteps), 0.0f, 99.5f)
                            : -1.0f;
                        const LogLevel lvl = (lTag == "WARN") ? LogLevel::Warning : ((lTag == "ERR") ? LogLevel::Error : LogLevel::Info);
                        EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry,
                                     detail.empty() ? outName : detail, lTag, lMsg, lvl, smoothPct);
                    });
                if (isoRes.usedOutOfProcessWorkers) {
                    savedOk = isoRes.ok;
                    isolatedCancelled = isoRes.cancelled;
                    if (!isoRes.errors.empty()) isolatedErr = isoRes.errors.front();
                } else {
                    savedOk = model->SaveAsFBX(targetFbxPath, fbxOptions, modelOpts, bodyArg);
                }
            } else {
                savedOk = model->SaveAsFBX(targetFbxPath, fbxOptions, modelOpts, bodyArg);
            }
            modelOpts.explicitFaceFxIndices = nullptr;
        } else if (isStandaloneFaceFx) {
            savedOk = model->SaveAsFBX(targetFbxPath, fbxOptions, modelOpts, kInvalidValue);
        } else if (validMotions.size() == 1) {
            savedOk = model->SaveAsFBX(targetFbxPath, fbxOptions, modelOpts, validMotions[0]);
        } else if (validMotions.size() >= kFbxHeavyEmbeddedMinClips && opts.file != kInvalidHandle) {
            const CharString modelVfsPath = MetroFileSystem::Get().GetFullPath(opts.file);
            FbxWorkerBatchResult isoRes = RunIsolatedHeavyEmbeddedFbx(
                modelVfsPath, targetFbxPath, fbxOptions, modelOpts, validMotions, opts,
                [&](size_t done, size_t tot, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                    if (IsCancelRequested(opts)) return;
                    const float frac = (tot > 0) ? Clamp(scast<float>(done) / scast<float>(tot), 0.0f, 0.99f) : 0.0f;
                    const float smoothPct = (totalSteps > 0)
                        ? Clamp(((scast<float>(curStep) + frac) * 100.0f) / scast<float>(totalSteps), 0.0f, 99.5f)
                        : -1.0f;
                    const LogLevel lvl = (lTag == "WARN") ? LogLevel::Warning : ((lTag == "ERR") ? LogLevel::Error : LogLevel::Info);
                    EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry,
                                 detail.empty() ? outName : detail, lTag, lMsg, lvl, smoothPct);
                });
            if (isoRes.usedOutOfProcessWorkers) {
                savedOk = isoRes.ok;
                isolatedCancelled = isoRes.cancelled;
                if (!isoRes.errors.empty()) isolatedErr = isoRes.errors.front();
            } else {
                modelOpts.explicitMotionIndices = &validMotions;
                savedOk = model->SaveAsFBX(targetFbxPath, fbxOptions, modelOpts, kInvalidValue);
                modelOpts.explicitMotionIndices = nullptr;
            }
        } else {
            modelOpts.explicitMotionIndices = &validMotions;
            savedOk = model->SaveAsFBX(targetFbxPath, fbxOptions, modelOpts, kInvalidValue);
            modelOpts.explicitMotionIndices = nullptr;
        }

        if (!savedOk) {
            if (isolatedCancelled || animBatchCancelled || IsCancelRequested(opts)) {
                res.cancelled = true;
                res.error = "Export cancelled by user";
                return res;
            }
            RecordError(res, isolatedErr.empty() ? ("Failed to export animation FBX: " + targetFbxPath.u8string()) : isolatedErr);
            EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outName, "ERR", res.error, LogLevel::Error);
            return res;
        }
        res.writtenFiles.push_back(targetFbxPath);
        res.filesProcessed++;
        CharString okMsg = isBatchFaceFx
            ? ("Multi-take FaceFX FBX (" + std::to_string(validFaceFxIndices.size()) + " clips, " +
               std::to_string(scast<int>(spec.animLayers.sampleFps)) + " FPS): " + outName)
            : (isStandaloneFaceFx
                ? ("FaceFX exported (" + std::to_string(scast<int>(spec.animLayers.sampleFps)) + " FPS): " + outName)
                : (validMotions.size() == 1
                    ? ("Animation exported: " + outName)
                    : ("Multi-take FBX (" + std::to_string(validMotions.size()) + " clips): " + outName)));
        EmitProgress(opts, curStep, totalSteps, ExtractionStage::Geometry, outName, "OK", okMsg);
    }

    if (spec.includeMesh && !isSharedLibrary && spec.saveTextures && !texTargetFolder.empty() && !IsCancelRequested(opts)) {
        ExtractionOptions texOpts = opts;
        texOpts.progressEventCb = nullptr;
        ExtractionResult texRes = ExtractModelTextures(model, texOpts, texTargetFolder);
        if (texRes.cancelled) {
            res.cancelled = true;
            res.error = "Export cancelled by user";
            return res;
        }
        res.writtenFiles.insert(res.writtenFiles.end(), texRes.writtenFiles.begin(), texRes.writtenFiles.end());
        ++curStep;
        EmitProgress(opts, curStep, totalSteps, ExtractionStage::Textures, texTargetFolder.filename().u8string(), "OK",
            "Model textures: " + std::to_string(texRes.writtenFiles.size()) + " file(s)");
    }

    if (wantFxAudio && !exportedFxAudioPairs.empty() && !IsCancelRequested(opts)) {
        if (exportedFxAudioPairs.size() == 1) {
            ++curStep;
            ExportFaceFxCompanionAudio(fxPtr, scast<size_t>(exportedFxAudioPairs[0].first), resolvedLayers.faceFxLang,
                                       opts, exportedFxAudioPairs[0].second, res, curStep, totalSteps);
        } else {
            const size_t audioStepBase = curStep;
            const size_t maxThreads = ResolveExportThreadCount(opts.exportMaxThreads);
            std::mutex audioMtx;
            std::atomic<size_t> doneAudio{ 0 };
            ParallelForIndexed(exportedFxAudioPairs.size(), maxThreads, opts.cancelFlag, [&](size_t ai) {
                if (IsCancelRequested(opts)) return;
                const int fxIdx = exportedFxAudioPairs[ai].first;
                const fs::path& fbxRef = exportedFxAudioPairs[ai].second;
                if (!fxPtr || !fxPtr->IsLoaded() || fxIdx < 0 || scast<size_t>(fxIdx) >= fxPtr->GetNumAnims()) return;
                const FaceFXAnimInfo& info = fxPtr->GetAnimInfo(scast<size_t>(fxIdx));
                CharString resolvedVfs;
                const MyHandle audioHandle = MetroFaceFX::ResolveAudioHandle(info.groupName, info.animName, resolvedLayers.faceFxLang, &resolvedVfs);
                if (audioHandle == kInvalidHandle) {
                    const size_t d = doneAudio.fetch_add(1, std::memory_order_relaxed) + 1;
                    std::lock_guard<std::mutex> lk(audioMtx);
                    const CharString warn = "FaceFX audio not found for '" + info.groupName + "/" + info.animName + "'";
                    res.warnings.push_back(warn);
                    EmitProgress(opts, (std::min)(audioStepBase + d, totalSteps), totalSteps, ExtractionStage::Finalizing,
                                 info.animName, "WARN", warn, LogLevel::Warning);
                    return;
                }
                MemStream stream = MetroFileSystem::Get().OpenFileStream(audioHandle);
                MetroSound sound;
                fs::path audioPath = fbxRef;
                audioPath.replace_extension(opts.sndSaveAsOgg ? ".ogg" : ".wav");
                SoundExportOptions fxWavOpts = opts.sndWavOptions;
                fxWavOpts.trimSilence = false; // Never shift FaceFX audio start timing relative to lip-sync keyframes
                const bool saved = stream && sound.LoadFromData(stream) &&
                                   (opts.sndSaveAsOgg ? sound.SaveAsOGG(audioPath) : sound.SaveAsWAV(audioPath, fxWavOpts));
                const size_t d = doneAudio.fetch_add(1, std::memory_order_relaxed) + 1;
                std::lock_guard<std::mutex> lk(audioMtx);
                if (saved) {
                    res.writtenFiles.push_back(audioPath);
                    EmitProgress(opts, (std::min)(audioStepBase + d, totalSteps), totalSteps, ExtractionStage::Finalizing,
                                 audioPath.filename().u8string(), "AUDIO",
                                 "FaceFX voice audio: " + audioPath.filename().u8string());
                } else {
                    const CharString warn = "Failed to export FaceFX audio: " + audioPath.filename().u8string();
                    res.warnings.push_back(warn);
                    EmitProgress(opts, (std::min)(audioStepBase + d, totalSteps), totalSteps, ExtractionStage::Finalizing,
                                 audioPath.filename().u8string(), "WARN", warn, LogLevel::Warning);
                }
            });
            curStep = (std::min)(audioStepBase + exportedFxAudioPairs.size(), totalSteps);
        }
    }

    res.ok = res.errors.empty() && (res.filesProcessed > 0 || (isSharedLibrary && res.skippedCount > 0));
    EmitProgress(opts, totalSteps, totalSteps, ExtractionStage::Finalizing, outPathOrFolder.filename().u8string(),
        res.ok ? "OK" : "ERR",
        "Export complete: " + std::to_string(res.writtenFiles.size()) + " file(s)" +
        (res.skippedCount > 0 ? (", skipped: " + std::to_string(res.skippedCount)) : ""));
    return res;
}

ExtractionResult ExtractionService::ExtractSound(const ExtractionOptions& opts, const fs::path& outPath) {
    ExtractionResult res;
    if (outPath.empty() || opts.file == kInvalidHandle) {
        RecordError(res, "Invalid sound handle or output path");
        return res;
    }

    const CharString outFileName = outPath.filename().u8string();
    if (!EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    CharString dirErr;
    if (outPath.has_parent_path() && !EnsureDirectoryReady(outPath.parent_path(), dirErr)) {
        RecordError(res, dirErr);
        EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName, "ERR", dirErr, LogLevel::Error);
        return res;
    }

    MemStream stream = MetroFileSystem::Get().OpenFileStream(opts.file);
    if (!stream) {
        RecordError(res, "Failed to open sound stream: " + outFileName);
        EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    if (!EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    MetroSound sound;
    if (!sound.LoadFromData(stream)) {
        RecordError(res, "Failed to load sound data: " + outFileName);
        EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    const bool saved = opts.sndSaveAsOgg ? sound.SaveAsOGG(outPath) : sound.SaveAsWAV(outPath, opts.sndWavOptions);
    if (!saved) {
        RecordError(res, "Failed to save sound file: " + outPath.u8string());
        EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    res.ok = true;
    res.filesProcessed = 1;
    res.writtenFiles.push_back(outPath);
    CharString savedMsg = "Audio saved: " + outFileName;
    if (!opts.sndSaveAsOgg) {
        const SoundExportOptions& wo = opts.sndWavOptions;
        if (wo.IsIdentity()) {
            savedMsg += " (WAV Original 16-bit)";
        } else {
            CharString spec;
            switch (wo.sampleRateMode) {
                case SoundSampleRateMode::Hz48000: spec += "48kHz"; break;
                case SoundSampleRateMode::Hz44100: spec += "44.1kHz"; break;
                case SoundSampleRateMode::Hz22050: spec += "22kHz"; break;
                default:                           spec += "OrigHz"; break;
            }
            if (wo.channelMode == SoundChannelMode::Mono)        spec += " Mono";
            else if (wo.channelMode == SoundChannelMode::Stereo) spec += " Stereo";
            switch (wo.bitDepth) {
                case SoundBitDepth::Pcm24:   spec += " 24-bit"; break;
                case SoundBitDepth::Float32: spec += " 32f"; break;
                default:                     spec += " 16-bit"; break;
            }
            switch (wo.normalizeMode) {
                case SoundNormalizeMode::PeakMinus1dB: spec += " -1dB"; break;
                case SoundNormalizeMode::PeakMinus3dB: spec += " -3dB"; break;
                case SoundNormalizeMode::PeakMinus6dB: spec += " -6dB"; break;
                default: break;
            }
            if (wo.removeDcOffset) spec += " DC";
            if (wo.trimSilence)    spec += " Trim";
            savedMsg += " (WAV " + spec + ")";
        }
    }
    EmitProgress(opts, 2, 2, ExtractionStage::Finalizing, outFileName, "OK", savedMsg);
    return res;
}

ExtractionResult ExtractionService::ExtractLocalization(const ExtractionOptions& opts, const fs::path& outPath) {
    ExtractionResult res;
    if (outPath.empty() || opts.file == kInvalidHandle) {
        RecordError(res, "Invalid localization handle or output path");
        return res;
    }

    const CharString outFileName = outPath.filename().u8string();
    if (!EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    CharString dirErr;
    if (outPath.has_parent_path() && !EnsureDirectoryReady(outPath.parent_path(), dirErr)) {
        RecordError(res, dirErr);
        EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName, "ERR", dirErr, LogLevel::Error);
        return res;
    }

    MemStream stream = MetroFileSystem::Get().OpenFileStream(opts.file);
    if (!stream) {
        RecordError(res, "Failed to open localization stream: " + outFileName);
        EmitProgress(opts, 0, 2, ExtractionStage::Preparing, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    if (!EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName)) {
        res.cancelled = true;
        res.error = "Export cancelled by user";
        return res;
    }

    MetroLocalization loc;
    if (!loc.LoadFromData(stream)) {
        RecordError(res, "Failed to parse localization file: " + outFileName);
        EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    if (!loc.SaveToExcel2003(outPath)) {
        RecordError(res, "Failed to save Excel 2003 XML: " + outPath.u8string());
        EmitProgress(opts, 1, 2, ExtractionStage::Geometry, outFileName, "ERR", res.error, LogLevel::Error);
        return res;
    }

    res.ok = true;
    res.filesProcessed = 1;
    res.writtenFiles.push_back(outPath);
    EmitProgress(opts, 2, 2, ExtractionStage::Finalizing, outFileName, "OK", "Localization saved: " + outFileName);
    return res;
}

void ExtractionService::ExportModelAttachmentsSubfolder(MyHandle hostModelHandle,
                                                        const fs::path& hostModelOutPath,
                                                        const ExtractionOptions& baseOpts,
                                                        ExtractionResult& acc) {
    if (baseOpts.raw || baseOpts.folderAttachmentsMode == FolderAttachmentsMode::Off) {
        return;
    }
    if (hostModelHandle == kInvalidHandle || hostModelOutPath.empty() || IsCancelRequested(baseOpts)) {
        return;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const CharString hostFullPath = mfs.GetFullPath(hostModelHandle);
    if (hostFullPath.empty()) {
        return;
    }

    // Load host model skeleton to validate bone/locator anchors against catalog
    MemStream hostStream = mfs.OpenFileStream(hostModelHandle);
    if (!hostStream) {
        return;
    }
    MetroModel hostMdl;
    if (!hostMdl.LoadFromData(hostStream, hostModelHandle)) {
        return;
    }
    const MetroSkeleton* hostSkel = hostMdl.GetSkeleton();

    MyArray<WeaponAttachOption> availOpts;
    if (WeaponAttachmentCatalog::IsHumanCharacterModel(hostFullPath)) {
        availOpts = WeaponAttachmentCatalog::GetOptionsForCharacter(hostFullPath, &mfs, hostSkel);
    } else {
        availOpts = WeaponAttachmentCatalog::GetOptionsForWeapon(hostFullPath, &mfs, hostSkel);
    }
    if (availOpts.empty()) {
        return;
    }

    MyArray<CharString> selectedIds;
    if (baseOpts.folderAttachmentsMode == FolderAttachmentsMode::ViewportOrDefault) {
        const bool snapshotMatchesHost = baseOpts.hasViewportAttachmentSnapshot &&
            (baseOpts.viewportAttachmentHostHandle == kInvalidHandle ||
             baseOpts.viewportAttachmentHostHandle == hostModelHandle);
        if (snapshotMatchesHost) {
            selectedIds = baseOpts.viewportActiveAttachmentIds;
        } else {
            selectedIds = WeaponAttachmentCatalog::GetCanonicalDefaultIds(availOpts);
        }
    } else if (baseOpts.folderAttachmentsMode == FolderAttachmentsMode::CanonicalDefault) {
        selectedIds = WeaponAttachmentCatalog::GetCanonicalDefaultIds(availOpts);
    } else {
        for (const WeaponAttachOption& opt : availOpts) {
            selectedIds.push_back(opt.id);
        }
    }

    MyArray<MyHandle> attHandles;
    for (const WeaponAttachOption& opt : availOpts) {
        if (opt.category == WeaponAttachCategory::ReloadSim ||
            opt.category == WeaponAttachCategory::ArmorBreakSim ||
            opt.category == WeaponAttachCategory::HudGadget) {
            continue;
        }
        if (!ContainsString(selectedIds, opt.id)) {
            continue;
        }
        for (const WeaponAttachPart& part : opt.parts) {
            const CharString vfsPath = WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, part);
            if (vfsPath.empty()) continue;
            const MyHandle ah = mfs.FindFile(vfsPath);
            if (ah == kInvalidHandle || ah == hostModelHandle) continue;
            if (std::find(attHandles.begin(), attHandles.end(), ah) == attHandles.end()) {
                attHandles.push_back(ah);
            }
        }
    }

    if (attHandles.empty()) {
        return;
    }

    const CharString attFolderName = hostModelOutPath.stem().u8string() + "_attachments";
    const fs::path attDir = hostModelOutPath.parent_path() / fs::u8path(attFolderName);
    CharString dirErr;
    if (!EnsureDirectoryReady(attDir, dirErr)) {
        RecordError(acc, dirErr);
        return;
    }

    // Pre-scan combined diffuse intents across all attachments in this subfolder
    MyDict<CharString, DiffuseExportIntent> attCombinedIntents;
    MyArray<CharString> attSharedKeys;
    if (baseOpts.mdlSaveWithTextures && attHandles.size() > 1) {
        bool dummyEye = false;
        for (MyHandle ah : attHandles) {
            if (IsCancelRequested(baseOpts)) {
                acc.cancelled = true;
                return;
            }
            MemStream st = mfs.OpenFileStream(ah);
            MetroModel probe;
            if (st && probe.LoadFromData(st, ah)) {
                ScanModelDiffuseIntents(&probe, baseOpts.mdlExcludeCollision, attCombinedIntents, dummyEye);
            }
        }
        for (const auto& kv : attCombinedIntents) {
            if (kv.second.usedByOpaque && kv.second.usedByAlpha) {
                attSharedKeys.push_back(kv.first);
            }
        }
    }

    MyArray<CharString> attDedupKeys;
    size_t exportedCount = 0;
    for (MyHandle ah : attHandles) {
        if (IsCancelRequested(baseOpts)) {
            acc.cancelled = true;
            return;
        }
        ExtractionOptions attOpts = baseOpts;
        attOpts.file = ah;
        attOpts.type = MetroAssetType::Model;
        attOpts.batch = true;
        attOpts.raw = false;
        attOpts.mdlSaveLods = false;
        attOpts.folderAttachmentsMode = FolderAttachmentsMode::Off; // never recurse
        attOpts.hasViewportAttachmentSnapshot = false;
        attOpts.viewportAttachmentHostHandle = kInvalidHandle;
        attOpts.viewportActiveAttachmentIds.clear();
        attOpts.preserveArchivePaths = false;
        attOpts.sharedAnimsRootOverride.clear();
        attOpts.explicitMotionIndices.clear();
        const CharString outName = MakeFileOutputName(ah, attOpts);
        if (baseOpts.progressEventCb) {
            attOpts.progressEventCb = [&](const ExtractionProgressEvent& aev) -> bool {
                if (IsCancelRequested(baseOpts)) return false;
                if (aev.logMessage.empty()) return true;
                ExtractionProgressEvent fwd = aev;
                fwd.current = 0;
                fwd.total = 0;
                fwd.progressOverridePct = -1.0f;
                fwd.itemLabel = attFolderName + "/" + outName;
                if (fwd.logTag == "MDL" || fwd.logTag == "OK") fwd.logTag = "ATT";
                return baseOpts.progressEventCb(fwd);
            };
        } else {
            attOpts.progressEventCb = nullptr;
        }

        const ExtractionResult sub = ExtractModelInternal(
            attOpts,
            attDir / fs::u8path(outName),
            attSharedKeys.empty() ? nullptr : &attSharedKeys,
            attCombinedIntents.empty() ? nullptr : &attCombinedIntents,
            &attDedupKeys);
        if (sub.cancelled) {
            acc.cancelled = true;
            return;
        }
        if (sub.ok) {
            ++exportedCount;
            acc.filesProcessed += sub.filesProcessed;
            acc.writtenFiles.insert(acc.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
        } else {
            for (const CharString& e : sub.errors) {
                RecordError(acc, attFolderName + "/" + outName + ": " + e);
            }
        }
    }

    if (exportedCount > 0) {
        EmitProgress(baseOpts, 0, 0, ExtractionStage::Geometry, attFolderName, "ATT",
            attFolderName + ": " + std::to_string(exportedCount) + " attachment(s)");
    }
}

bool ExtractionService::ExtractFolderRecursive(const ExtractionOptions& opts,
                                               MyHandle folder,
                                               const fs::path& outPath,
                                               size_t& progress,
                                               size_t totalFiles,
                                               ExtractionProgressFn& progressCb,
                                               ExtractionResult& acc,
                                               MyArray<CharString>& seenTextureKeys,
                                               MyArray<CharString>& folderExportedSkelKeys,
                                               const fs::path& folderSharedAnimsRoot) {
    if (IsCancelRequested(opts)) {
        acc.cancelled = true;
        return false;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const CharString& folderName = mfs.GetName(folder);

    fs::path curPath = folderName.empty() ? outPath : (outPath / folderName);
    CharString dirErr;
    if (!EnsureDirectoryReady(curPath, dirErr)) {
        RecordError(acc, dirErr);
        EmitProgress(opts, progress, totalFiles, ExtractionStage::Preparing, folderName, "ERR", dirErr, LogLevel::Error);
        return true; // Continue sibling folders per resilient batch policy
    }

    // Pre-scan direct child .model files in this folder when converting:
    // 1. Detect whether this folder contains .model files (so redundant raw .mesh sub-files can be skipped cleanly).
    // 2. When multiple sibling .model files share this output directory with textures enabled, unify their
    //    opaque+alpha shared texture keys so all sibling FBX/OBJ files agree on <stem>.<ext> vs <stem>_alpha.<ext>.
    size_t directModelCount = 0;
    MyArray<MyHandle> directModels;
    if (!opts.raw) {
        for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
            if (!mfs.IsFolder(child) && AppSession::DetectAssetType(child) == MetroAssetType::Model) {
                ++directModelCount;
                directModels.push_back(child);
            }
        }
    }
    const bool folderHasModels = (directModelCount > 0);

    MyArray<CharString> folderSharedKeys;
    MyDict<CharString, DiffuseExportIntent> folderCombinedIntents;
    if (!opts.raw && opts.mdlSaveWithTextures && directModelCount > 1) {
        bool dummyEye = false;
        for (MyHandle mh : directModels) {
            if (IsCancelRequested(opts)) {
                acc.cancelled = true;
                return false;
            }
            MemStream st = mfs.OpenFileStream(mh);
            MetroModel probe;
            if (st && probe.LoadFromData(st, mh)) {
                ScanModelDiffuseIntents(&probe, opts.mdlExcludeCollision, folderCombinedIntents, dummyEye);
                if (opts.mdlSaveLods) {
                    if (probe.HasLodModel(0)) ScanModelDiffuseIntents(probe.GetLodModel(0), opts.mdlExcludeCollision, folderCombinedIntents, dummyEye);
                    if (probe.HasLodModel(1)) ScanModelDiffuseIntents(probe.GetLodModel(1), opts.mdlExcludeCollision, folderCombinedIntents, dummyEye);
                }
            }
        }
        for (const auto& kv : folderCombinedIntents) {
            if (kv.second.usedByOpaque && kv.second.usedByAlpha) {
                folderSharedKeys.push_back(kv.first);
            }
        }
    }
    MyArray<CharString> folderModelDedupKeys;

    ExtractionOptions tmpCtx = opts;
    for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
        if (IsCancelRequested(opts)) {
            acc.cancelled = true;
            return false;
        }

        tmpCtx.file = child;
        tmpCtx.type = AppSession::DetectAssetType(child);

        if (mfs.IsFolder(child)) {
            if (!ExtractFolderRecursive(tmpCtx, child, curPath, progress, totalFiles, progressCb, acc, seenTextureKeys, folderExportedSkelKeys, folderSharedAnimsRoot)) {
                return false;
            }
        } else {
            ExtractionResult sub;
            bool wasSkipped = false;
            const CharString& childName = mfs.GetName(child);
            const CharString childFullPath = mfs.GetFullPath(child);

            // Wrap child rich progress callback so main folder bar stays monotonic while stage/log updates live
            ExtractionOptions itemCtx = tmpCtx;
            if (opts.progressEventCb) {
                itemCtx.progressEventCb = [&](const ExtractionProgressEvent& cev) -> bool {
                    if (IsCancelRequested(opts)) return false;
                    ExtractionProgressEvent fwd = cev;
                    fwd.current = progress;
                    fwd.total = totalFiles;
                    if (totalFiles > 0) {
                        float subFrac = 0.0f;
                        if (cev.progressOverridePct >= 0.0f) {
                            subFrac = Clamp(cev.progressOverridePct / 100.0f, 0.0f, 0.98f);
                        } else if (cev.total > 0) {
                            subFrac = Clamp(scast<float>(cev.current) / scast<float>(cev.total), 0.0f, 0.98f);
                        }
                        fwd.progressOverridePct = Clamp(((scast<float>(progress) + subFrac) * 100.0f) / scast<float>(totalFiles), 0.0f, 99.5f);
                    }
                    if (fwd.stage == ExtractionStage::Finalizing) {
                        fwd.stage = (tmpCtx.type == MetroAssetType::Texture) ? ExtractionStage::Textures : ExtractionStage::Geometry;
                    }
                    if (!fwd.itemLabel.empty() && fwd.itemLabel != childName) {
                        fwd.itemLabel = childName + " · " + fwd.itemLabel;
                    } else {
                        fwd.itemLabel = childName;
                    }
                    return opts.progressEventCb(fwd);
                };
            }

            if (opts.raw) {
                const bool isRawTextureFile = (tmpCtx.type == MetroAssetType::Texture) ||
                                              !ExtractVfsTextureRelativeKey(childFullPath).empty();
                if (isRawTextureFile && !opts.rawExportIncludeTextures) {
                    wasSkipped = true;
                } else {
                    sub = ExtractRawFile(itemCtx, curPath / childName);
                    if (sub.ok && tmpCtx.type == MetroAssetType::Model &&
                        opts.rawExportIncludeTextures && opts.mdlSaveWithTextures) {
                        MemStream st = mfs.OpenFileStream(child);
                        MetroModel rawMdl;
                        if (st && rawMdl.LoadFromData(st, child)) {
                            const size_t beforeTex = sub.writtenFiles.size();
                            ExtractRawModelTextures(&rawMdl, itemCtx, curPath, seenTextureKeys, sub.writtenFiles);
                            sub.filesProcessed += (sub.writtenFiles.size() - beforeTex);
                        }
                    }
                }
            } else {
                switch (tmpCtx.type) {
                    case MetroAssetType::Texture: {
                        // Deduplicate streamed mip tiers (.512c/.1024c/.2048c) so each logical texture is stitched & exported once
                        const CharString relKey = ExtractVfsTextureRelativeKey(childFullPath);
                        if (!relKey.empty()) {
                            const CharString norm = TextureMipResolver::NormalizeTextureKey(relKey);
                            bool dup = false;
                            for (const auto& s : seenTextureKeys) {
                                if (s == norm) { dup = true; break; }
                            }
                            if (!dup) {
                                seenTextureKeys.push_back(norm);
                                EmitProgress(opts, progress, totalFiles, ExtractionStage::Textures, childName);
                                TextureSaveHelper(curPath, itemCtx, relKey, false, 0, sub.writtenFiles, false, false);
                                sub.filesProcessed = sub.writtenFiles.size();
                                sub.ok = !sub.writtenFiles.empty();
                                if (sub.ok) {
                                    EmitProgress(opts, progress, totalFiles, ExtractionStage::Textures, childName,
                                        sub.writtenFiles.size() > 1 ? "PBR" : "OK",
                                        childName + " (" + std::to_string(sub.writtenFiles.size()) + " map(s))");
                                } else {
                                    RecordError(sub, "Failed to write texture: " + childName);
                                    EmitProgress(opts, progress, totalFiles, ExtractionStage::Textures, childName, "ERR", sub.error, LogLevel::Error);
                                }
                            } else {
                                wasSkipped = true;
                            }
                        } else {
                            fs::path filePath = curPath / MakeFileOutputName(child, itemCtx);
                            sub = ExtractTexture(itemCtx, filePath);
                        }
                    } break;
                    case MetroAssetType::Model: {
                        const fs::path mdlOutPath = curPath / MakeFileOutputName(child, itemCtx);
                        sub = ExtractModelInternal(
                            itemCtx,
                            mdlOutPath,
                            folderSharedKeys.empty() ? nullptr : &folderSharedKeys,
                            folderCombinedIntents.empty() ? nullptr : &folderCombinedIntents,
                            &folderModelDedupKeys,
                            &folderExportedSkelKeys,
                            &folderSharedAnimsRoot);
                        if (sub.ok && !sub.cancelled && opts.folderAttachmentsMode != FolderAttachmentsMode::Off) {
                            ExportModelAttachmentsSubfolder(child, mdlOutPath, itemCtx, acc);
                            if (acc.cancelled) {
                                sub.cancelled = true;
                            }
                        }
                    } break;
                    case MetroAssetType::Sound:
                        sub = ExtractSound(itemCtx, curPath / MakeFileOutputName(child, itemCtx));
                        break;
                    case MetroAssetType::Localization:
                        sub = ExtractLocalization(itemCtx, curPath / MakeFileOutputName(child, itemCtx));
                        break;
                    default:
                        if (opts.folderSkipAuxMeshFiles && folderHasModels && EndsWithCIExt(childName, ".mesh")) {
                            wasSkipped = true;
                        } else {
                            sub = ExtractRawFile(itemCtx, curPath / MakeFileOutputName(child, itemCtx));
                        }
                        break;
                }
            }

            if (sub.cancelled) {
                acc.cancelled = true;
                return false;
            }
            if (wasSkipped) {
                acc.skippedCount++;
            } else if (sub.ok) {
                acc.filesProcessed += sub.filesProcessed;
                acc.writtenFiles.insert(acc.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
            } else {
                if (!sub.errors.empty()) {
                    for (const CharString& e : sub.errors) {
                        RecordError(acc, e);
                    }
                } else if (!sub.error.empty()) {
                    RecordError(acc, childFullPath + ": " + sub.error);
                } else {
                    RecordError(acc, "Failed to export: " + childFullPath);
                }
            }

            progress++;
            const ExtractionStage curStage = (tmpCtx.type == MetroAssetType::Texture)
                ? ExtractionStage::Textures : ExtractionStage::Geometry;
            if (!EmitProgress(opts, progress, totalFiles, curStage, childName)) {
                acc.cancelled = true;
                return false;
            }
            if (progressCb) {
                if (!progressCb(progress, totalFiles, childFullPath)) {
                    acc.cancelled = true;
                    return false;
                }
            }
        }
    }
    return true;
}

namespace {

    struct BatchFileEntry {
        MyHandle       handle = kInvalidHandle;
        MetroAssetType type = MetroAssetType::Unknown;
        fs::path       outDir;
        CharString     fileName;
        CharString     fullPath;
        bool           folderHasModels = false;
    };

    struct BatchModelDirGroup {
        fs::path                                 outDir;
        MyArray<BatchFileEntry>                  models;
        MyArray<CharString>                      sharedKeys;
        MyDict<CharString, ExtractionService::DiffuseExportIntent> combinedIntents;
        MyArray<CharString>                      dedupKeys;
    };

    static void CollectFolderEntriesRecursive(const ExtractionOptions& opts,
                                              MyHandle folder,
                                              const fs::path& outPath,
                                              ExtractionResult& acc,
                                              MyArray<BatchFileEntry>& outEntries,
                                              size_t& skippedInline) {
        if (IsCancelRequested(opts)) {
            acc.cancelled = true;
            return;
        }
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const CharString& folderName = mfs.GetName(folder);
        const fs::path curPath = folderName.empty() ? outPath : (outPath / folderName);

        CharString dirErr;
        if (!EnsureDirectoryReady(curPath, dirErr)) {
            RecordError(acc, dirErr);
            EmitProgress(opts, 0, 0, ExtractionStage::Preparing, folderName, "ERR", dirErr, LogLevel::Error);
            return; // Resilient batch policy: continue sibling folders
        }

        bool folderHasModels = false;
        if (!opts.raw) {
            for (MyHandle ch = mfs.GetFirstChild(folder); ch != kInvalidHandle; ch = mfs.GetNextChild(ch)) {
                if (!mfs.IsFolder(ch) && AppSession::DetectAssetType(ch) == MetroAssetType::Model) {
                    folderHasModels = true;
                    break;
                }
            }
        }

        for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
            if (IsCancelRequested(opts)) {
                acc.cancelled = true;
                return;
            }
            if (mfs.IsFolder(child)) {
                CollectFolderEntriesRecursive(opts, child, curPath, acc, outEntries, skippedInline);
                if (acc.cancelled) return;
            } else {
                BatchFileEntry e;
                e.handle = child;
                e.type = AppSession::DetectAssetType(child);
                e.outDir = curPath;
                e.fileName = mfs.GetName(child);
                e.fullPath = mfs.GetFullPath(child);
                e.folderHasModels = folderHasModels;
                outEntries.push_back(std::move(e));
            }
        }
    }

} // namespace

ExtractionResult ExtractionService::ExtractFolder(const ExtractionOptions& opts,
                                                  const fs::path& outFolder,
                                                  ExtractionProgressFn progressCb) {
    ExtractionResult acc;
    if (outFolder.empty() || opts.file == kInvalidHandle) {
        RecordError(acc, "Invalid folder handle or output directory");
        return acc;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (!mfs.IsFolder(opts.file)) {
        RecordError(acc, "Handle is not a folder");
        return acc;
    }

    CharString rootErr;
    if (!EnsureDirectoryReady(outFolder, rootErr)) {
        RecordError(acc, rootErr);
        EmitProgress(opts, 0, 1, ExtractionStage::Preparing, outFolder.u8string(), "ERR", rootErr, LogLevel::Error);
        return acc;
    }

    const size_t totalFiles = mfs.CountFilesInFolder(opts.file);
    const size_t safeTotal = (std::max)(scast<size_t>(1), totalFiles);
    const CharString rootName = mfs.GetName(opts.file);
    ExtractionOptions batchOpts = opts;
    batchOpts.batch = true;
    const CharString cfgSummary = FormatOptionsAuditSummary(batchOpts);
    TelemetryLog::Get().Push(LogLevel::Info, "Export",
        "Start folder export: " + mfs.GetFullPath(opts.file) + " -> " + outFolder.u8string() +
        " (" + std::to_string(totalFiles) + " items) | " + cfgSummary);

    if (!EmitProgress(opts, 0, safeTotal, ExtractionStage::Preparing,
            "Подготовка " + rootName + " (" + std::to_string(totalFiles) + " файлов)",
            "CFG", cfgSummary)) {
        acc.cancelled = true;
        acc.error = "Export cancelled by user";
        return acc;
    }
    if (!EmitProgress(opts, 0, safeTotal, ExtractionStage::Preparing,
            "Сканирование " + rootName + " (" + std::to_string(totalFiles) + " файлов)",
            "OK", "Folder '" + rootName + "': " + std::to_string(totalFiles) + " item(s)")) {
        acc.cancelled = true;
        acc.error = "Export cancelled by user";
        return acc;
    }

    fs::path collectBaseDir = outFolder;
    if (batchOpts.preserveArchivePaths) {
        CharString folderFull = mfs.GetFullPath(opts.file);
        while (!folderFull.empty() && (folderFull.back() == '\\' || folderFull.back() == '/')) {
            folderFull.pop_back();
        }
        const fs::path folderRelParent = fs::u8path(folderFull).parent_path();
        if (!folderRelParent.empty()) {
            collectBaseDir = outFolder / folderRelParent;
        }
    }

    MyArray<BatchFileEntry> entries;
    entries.reserve(totalFiles);
    size_t dummySkip = 0;
    CollectFolderEntriesRecursive(batchOpts, opts.file, collectBaseDir, acc, entries, dummySkip);
    if (acc.cancelled || IsCancelRequested(opts)) {
        acc.cancelled = true;
        acc.ok = false;
        acc.error = "Export cancelled by user";
        return acc;
    }

    const size_t maxThreads = ResolveExportThreadCount(batchOpts.exportMaxThreads);
    const fs::path folderSharedAnimsRoot = batchOpts.preserveArchivePaths
        ? outFolder
        : (rootName.empty() ? outFolder : (outFolder / rootName));
    std::atomic<size_t> progressAtom{ 0 };
    std::mutex accMtx;

    auto reportItemDone = [&](ExtractionStage st, const CharString& name, const CharString& fullPath,
                              const CharString& logTag = CharString(), const CharString& logMsg = CharString(),
                              LogLevel lvl = LogLevel::Info) -> bool {
        const size_t curP = progressAtom.fetch_add(1, std::memory_order_relaxed) + 1;
        std::lock_guard<std::mutex> lock(accMtx);
        if (!EmitProgress(opts, (std::min)(curP, safeTotal), safeTotal, st, name, logTag, logMsg, lvl)) {
            return false;
        }
        if (progressCb) {
            if (!progressCb((std::min)(curP, safeTotal), totalFiles, fullPath)) {
                return false;
            }
        }
        return true;
    };

    // RAW folder mode: parallel across all CPU cores
    if (batchOpts.raw) {
        MyArray<CharString> seenRawTexKeys;
        std::mutex rawTexMtx;
        std::atomic<bool> localCancel{ false };

        ParallelForIndexed(entries.size(), maxThreads, batchOpts.cancelFlag, [&](size_t idx) {
            if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                localCancel.store(true, std::memory_order_relaxed);
                return;
            }
            const BatchFileEntry& e = entries[idx];
            const bool isRawTextureFile = (e.type == MetroAssetType::Texture) ||
                                          !ExtractVfsTextureRelativeKey(e.fullPath).empty();
            if (isRawTextureFile && !batchOpts.rawExportIncludeTextures) {
                {
                    std::lock_guard<std::mutex> lock(accMtx);
                    acc.skippedCount++;
                }
                if (!reportItemDone(ExtractionStage::Geometry, e.fileName, e.fullPath)) {
                    localCancel.store(true, std::memory_order_relaxed);
                }
                return;
            }

            ExtractionOptions itemCtx = batchOpts;
            itemCtx.file = e.handle;
            itemCtx.type = e.type;
            itemCtx.progressEventCb = nullptr;
            ExtractionResult sub = ExtractRawFile(itemCtx, e.outDir / e.fileName);
            if (sub.ok && e.type == MetroAssetType::Model &&
                batchOpts.rawExportIncludeTextures && batchOpts.mdlSaveWithTextures) {
                MemStream st = mfs.OpenFileStream(e.handle);
                MetroModel rawMdl;
                if (st && rawMdl.LoadFromData(st, e.handle)) {
                    MyArray<fs::path> texWritten;
                    {
                        std::lock_guard<std::mutex> tLock(rawTexMtx);
                        ExtractRawModelTextures(&rawMdl, itemCtx, e.outDir, seenRawTexKeys, texWritten);
                    }
                    sub.filesProcessed += texWritten.size();
                    sub.writtenFiles.insert(sub.writtenFiles.end(), texWritten.begin(), texWritten.end());
                }
            }

            if (sub.cancelled) {
                localCancel.store(true, std::memory_order_relaxed);
                return;
            }
            {
                std::lock_guard<std::mutex> lock(accMtx);
                if (sub.ok) {
                    acc.filesProcessed += sub.filesProcessed;
                    acc.writtenFiles.insert(acc.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
                } else {
                    RecordError(acc, sub.error.empty() ? ("Failed to export: " + e.fullPath) : sub.error);
                }
            }
            if (!reportItemDone(ExtractionStage::Geometry, e.fileName, e.fullPath,
                                sub.ok ? "OK" : "ERR", sub.ok ? e.fileName : sub.error,
                                sub.ok ? LogLevel::Info : LogLevel::Error)) {
                localCancel.store(true, std::memory_order_relaxed);
            }
        });

        if (localCancel.load(std::memory_order_relaxed) || acc.cancelled || IsCancelRequested(opts)) {
            acc.cancelled = true;
            acc.ok = false;
            acc.error = "Export cancelled by user";
            return acc;
        }
    } else {
        // Converted folder mode: partition deterministically into parallel typed queues
        struct StandaloneTexTask {
            BatchFileEntry entry;
            CharString     relKey; // empty -> standalone ExtractTexture fallback
        };

        MyArray<CharString> seenTextureKeys;
        MyArray<StandaloneTexTask> standaloneTexTasks;
        MyArray<BatchFileEntry> soundTasks;
        MyArray<BatchFileEntry> locTasks;
        MyArray<BatchFileEntry> miscTasks;
        MyArray<BatchModelDirGroup> modelDirs;
        MyDict<CharString, size_t> dirKeyToGroupIdx;

        for (const BatchFileEntry& e : entries) {
            switch (e.type) {
                case MetroAssetType::Texture: {
                    const CharString relKey = ExtractVfsTextureRelativeKey(e.fullPath);
                    if (!relKey.empty()) {
                        const CharString norm = TextureMipResolver::NormalizeTextureKey(relKey);
                        if (ContainsString(seenTextureKeys, norm)) {
                            acc.skippedCount++;
                            progressAtom.fetch_add(1, std::memory_order_relaxed);
                        } else {
                            seenTextureKeys.push_back(norm);
                            standaloneTexTasks.push_back(StandaloneTexTask{ e, relKey });
                        }
                    } else {
                        standaloneTexTasks.push_back(StandaloneTexTask{ e, CharString() });
                    }
                } break;
                case MetroAssetType::Model: {
                    const CharString dk = ToLowerAsciiExt(e.outDir.u8string());
                    auto dit = dirKeyToGroupIdx.find(dk);
                    if (dit == dirKeyToGroupIdx.end()) {
                        dirKeyToGroupIdx[dk] = modelDirs.size();
                        BatchModelDirGroup g;
                        g.outDir = e.outDir;
                        g.models.push_back(e);
                        modelDirs.push_back(std::move(g));
                    } else {
                        modelDirs[dit->second].models.push_back(e);
                    }
                } break;
                case MetroAssetType::Sound:
                    soundTasks.push_back(e);
                    break;
                case MetroAssetType::Localization:
                    locTasks.push_back(e);
                    break;
                default:
                    if (batchOpts.folderSkipAuxMeshFiles && e.folderHasModels && EndsWithCIExt(e.fileName, ".mesh")) {
                        acc.skippedCount++;
                        progressAtom.fetch_add(1, std::memory_order_relaxed);
                    } else {
                        miscTasks.push_back(e);
                    }
                    break;
            }
        }

        std::atomic<bool> localCancel{ false };

        // 1. Standalone textures (parallel across all CPU cores!)
        if (!standaloneTexTasks.empty() && !localCancel.load(std::memory_order_relaxed)) {
            ParallelForIndexed(standaloneTexTasks.size(), maxThreads, batchOpts.cancelFlag, [&](size_t ti) {
                if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                    localCancel.store(true, std::memory_order_relaxed);
                    return;
                }
                const StandaloneTexTask& task = standaloneTexTasks[ti];
                ExtractionOptions itemCtx = batchOpts;
                itemCtx.file = task.entry.handle;
                itemCtx.type = MetroAssetType::Texture;
                itemCtx.progressEventCb = nullptr;

                ExtractionResult sub;
                if (!task.relKey.empty()) {
                    TextureSaveHelper(task.entry.outDir, itemCtx, task.relKey, false, 0, sub.writtenFiles, false, false);
                    sub.filesProcessed = sub.writtenFiles.size();
                    sub.ok = !sub.writtenFiles.empty();
                    if (!sub.ok && !IsCancelRequested(batchOpts)) {
                        RecordError(sub, "Failed to write texture: " + task.entry.fileName);
                    }
                } else {
                    sub = ExtractTexture(itemCtx, task.entry.outDir / MakeFileOutputName(task.entry.handle, itemCtx));
                }

                if (sub.cancelled || IsCancelRequested(batchOpts)) {
                    localCancel.store(true, std::memory_order_relaxed);
                    return;
                }
                {
                    std::lock_guard<std::mutex> lock(accMtx);
                    if (sub.ok) {
                        acc.filesProcessed += sub.filesProcessed;
                        acc.writtenFiles.insert(acc.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
                    } else {
                        RecordError(acc, sub.error.empty() ? ("Failed to write texture: " + task.entry.fileName) : sub.error);
                    }
                }
                const CharString mapList = FormatWrittenMapsList(sub.writtenFiles, 0);
                const CharString msg = sub.ok
                    ? (task.entry.fileName + " -> " + (mapList.empty() ? (std::to_string(sub.writtenFiles.size()) + " map(s)") : (mapList + " (" + std::to_string(sub.writtenFiles.size()) + ")")))
                    : sub.error;
                if (!reportItemDone(ExtractionStage::Textures, task.entry.fileName, task.entry.fullPath,
                                    sub.ok ? (sub.writtenFiles.size() > 1 ? "PBR" : "TEX") : "ERR",
                                    msg, sub.ok ? LogLevel::Info : LogLevel::Error)) {
                    localCancel.store(true, std::memory_order_relaxed);
                }
            });
        }

        // 2. Sounds, Localization, Misc raw files (parallel across all CPU cores!)
        auto runSimpleParallel = [&](const MyArray<BatchFileEntry>& list, int kind) {
            if (list.empty() || localCancel.load(std::memory_order_relaxed)) return;
            ParallelForIndexed(list.size(), maxThreads, batchOpts.cancelFlag, [&](size_t idx) {
                if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                    localCancel.store(true, std::memory_order_relaxed);
                    return;
                }
                const BatchFileEntry& e = list[idx];
                ExtractionOptions itemCtx = batchOpts;
                itemCtx.file = e.handle;
                itemCtx.type = e.type;
                itemCtx.progressEventCb = nullptr;
                const fs::path dstPath = e.outDir / MakeFileOutputName(e.handle, itemCtx);
                ExtractionResult sub;
                if (kind == 0)      sub = ExtractSound(itemCtx, dstPath);
                else if (kind == 1) sub = ExtractLocalization(itemCtx, dstPath);
                else                sub = ExtractRawFile(itemCtx, dstPath);

                if (sub.cancelled || IsCancelRequested(batchOpts)) {
                    localCancel.store(true, std::memory_order_relaxed);
                    return;
                }
                {
                    std::lock_guard<std::mutex> lock(accMtx);
                    if (sub.ok) {
                        acc.filesProcessed += sub.filesProcessed;
                        acc.writtenFiles.insert(acc.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
                    } else {
                        RecordError(acc, sub.error.empty() ? ("Failed to export: " + e.fullPath) : sub.error);
                    }
                }
                if (!reportItemDone(ExtractionStage::Geometry, e.fileName, e.fullPath,
                                    sub.ok ? "OK" : "ERR",
                                    sub.ok ? dstPath.filename().u8string() : sub.error,
                                    sub.ok ? LogLevel::Info : LogLevel::Error)) {
                    localCancel.store(true, std::memory_order_relaxed);
                }
            });
        };
        runSimpleParallel(soundTasks, 0);
        runSimpleParallel(locTasks, 1);
        runSimpleParallel(miscTasks, 2);

        // 3. Models (Dynamic & Static): pre-scan sibling diffuse intents in parallel, then execute!
        if (!modelDirs.empty() && !localCancel.load(std::memory_order_relaxed)) {
            size_t totalModelCount = 0;
            for (const auto& g : modelDirs) totalModelCount += g.models.size();

            // Parallel sibling pre-scan per directory (preserves exact opaque+alpha glass intent regardless of export order)
            if (batchOpts.mdlSaveWithTextures) {
                for (BatchModelDirGroup& g : modelDirs) {
                    if (g.models.size() <= 1) continue;
                    if (IsCancelRequested(batchOpts)) { localCancel.store(true, std::memory_order_relaxed); break; }
                    MyArray<MyDict<CharString, DiffuseExportIntent>> perMdlIntents(g.models.size());
                    ParallelForIndexed(g.models.size(), maxThreads, batchOpts.cancelFlag, [&](size_t mi) {
                        MemStream st = mfs.OpenFileStream(g.models[mi].handle);
                        MetroModel probe;
                        bool dummyEye = false;
                        if (st && probe.LoadFromData(st, g.models[mi].handle)) {
                            ScanModelDiffuseIntents(&probe, batchOpts.mdlExcludeCollision, perMdlIntents[mi], dummyEye);
                            if (batchOpts.mdlSaveLods) {
                                if (probe.HasLodModel(0)) ScanModelDiffuseIntents(probe.GetLodModel(0), batchOpts.mdlExcludeCollision, perMdlIntents[mi], dummyEye);
                                if (probe.HasLodModel(1)) ScanModelDiffuseIntents(probe.GetLodModel(1), batchOpts.mdlExcludeCollision, perMdlIntents[mi], dummyEye);
                            }
                        }
                    });
                    if (IsCancelRequested(batchOpts)) { localCancel.store(true, std::memory_order_relaxed); break; }
                    for (const auto& mMap : perMdlIntents) {
                        for (const auto& kv : mMap) {
                            MergeDiffuseExportIntent(g.combinedIntents[kv.first], kv.second);
                        }
                    }
                    for (const auto& kv : g.combinedIntents) {
                        if (kv.second.usedByOpaque && kv.second.usedByAlpha) {
                            g.sharedKeys.push_back(kv.first);
                        }
                    }
                }
            }

            // Helper: global multi-threaded PBR/texture extraction across ALL model directories with
            // cross-folder encoded-file reuse (encode each unique texture/PBR set ONCE, fast-copy to duplicates)
            // and honest 0->100% progress reporting in ExtractionStage::Textures.
            auto exportAllDirGroupsTexturesParallel = [&]() -> bool {
                if (!batchOpts.mdlSaveWithTextures || localCancel.load(std::memory_order_relaxed)) return true;
                const MetroTexturesDatabase& texDb = MetroTexturesDatabase::Get();

                if (!EmitProgress(opts, 0, 1, ExtractionStage::Textures,
                                  "Подготовка текстур / PBR (" + std::to_string(modelDirs.size()) + " папок)...",
                                  CharString(), CharString(), LogLevel::Info, 0.0f)) {
                    localCancel.store(true, std::memory_order_relaxed);
                    return false;
                }

                struct DirTexJob {
                    CharString               rawTexName;
                    CharString               shortTex;
                    CharString               sampleModelName;
                    ModelDiffuseExportIntent intent;
                    size_t                   albedoOverride = 0;
                    CharString               bumpName;
                    bool                     hasNativeNm = false;
                    CharString               nativeNmName;
                    CharString               bumpDetName;
                    CharString               diffDetName;
                };

                struct FlatModelRef {
                    size_t dirIdx = 0;
                    size_t mdlIdx = 0;
                };
                MyArray<FlatModelRef> allModels;
                allModels.reserve(totalModelCount);
                for (size_t di = 0; di < modelDirs.size(); ++di) {
                    for (size_t mi = 0; mi < modelDirs[di].models.size(); ++mi) {
                        allModels.push_back(FlatModelRef{ di, mi });
                    }
                }

                struct ScannedModelTex {
                    MyDict<CharString, ModelDiffuseExportIntent> intents;
                    bool                                         hasEyeAdd = false;
                    MyArray<std::pair<CharString, CharString>>   rawTexAndModel; // (rawTexName, modelFileName)
                };
                MyArray<ScannedModelTex> scannedModels(allModels.size());

                ParallelForIndexed(allModels.size(), maxThreads, batchOpts.cancelFlag, [&](size_t flatIdx) {
                    if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                        localCancel.store(true, std::memory_order_relaxed);
                        return;
                    }
                    const BatchFileEntry& me = modelDirs[allModels[flatIdx].dirIdx].models[allModels[flatIdx].mdlIdx];
                    MemStream st = mfs.OpenFileStream(me.handle);
                    MetroModel mdl;
                    if (!st || !mdl.LoadFromData(st, me.handle)) return;
                    if (batchOpts.mdlExcludeCollision && !mdl.HasRenderableMeshes(true) && mdl.GetSkeleton() == nullptr) {
                        return;
                    }
                    ScannedModelTex& sm = scannedModels[flatIdx];
                    ScanModelDiffuseIntents(&mdl, batchOpts.mdlExcludeCollision, sm.intents, sm.hasEyeAdd, &batchOpts.txMipPolicy);
                    if (batchOpts.mdlSaveLods) {
                        if (mdl.HasLodModel(0)) ScanModelDiffuseIntents(mdl.GetLodModel(0), batchOpts.mdlExcludeCollision, sm.intents, sm.hasEyeAdd, &batchOpts.txMipPolicy);
                        if (mdl.HasLodModel(1)) ScanModelDiffuseIntents(mdl.GetLodModel(1), batchOpts.mdlExcludeCollision, sm.intents, sm.hasEyeAdd, &batchOpts.txMipPolicy);
                    }
                    auto gatherMdl = [&](const MetroModel* m) {
                        if (!m) return;
                        for (size_t i = 0; i < m->GetNumMeshes(); ++i) {
                            const MetroMesh* mesh = m->GetMesh(i);
                            if (!mesh || mesh->materials.empty()) continue;
                            if (batchOpts.mdlExcludeCollision && mesh->isCollision) continue;
                            const CharString rawTex = batchOpts.txMipPolicy.ResolveTextureName(mesh->materials.front());
                            const CharString sh = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
                            if (MetroModel::ClassifyShaderMaterial(sh, rawTex).isEyeAdd) continue;
                            if (!rawTex.empty()) {
                                sm.rawTexAndModel.push_back({ rawTex, me.fileName });
                            }
                        }
                    };
                    gatherMdl(&mdl);
                    if (batchOpts.mdlSaveLods) {
                        if (mdl.HasLodModel(0)) gatherMdl(mdl.GetLodModel(0));
                        if (mdl.HasLodModel(1)) gatherMdl(mdl.GetLodModel(1));
                    }
                });

                if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) return false;

                // Partition flat scan results back into per-directory unique texture jobs, then deduplicate globally across dirs
                MyArray<MyArray<size_t>> dirModelFlatIndices(modelDirs.size());
                for (size_t flatIdx = 0; flatIdx < allModels.size(); ++flatIdx) {
                    dirModelFlatIndices[allModels[flatIdx].dirIdx].push_back(flatIdx);
                }

                struct UniqueTexEncodeGroup {
                    size_t            firstDirIdx = 0;
                    DirTexJob         firstJob;
                    MyArray<size_t>   copyTargetDirIndices;
                    MyArray<fs::path> encodedPaths;
                    bool              convertedBump = false;
                };
                MyArray<UniqueTexEncodeGroup> uniqueGroups;
                MyDict<CharString, size_t> encodeKeyToGroupIdx;
                MyArray<size_t> corneaDirIndices;

                auto makeEncodeKey = [](const DirTexJob& j) -> CharString {
                    CharString k = TextureMipResolver::NormalizeTextureKey(j.rawTexName);
                    k += "|o" + std::to_string(j.intent.usedByOpaque ? 1 : 0);
                    k += "|a" + std::to_string(j.intent.usedByAlpha ? 1 : 0);
                    k += "|gm" + std::to_string(j.intent.isGasmaskGlass ? 1 : 0);
                    k += "|gl" + std::to_string(j.intent.isGlass ? 1 : 0);
                    if (j.intent.isGlass) {
                        char buf[16];
                        std::snprintf(buf, sizeof(buf), "%.3f", j.intent.glassOpacity);
                        k += buf;
                    }
                    k += "|bn" + std::to_string(j.intent.isBlendedEnvNofade ? 1 : 0);
                    k += "|fx" + std::to_string(j.intent.fxAlphaMode);
                    if (j.intent.fxAlphaMode != 0) {
                        char buf[16];
                        std::snprintf(buf, sizeof(buf), "%.3f", j.intent.fxAvgUv1X);
                        k += buf;
                    }
                    k += "|ov" + std::to_string(j.albedoOverride);
                    k += "|b:" + TextureMipResolver::NormalizeTextureKey(j.bumpName);
                    k += "|hn" + std::to_string(j.hasNativeNm ? 1 : 0);
                    k += "|nm:" + TextureMipResolver::NormalizeTextureKey(j.nativeNmName);
                    k += "|bd:" + TextureMipResolver::NormalizeTextureKey(j.bumpDetName);
                    k += "|dd:" + TextureMipResolver::NormalizeTextureKey(j.diffDetName);
                    return k;
                };

                for (size_t di = 0; di < modelDirs.size(); ++di) {
                    const BatchModelDirGroup& g = modelDirs[di];
                    MyDict<CharString, ModelDiffuseExportIntent> dirIntents = g.combinedIntents;
                    bool dirHasEyeAdd = false;
                    MyArray<std::pair<CharString, CharString>> dirUniqueRawTex;
                    MyArray<CharString> seenDirTex;
                    auto markUnique = [&](const CharString& k) -> bool {
                        const CharString norm = TextureMipResolver::NormalizeTextureKey(k);
                        if (ContainsString(seenDirTex, norm)) return false;
                        seenDirTex.push_back(norm);
                        return true;
                    };

                    for (size_t flatIdx : dirModelFlatIndices[di]) {
                        const ScannedModelTex& sm = scannedModels[flatIdx];
                        if (sm.hasEyeAdd) dirHasEyeAdd = true;
                        for (const auto& kv : sm.intents) {
                            MergeDiffuseExportIntent(dirIntents[kv.first], kv.second);
                        }
                        for (const auto& tm : sm.rawTexAndModel) {
                            if (markUnique(tm.first)) {
                                dirUniqueRawTex.push_back(tm);
                            }
                        }
                    }

                    for (const CharString& sk : g.sharedKeys) {
                        auto it = dirIntents.find(sk);
                        if (it != dirIntents.end()) {
                            it->second.usedByOpaque = true;
                            it->second.usedByAlpha = true;
                        }
                    }

                    for (const auto& tm : dirUniqueRawTex) {
                        DirTexJob job;
                        job.rawTexName = tm.first;
                        job.shortTex = fs::path(tm.first).filename().u8string();
                        job.sampleModelName = tm.second;
                        job.albedoOverride = batchOpts.txMipPolicy.GetOverride(tm.first);
                        const CharString normKey = TextureMipResolver::NormalizeTextureKey(tm.first);
                        const auto iit = dirIntents.find(normKey);
                        if (iit != dirIntents.end()) job.intent = iit->second;
                        if (batchOpts.mdlSaveSurfaceSet && (texDb.Good() || texDb.IsReduxMode())) {
                            const HashString hTex(tm.first);
                            const CharString bumpName = texDb.GetBumpName(hTex);
                            if (!bumpName.empty() && markUnique(bumpName)) {
                                job.bumpName = bumpName;
                                const MetroTextureInfo* mtiBump = texDb.GetInfoByName(bumpName);
                                job.hasNativeNm = (mtiBump != nullptr && !mtiBump->bump_name.empty());
                                if (job.hasNativeNm && markUnique(mtiBump->bump_name)) {
                                    job.nativeNmName = mtiBump->bump_name;
                                }
                                if (mtiBump && !mtiBump->det_name.empty() && markUnique(mtiBump->det_name)) {
                                    job.bumpDetName = mtiBump->det_name;
                                }
                            }
                            const MetroTextureInfo* mti = texDb.GetInfoByName(hTex);
                            if (mti && !mti->det_name.empty() && markUnique(mti->det_name)) {
                                job.diffDetName = mti->det_name;
                            }
                        }

                        const CharString encKey = makeEncodeKey(job);
                        auto git = encodeKeyToGroupIdx.find(encKey);
                        if (git == encodeKeyToGroupIdx.end()) {
                            encodeKeyToGroupIdx[encKey] = uniqueGroups.size();
                            UniqueTexEncodeGroup ug;
                            ug.firstDirIdx = di;
                            ug.firstJob = std::move(job);
                            uniqueGroups.push_back(std::move(ug));
                        } else if (uniqueGroups[git->second].firstDirIdx != di) {
                            uniqueGroups[git->second].copyTargetDirIndices.push_back(di);
                        }
                    }

                    if (dirHasEyeAdd) {
                        corneaDirIndices.push_back(di);
                    }
                }

                size_t totalCopyTasksPlanned = 0;
                for (const UniqueTexEncodeGroup& ug : uniqueGroups) {
                    totalCopyTasksPlanned += ug.copyTargetDirIndices.size();
                }
                const size_t totalTexWork = uniqueGroups.size() + totalCopyTasksPlanned + corneaDirIndices.size();
                if (totalTexWork == 0) {
                    return true;
                }

                {
                    CharString planMsg = "Текстуры / PBR: " + std::to_string(uniqueGroups.size()) + " уник. наборов";
                    if (totalCopyTasksPlanned > 0) {
                        planMsg += " + " + std::to_string(totalCopyTasksPlanned) + " копий (кэш)";
                    }
                    planMsg += " в " + std::to_string(maxThreads) + " потоках";
                    if (!EmitProgress(opts, 0, totalTexWork, ExtractionStage::Textures,
                                      "Текстуры / PBR (0/" + std::to_string(totalTexWork) + ")",
                                      "TEX", planMsg, LogLevel::Info, 0.0f)) {
                        localCancel.store(true, std::memory_order_relaxed);
                        return false;
                    }
                }

                std::atomic<size_t> texDone{ 0 };

                // Phase 2A: Encode each unique texture/PBR set ONCE across all CPU cores
                ParallelForIndexed(uniqueGroups.size(), maxThreads, batchOpts.cancelFlag, [&](size_t gi) {
                    if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                        localCancel.store(true, std::memory_order_relaxed);
                        return;
                    }
                    UniqueTexEncodeGroup& ug = uniqueGroups[gi];
                    const DirTexJob& job = ug.firstJob;
                    const fs::path& outDir = modelDirs[ug.firstDirIdx].outDir;
                    {
                        std::error_code dirEc;
                        fs::create_directories(outDir, dirEc);
                    }

                    MyArray<fs::path> localWritten;
                    auto localSaveDirect = [&](const CharString& tk, const bool stripAlpha) {
                        TextureSaveHelper(outDir, batchOpts, tk, false, 0, localWritten, false, false, stripAlpha);
                    };
                    SaveSmartModelDiffuseTexture(outDir, batchOpts, job.rawTexName, job.intent, localWritten, localSaveDirect);
                    bool convertedBump = false;
                    if (!IsCancelRequested(batchOpts)) {
                        const size_t inherited = batchOpts.txMipPolicy.syncBumpWithAlbedo ? job.albedoOverride : 0;
                        if (!job.bumpName.empty()) {
                            const size_t bb = localWritten.size();
                            TextureSaveHelper(outDir, batchOpts, job.bumpName, false, inherited, localWritten, true, job.hasNativeNm);
                            convertedBump = (localWritten.size() > bb);
                        }
                        if (!job.nativeNmName.empty() && !IsCancelRequested(batchOpts)) {
                            TextureSaveHelper(outDir, batchOpts, job.nativeNmName, false, inherited, localWritten, false, false);
                        }
                        if (!job.bumpDetName.empty() && !IsCancelRequested(batchOpts)) {
                            SaveDetailTextureClean(outDir, batchOpts, job.bumpDetName, localWritten, localSaveDirect);
                        }
                        if (!job.diffDetName.empty() && !IsCancelRequested(batchOpts)) {
                            SaveDetailTextureClean(outDir, batchOpts, job.diffDetName, localWritten, localSaveDirect);
                        }
                    }

                    ug.encodedPaths = localWritten;
                    ug.convertedBump = convertedBump;

                    const size_t curDone = texDone.fetch_add(1, std::memory_order_relaxed) + 1;
                    std::lock_guard<std::mutex> lock(accMtx);
                    const size_t beforeCnt = acc.writtenFiles.size();
                    acc.writtenFiles.insert(acc.writtenFiles.end(), localWritten.begin(), localWritten.end());
                    const size_t added = acc.writtenFiles.size() - beforeCnt;
                    if (added > 0) {
                        const CharString mapList = FormatWrittenMapsList(acc.writtenFiles, beforeCnt);
                        if (!EmitProgress(opts, curDone, totalTexWork, ExtractionStage::Textures, job.shortTex,
                                convertedBump ? "PBR" : "TEX",
                                job.shortTex + " -> " + (mapList.empty() ? (std::to_string(added) + " texture(s)") : (mapList + " (" + std::to_string(added) + ")")))) {
                            localCancel.store(true, std::memory_order_relaxed);
                        }
                    } else if (!TextureMipResolver::ProbeInventory(mfs, job.rawTexName).existsInVfs) {
                        const CharString warnMsg = "Текстура отсутствует в архиве игры (VFS): " + job.rawTexName +
                            (job.sampleModelName.empty() ? CharString() : (" (модель " + job.sampleModelName + ")"));
                        RecordWarningUnique(acc, warnMsg);
                        if (!EmitProgress(opts, curDone, totalTexWork, ExtractionStage::Textures, job.shortTex,
                                "WARN", warnMsg, LogLevel::Warning)) {
                            localCancel.store(true, std::memory_order_relaxed);
                        }
                    } else if (!EmitProgress(opts, curDone, totalTexWork, ExtractionStage::Textures, job.shortTex)) {
                        localCancel.store(true, std::memory_order_relaxed);
                    }
                });

                if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) return false;

                // Phase 2B: Fast-copy already-encoded texture/PBR files into all other subdirectories needing them
                struct TexCopyTask {
                    size_t groupIdx = 0;
                    size_t targetDirIdx = 0;
                };
                MyArray<TexCopyTask> copyTasks;
                copyTasks.reserve(totalCopyTasksPlanned);
                size_t skippedEmptyCopies = 0;
                for (size_t gi = 0; gi < uniqueGroups.size(); ++gi) {
                    const UniqueTexEncodeGroup& ug = uniqueGroups[gi];
                    if (ug.encodedPaths.empty()) {
                        skippedEmptyCopies += ug.copyTargetDirIndices.size();
                        continue;
                    }
                    for (size_t tdi : ug.copyTargetDirIndices) {
                        copyTasks.push_back(TexCopyTask{ gi, tdi });
                    }
                }
                if (skippedEmptyCopies > 0) {
                    texDone.fetch_add(skippedEmptyCopies, std::memory_order_relaxed);
                }

                if (!copyTasks.empty()) {
                    const size_t copyLogStride = (copyTasks.size() <= 30) ? 1u
                                               : ((copyTasks.size() <= 300) ? 15u : 40u);
                    std::atomic<size_t> copyDoneCount{ 0 };
                    ParallelForIndexed(copyTasks.size(), maxThreads, batchOpts.cancelFlag, [&](size_t ci) {
                        if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                            localCancel.store(true, std::memory_order_relaxed);
                            return;
                        }
                        const TexCopyTask& ct = copyTasks[ci];
                        const UniqueTexEncodeGroup& ug = uniqueGroups[ct.groupIdx];
                        const fs::path& dstDir = modelDirs[ct.targetDirIdx].outDir;
                        {
                            std::error_code dirEc;
                            fs::create_directories(dstDir, dirEc);
                        }
                        MyArray<fs::path> copiedPaths;
                        copiedPaths.reserve(ug.encodedPaths.size());
                        for (const fs::path& srcFile : ug.encodedPaths) {
                            const fs::path dstFile = dstDir / srcFile.filename();
                            if (srcFile == dstFile) continue;
                            std::error_code cpEc;
                            if (fs::copy_file(srcFile, dstFile, fs::copy_options::overwrite_existing, cpEc) && !cpEc) {
                                copiedPaths.push_back(dstFile);
                            }
                        }

                        const size_t curDone = texDone.fetch_add(1, std::memory_order_relaxed) + 1;
                        const size_t curCopy = copyDoneCount.fetch_add(1, std::memory_order_relaxed) + 1;
                        const bool emitLog = (curCopy == 1 || curCopy == copyTasks.size() || (curCopy % copyLogStride == 0));

                        std::lock_guard<std::mutex> lock(accMtx);
                        acc.writtenFiles.insert(acc.writtenFiles.end(), copiedPaths.begin(), copiedPaths.end());
                        CharString logTag, logMsg;
                        if (emitLog && !copiedPaths.empty()) {
                            logTag = "COPY";
                            logMsg = ug.firstJob.shortTex + " -> кэш-копия (" + std::to_string(copiedPaths.size()) + " карт)";
                        }
                        if (!EmitProgress(opts, curDone, totalTexWork, ExtractionStage::Textures, ug.firstJob.shortTex, logTag, logMsg)) {
                            localCancel.store(true, std::memory_order_relaxed);
                        }
                    });
                }

                if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) return false;

                // Cornea helper (encode once into first dir, copy to any remaining dirs)
                if (!corneaDirIndices.empty()) {
                    MyArray<fs::path> firstCornea;
                    SaveEyeCorneaHelperTexture(modelDirs[corneaDirIndices[0]].outDir, batchOpts, firstCornea);
                    {
                        const size_t curDone = texDone.fetch_add(1, std::memory_order_relaxed) + 1;
                        std::lock_guard<std::mutex> lock(accMtx);
                        acc.writtenFiles.insert(acc.writtenFiles.end(), firstCornea.begin(), firstCornea.end());
                        EmitProgress(opts, curDone, totalTexWork, ExtractionStage::Textures, "act_eyeball_cornea", "OK",
                            "Generated cornea helper (RGBA)");
                    }
                    for (size_t ci = 1; ci < corneaDirIndices.size(); ++ci) {
                        if (IsCancelRequested(batchOpts)) return false;
                        const fs::path& dstDir = modelDirs[corneaDirIndices[ci]].outDir;
                        std::error_code dirEc;
                        fs::create_directories(dstDir, dirEc);
                        MyArray<fs::path> copiedCornea;
                        for (const fs::path& srcFile : firstCornea) {
                            const fs::path dstFile = dstDir / srcFile.filename();
                            std::error_code cpEc;
                            if (fs::copy_file(srcFile, dstFile, fs::copy_options::overwrite_existing, cpEc) && !cpEc) {
                                copiedCornea.push_back(dstFile);
                            }
                        }
                        const size_t curDone = texDone.fetch_add(1, std::memory_order_relaxed) + 1;
                        std::lock_guard<std::mutex> lock(accMtx);
                        acc.writtenFiles.insert(acc.writtenFiles.end(), copiedCornea.begin(), copiedCornea.end());
                        EmitProgress(opts, curDone, totalTexWork, ExtractionStage::Textures, "act_eyeball_cornea");
                    }
                }

                return true;
            };

            MyArray<CharString> folderExportedSkelKeys;

            const bool useParallelObj = batchOpts.mdlSaveAsObj && totalModelCount > 1 && maxThreads > 1;
            const bool useMultiProcFbx = !batchOpts.mdlSaveAsObj &&
                                         totalModelCount >= kFbxModelWorkerMinModels &&
                                         ResolveFbxWorkerProcessCount(batchOpts.exportMaxThreads) >= 2 &&
                                         AppSession::Get().IsLoaded();

            bool ranModels = false;
            if (useParallelObj) {
                ranModels = true;
                // Path B1: Parallel Static & Dynamic OBJ models across all CPU cores + parallel PBR textures
                struct ObjTaskRef { size_t dirIdx; size_t mdlIdx; };
                MyArray<ObjTaskRef> objRefs;
                objRefs.reserve(totalModelCount);
                for (size_t di = 0; di < modelDirs.size(); ++di) {
                    for (size_t mi = 0; mi < modelDirs[di].models.size(); ++mi) {
                        objRefs.push_back(ObjTaskRef{ di, mi });
                    }
                }
                ParallelForIndexed(objRefs.size(), maxThreads, batchOpts.cancelFlag, [&](size_t oi) {
                    if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                        localCancel.store(true, std::memory_order_relaxed);
                        return;
                    }
                    const BatchModelDirGroup& g = modelDirs[objRefs[oi].dirIdx];
                    const BatchFileEntry& me = g.models[objRefs[oi].mdlIdx];
                    ExtractionOptions geoOpts = batchOpts;
                    geoOpts.file = me.handle;
                    geoOpts.type = MetroAssetType::Model;
                    geoOpts.mdlSaveWithTextures = false;
                    geoOpts.mdlSaveWithAnims = false;
                    geoOpts.progressEventCb = nullptr;
                    const fs::path mdlOut = g.outDir / MakeFileOutputName(me.handle, geoOpts);
                    const ExtractionResult sub = ExtractModelInternal(
                        geoOpts, mdlOut,
                        g.sharedKeys.empty() ? nullptr : &g.sharedKeys,
                        g.combinedIntents.empty() ? nullptr : &g.combinedIntents,
                        nullptr, nullptr, nullptr);
                    if (sub.cancelled) {
                        localCancel.store(true, std::memory_order_relaxed);
                        return;
                    }
                    {
                        std::lock_guard<std::mutex> lock(accMtx);
                        if (sub.ok) {
                            acc.filesProcessed += sub.filesProcessed;
                            acc.skippedCount += sub.skippedCount;
                            acc.writtenFiles.insert(acc.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
                            for (const CharString& w : sub.warnings) RecordWarningUnique(acc, w);
                            for (const CharString& s : sub.skippedItems) RecordSkipUnique(acc, s);
                        } else {
                            RecordError(acc, sub.error.empty() ? ("Failed to export OBJ: " + me.fullPath) : sub.error);
                        }
                    }
                    const bool wasMdlSkip = sub.ok && sub.skippedCount > 0 && sub.writtenFiles.empty();
                    const CharString objLogMsg = !sub.ok ? sub.error
                        : (wasMdlSkip && !sub.skippedItems.empty() ? sub.skippedItems.front() : mdlOut.filename().u8string());
                    if (!reportItemDone(ExtractionStage::Geometry, me.fileName, me.fullPath,
                                        !sub.ok ? "ERR" : (wasMdlSkip ? "SKIP" : "OK"),
                                        objLogMsg,
                                        sub.ok ? LogLevel::Info : LogLevel::Error)) {
                        localCancel.store(true, std::memory_order_relaxed);
                    }
                });
                if (!exportAllDirGroupsTexturesParallel()) {
                    localCancel.store(true, std::memory_order_relaxed);
                }
            } else if (useMultiProcFbx) {
                // Path B2 (Variant B): Isolated multi-process FBX workers for 6+ Static/Dynamic models + parallel PBR textures + parallel Dynamic animations
                MyArray<FbxModelExportTask> fbxTasks;
                fbxTasks.reserve(totalModelCount);
                struct PendingSepAnimModel {
                    MyHandle        handle;
                    CharString      vfsPath;
                    fs::path        mdlOutPath;
                    MyArray<size_t> motionIndices;
                    CharString      skelPath;
                };
                MyArray<PendingSepAnimModel> pendingSepAnims;
                MyArray<std::pair<MyHandle, fs::path>> pendingAttachments;

                AnimPackagingMode effPkg = batchOpts.animPackagingMode;
                if (batchOpts.mdlAnimsSeparate && effPkg == AnimPackagingMode::EmbeddedInModelFbx) {
                    effPkg = AnimPackagingMode::SeparateFilesNextToModel;
                }

                for (const BatchModelDirGroup& g : modelDirs) {
                    for (const BatchFileEntry& me : g.models) {
                        if (IsCancelRequested(batchOpts)) { localCancel.store(true, std::memory_order_relaxed); break; }
                        ExtractionOptions nameCtx = batchOpts;
                        nameCtx.file = me.handle;
                        nameCtx.type = MetroAssetType::Model;
                        const fs::path mdlOut = g.outDir / MakeFileOutputName(me.handle, nameCtx);

                        FbxModelExportTask ft;
                        ft.fileHandle = me.handle;
                        ft.vfsPath = me.fullPath;
                        ft.outPath = mdlOut;
                        ft.saveLods = batchOpts.mdlSaveLods;
                        ft.sharedOpaqueAlphaKeys = g.sharedKeys;

                        if (batchOpts.mdlSaveWithAnims) {
                            MemStream st = mfs.OpenFileStream(me.handle);
                            MetroModel probe;
                            if (st && probe.LoadFromData(st, me.handle) && probe.GetNumMotions() > 0) {
                                bool skipped = false;
                                CharString reason;
                                MyArray<size_t> sel = ResolveModelMotionIndices(&probe, batchOpts, &skipped, &reason);
                                if (skipped && !reason.empty()) {
                                    acc.warnings.push_back(reason);
                                    EmitProgress(opts, (std::min)(progressAtom.load(std::memory_order_relaxed), safeTotal),
                                                 safeTotal, ExtractionStage::Preparing, me.fileName, "WARN", reason, LogLevel::Warning);
                                }
                                if (!sel.empty()) {
                                    if (effPkg == AnimPackagingMode::EmbeddedInModelFbx) {
                                        ft.embeddedMotionIndices = std::move(sel);
                                    } else {
                                        pendingSepAnims.push_back(PendingSepAnimModel{
                                            me.handle, me.fullPath, mdlOut, std::move(sel), probe.GetSkeletonPath()
                                        });
                                    }
                                }
                            }
                        }

                        fbxTasks.push_back(std::move(ft));
                        if (batchOpts.folderAttachmentsMode != FolderAttachmentsMode::Off) {
                            pendingAttachments.push_back({ me.handle, mdlOut });
                        }
                    }
                }

                if (!localCancel.load(std::memory_order_relaxed)) {
                    const size_t baseProg = progressAtom.load(std::memory_order_relaxed);
                    FbxWorkerBatchResult fbxRes = RunParallelFbxModelBatch(
                        fbxTasks, batchOpts,
                        [&](size_t done, size_t, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                            const size_t curP = (std::min)(baseProg + done, safeTotal);
                            progressAtom.store(curP, std::memory_order_relaxed);
                            const LogLevel lvl = (lTag == "ERR") ? LogLevel::Error : LogLevel::Info;
                            EmitProgress(opts, curP, safeTotal, ExtractionStage::Geometry, detail, lTag, lMsg, lvl);
                        });
                    if (fbxRes.cancelled || IsCancelRequested(batchOpts)) {
                        localCancel.store(true, std::memory_order_relaxed);
                        ranModels = true;
                    } else if (fbxRes.usedOutOfProcessWorkers) {
                        ranModels = true;
                        acc.writtenFiles.insert(acc.writtenFiles.end(), fbxRes.writtenFiles.begin(), fbxRes.writtenFiles.end());
                        acc.filesProcessed += fbxRes.writtenFiles.size();
                        acc.skippedCount += fbxRes.skippedItems.size();
                        for (const CharString& s : fbxRes.skippedItems) RecordSkipUnique(acc, s);
                        for (const CharString& e : fbxRes.errors) RecordError(acc, e);
                        progressAtom.store((std::min)(baseProg + fbxTasks.size(), safeTotal), std::memory_order_relaxed);

                        // Global parallel deduplicated PBR textures across all directories with cache-copy reuse
                        if (!exportAllDirGroupsTexturesParallel()) {
                            localCancel.store(true, std::memory_order_relaxed);
                        }

                        // Parallel separate-file Dynamic animations (disk-deduped by skeleton + _face/ delta retarget!)
                        for (const PendingSepAnimModel& pa : pendingSepAnims) {
                            if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                                localCancel.store(true, std::memory_order_relaxed);
                                break;
                            }
                            MemStream st = mfs.OpenFileStream(pa.handle);
                            MetroModel mdl;
                            if (!st || !mdl.LoadFromData(st, pa.handle)) continue;

                            const CharString skelKey = NormalizeSkeletonKey(pa.skelPath);
                            const bool canDedupShared = batchOpts.folderDeduplicateSkeletonAnims && !skelKey.empty();
                            if (canDedupShared && !ContainsString(folderExportedSkelKeys, skelKey)) {
                                folderExportedSkelKeys.push_back(skelKey);
                            }

                            SeparateAnimTaskPlan plan;
                            BuildSeparateAnimTasksForModel(
                                mdl, pa.motionIndices, pa.mdlOutPath, effPkg,
                                batchOpts.animLayers.applyChunk34Subst, canDedupShared,
                                folderSharedAnimsRoot, false, true, acc, plan);

                            auto runFolderAnimSubBatch = [&](const MyArray<FbxAnimClipTask>& subTasks, const ModelExportOptions& subOpts) -> bool {
                                if (subTasks.empty()) return true;
                                const size_t animFbxOpts = MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation;
                                FbxWorkerBatchResult aRes = RunParallelFbxAnimBatch(
                                    &mdl, pa.vfsPath, subTasks, animFbxOpts, subOpts, batchOpts,
                                    [&](size_t done, size_t tot, const CharString& detail, const CharString& lTag, const CharString& lMsg) {
                                        const float pct = (tot > 0) ? Clamp(scast<float>(done) * 100.0f / scast<float>(tot), 0.0f, 99.5f) : -1.0f;
                                        EmitProgress(opts, (std::min)(progressAtom.load(std::memory_order_relaxed), safeTotal),
                                                     safeTotal, ExtractionStage::Geometry, detail, lTag, lMsg,
                                                     (lTag == "ERR") ? LogLevel::Error : LogLevel::Info, pct);
                                    });
                                if (aRes.cancelled) { localCancel.store(true, std::memory_order_relaxed); return false; }
                                acc.writtenFiles.insert(acc.writtenFiles.end(), aRes.writtenFiles.begin(), aRes.writtenFiles.end());
                                for (const CharString& e : aRes.errors) acc.warnings.push_back(e);
                                return true;
                            };

                            if (!plan.sharedTasks.empty()) {
                                ModelExportOptions sharedMdlOpts;
                                sharedMdlOpts.scaleMode = batchOpts.mdlScaleMode;
                                sharedMdlOpts.exportLocatorsAndAux = batchOpts.mdlExportLocators;
                                sharedMdlOpts.applyBaseFacePose = false;
                                AnimLayerExportConfig sharedLayers = batchOpts.animLayers;
                                sharedLayers.applyBaseFacePose = false;
                                sharedMdlOpts.animLayers = &sharedLayers;
                                sharedMdlOpts.overrideFaceFX = batchOpts.runtimeFaceFX;
                                if (!runFolderAnimSubBatch(plan.sharedTasks, sharedMdlOpts)) break;
                            }
                            if (!plan.localTasks.empty()) {
                                ModelExportOptions localMdlOpts;
                                localMdlOpts.scaleMode = batchOpts.mdlScaleMode;
                                localMdlOpts.exportLocatorsAndAux = batchOpts.mdlExportLocators;
                                localMdlOpts.applyBaseFacePose = batchOpts.mdlApplyBaseFacePose;
                                localMdlOpts.animLayers = &batchOpts.animLayers;
                                localMdlOpts.overrideFaceFX = batchOpts.runtimeFaceFX;
                                if (!runFolderAnimSubBatch(plan.localTasks, localMdlOpts)) break;
                            }
                            acc.skippedCount += plan.skippedExistingShared + plan.skippedStaticOtherFace;
                        }

                        // Attachments subfolders if requested
                        for (const auto& attPair : pendingAttachments) {
                            if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                                localCancel.store(true, std::memory_order_relaxed);
                                break;
                            }
                            std::error_code attEc;
                            if (!fs::exists(attPair.second, attEc)) continue;
                            ExportModelAttachmentsSubfolder(attPair.first, attPair.second, batchOpts, acc);
                            if (acc.cancelled) localCancel.store(true, std::memory_order_relaxed);
                        }
                    }
                }
            }
            if (!ranModels && !localCancel.load(std::memory_order_relaxed)) {
                // Path B3: Small FBX folders (< 6 models), fallback if worker spawn unavailable, or single-threaded mode
                // Each model still parallelizes its textures on ExportThreadPool & separate anims >= 16 on FbxWorkerPool!
                for (BatchModelDirGroup& g : modelDirs) {
                    for (const BatchFileEntry& me : g.models) {
                        if (localCancel.load(std::memory_order_relaxed) || IsCancelRequested(batchOpts)) {
                            localCancel.store(true, std::memory_order_relaxed);
                            break;
                        }
                        const size_t curProgSnapshot = progressAtom.load(std::memory_order_relaxed);
                        ExtractionOptions itemCtx = batchOpts;
                        itemCtx.file = me.handle;
                        itemCtx.type = MetroAssetType::Model;
                        if (opts.progressEventCb) {
                            itemCtx.progressEventCb = [&](const ExtractionProgressEvent& cev) -> bool {
                                if (IsCancelRequested(opts)) return false;
                                ExtractionProgressEvent fwd = cev;
                                fwd.current = curProgSnapshot;
                                fwd.total = totalFiles;
                                if (totalFiles > 0) {
                                    float subFrac = 0.0f;
                                    if (cev.progressOverridePct >= 0.0f) subFrac = Clamp(cev.progressOverridePct / 100.0f, 0.0f, 0.98f);
                                    else if (cev.total > 0) subFrac = Clamp(scast<float>(cev.current) / scast<float>(cev.total), 0.0f, 0.98f);
                                    fwd.progressOverridePct = Clamp(((scast<float>(curProgSnapshot) + subFrac) * 100.0f) / scast<float>(totalFiles), 0.0f, 99.5f);
                                }
                                if (fwd.stage == ExtractionStage::Finalizing) fwd.stage = ExtractionStage::Geometry;
                                if (!fwd.itemLabel.empty() && fwd.itemLabel != me.fileName) fwd.itemLabel = me.fileName + " · " + fwd.itemLabel;
                                else fwd.itemLabel = me.fileName;
                                return opts.progressEventCb(fwd);
                            };
                        }
                        const fs::path mdlOutPath = g.outDir / MakeFileOutputName(me.handle, itemCtx);
                        const ExtractionResult sub = ExtractModelInternal(
                            itemCtx, mdlOutPath,
                            g.sharedKeys.empty() ? nullptr : &g.sharedKeys,
                            g.combinedIntents.empty() ? nullptr : &g.combinedIntents,
                            &g.dedupKeys,
                            &folderExportedSkelKeys,
                            &folderSharedAnimsRoot);
                        if (sub.cancelled) {
                            localCancel.store(true, std::memory_order_relaxed);
                            break;
                        }
                        if (sub.ok) {
                            acc.filesProcessed += sub.filesProcessed;
                            acc.skippedCount += sub.skippedCount;
                            acc.writtenFiles.insert(acc.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
                            for (const CharString& w : sub.warnings) RecordWarningUnique(acc, w);
                            for (const CharString& s : sub.skippedItems) RecordSkipUnique(acc, s);
                            if (!sub.writtenFiles.empty() && batchOpts.folderAttachmentsMode != FolderAttachmentsMode::Off) {
                                ExportModelAttachmentsSubfolder(me.handle, mdlOutPath, itemCtx, acc);
                                if (acc.cancelled) { localCancel.store(true, std::memory_order_relaxed); break; }
                            }
                        } else {
                            if (!sub.errors.empty()) {
                                for (const CharString& e : sub.errors) RecordError(acc, e);
                            } else {
                                RecordError(acc, sub.error.empty() ? ("Failed to export: " + me.fullPath) : (me.fullPath + ": " + sub.error));
                            }
                        }
                        if (!reportItemDone(ExtractionStage::Geometry, me.fileName, me.fullPath)) {
                            localCancel.store(true, std::memory_order_relaxed);
                            break;
                        }
                    }
                    if (localCancel.load(std::memory_order_relaxed)) break;
                }
            }
        }

        if (localCancel.load(std::memory_order_relaxed) || acc.cancelled || IsCancelRequested(opts)) {
            acc.cancelled = true;
            acc.ok = false;
            acc.error = "Export cancelled by user";
            return acc;
        }
    }

    if (acc.skippedCount > 0) {
        EmitProgress(opts, totalFiles, safeTotal, ExtractionStage::Finalizing, rootName,
            "SKIP", "Skipped " + std::to_string(acc.skippedCount) + " auxiliary/deduplicated file(s)");
    }

    if (!acc.errors.empty()) {
        acc.ok = false;
        acc.error = "Completed with " + std::to_string(acc.errors.size()) + " error(s). First: " + acc.errors.front();
        return acc;
    }

    acc.ok = true;
    EmitProgress(opts, totalFiles, safeTotal, ExtractionStage::Finalizing, rootName,
        "OK", "Folder complete: " + std::to_string(acc.writtenFiles.size()) + " file(s) written");
    return acc;
}

bool ExtractionService::EstimateEmbeddedAnimRisk(const MyArray<MyHandle>& rootsOrFiles,
                                                 const ExtractionOptions& opts,
                                                 const MetroModel* preloadedModel,
                                                 MyHandle preloadedHandle,
                                                 size_t& outMaxClips,
                                                 size_t& outTotalModelCount,
                                                 CharString& outSampleModel) {
    outMaxClips = 0;
    outTotalModelCount = 0;
    outSampleModel.clear();

    if (opts.raw || opts.mdlSaveAsObj || !opts.mdlSaveWithAnims ||
        opts.animPackagingMode != AnimPackagingMode::EmbeddedInModelFbx) {
        return false;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    if (mfs.Empty()) {
        return false;
    }

    MyArray<MyHandle> modelHandles;
    std::function<void(MyHandle)> collectModels = [&](MyHandle h) {
        if (h == kInvalidHandle) return;
        if (mfs.IsFolder(h)) {
            for (MyHandle child = mfs.GetFirstChild(h); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
                collectModels(child);
            }
        } else {
            const CharString name = mfs.GetName(h);
            if (EndsWithCIExt(name, ".model")) {
                modelHandles.push_back(h);
            } else if (!opts.folderSkipAuxMeshFiles && EndsWithCIExt(name, ".mesh")) {
                modelHandles.push_back(h);
            }
        }
    };
    for (MyHandle root : rootsOrFiles) {
        collectModels(root);
    }

    outTotalModelCount = modelHandles.size();
    if (modelHandles.empty()) {
        return false;
    }

    // Probe up to 16 models (stops immediately on the first model exceeding threshold to stay <15ms!)
    const size_t maxProbes = (std::min)(modelHandles.size(), scast<size_t>(16u));
    for (size_t i = 0; i < maxProbes; ++i) {
        const MyHandle mh = modelHandles[i];
        size_t clipCount = 0;
        if (preloadedModel && preloadedHandle == mh) {
            if (preloadedModel->IsAnimated() && preloadedModel->GetNumMotions() > 0) {
                clipCount = ResolveModelMotionIndices(preloadedModel, opts).size();
            }
        } else {
            MemStream st = mfs.OpenFileStream(mh);
            MetroModel tmp;
            if (st && tmp.LoadFromData(st, mh) && tmp.IsAnimated() && tmp.GetNumMotions() > 0) {
                clipCount = ResolveModelMotionIndices(&tmp, opts).size();
            }
        }
        if (clipCount > outMaxClips) {
            outMaxClips = clipCount;
            outSampleModel = mfs.GetName(mh);
            if (outMaxClips > kFbxEmbeddedWarnMinClips) {
                return true;
            }
        }
    }

    return outMaxClips > kFbxEmbeddedWarnMinClips;
}

ExtractionResult ExtractionService::ExtractFileList(const MyArray<MyHandle>& files,
                                                    const ExtractionOptions& opts,
                                                    const fs::path& outFolder,
                                                    ExtractionProgressFn progressCb) {
    ExtractionResult acc;
    if (outFolder.empty() || files.empty()) {
        RecordError(acc, "Invalid output folder or empty file list");
        return acc;
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    CharString rootErr;
    if (!EnsureDirectoryReady(outFolder, rootErr)) {
        RecordError(acc, rootErr);
        EmitProgress(opts, 0, files.size(), ExtractionStage::Preparing, outFolder.u8string(), "ERR", rootErr, LogLevel::Error);
        return acc;
    }

    ExtractionOptions tmpCtx = opts;
    tmpCtx.batch = true;
    const size_t totalFiles = files.size();
    size_t progress = 0;
    MyArray<CharString> seenTextureKeys;
    MyArray<CharString> exportedSkelKeys;
    MyDict<CharString, MyArray<CharString>> perDirModelDedup;
    MyDict<CharString, MyArray<CharString>> perDirSharedKeys;
    MyDict<CharString, MyDict<CharString, DiffuseExportIntent>> perDirCombinedIntents;

    if (!opts.raw && opts.mdlSaveWithTextures) {
        MyDict<CharString, MyArray<MyHandle>> modelsByDir;
        for (MyHandle h : files) {
            if (h == kInvalidHandle || mfs.IsFolder(h)) continue;
            if (AppSession::DetectAssetType(h) != MetroAssetType::Model) continue;
            fs::path relPath(mfs.GetFullPath(h));
            fs::path targetDir = relPath.has_parent_path() ? (outFolder / relPath.parent_path()) : outFolder;
            modelsByDir[ToLowerAsciiExt(targetDir.u8string())].push_back(h);
        }
        for (const auto& kv : modelsByDir) {
            if (kv.second.size() <= 1) continue;
            auto& combined = perDirCombinedIntents[kv.first];
            auto& sharedKeys = perDirSharedKeys[kv.first];
            bool dummyEye = false;
            for (MyHandle mh : kv.second) {
                if (IsCancelRequested(opts)) {
                    acc.cancelled = true;
                    acc.error = "Export cancelled by user";
                    return acc;
                }
                MemStream st = mfs.OpenFileStream(mh);
                MetroModel probe;
                if (st && probe.LoadFromData(st, mh)) {
                    ScanModelDiffuseIntents(&probe, opts.mdlExcludeCollision, combined, dummyEye);
                    if (opts.mdlSaveLods) {
                        if (probe.HasLodModel(0)) ScanModelDiffuseIntents(probe.GetLodModel(0), opts.mdlExcludeCollision, combined, dummyEye);
                        if (probe.HasLodModel(1)) ScanModelDiffuseIntents(probe.GetLodModel(1), opts.mdlExcludeCollision, combined, dummyEye);
                    }
                }
            }
            for (const auto& ikv : combined) {
                if (ikv.second.usedByOpaque && ikv.second.usedByAlpha) {
                    sharedKeys.push_back(ikv.first);
                }
            }
        }
    }

    const CharString cfgSummary = FormatOptionsAuditSummary(tmpCtx);
    TelemetryLog::Get().Push(LogLevel::Info, "Export",
        "Start filtered list export: " + std::to_string(totalFiles) + " file(s) -> " + outFolder.u8string() + " | " + cfgSummary);
    if (!EmitProgress(opts, 0, totalFiles, ExtractionStage::Preparing,
            "Список файлов (" + std::to_string(totalFiles) + ")",
            "CFG", cfgSummary)) {
        acc.cancelled = true;
        acc.error = "Export cancelled by user";
        return acc;
    }
    if (!EmitProgress(opts, 0, totalFiles, ExtractionStage::Preparing,
            "Filtered list (" + std::to_string(totalFiles) + " files)",
            "OK", "Exporting " + std::to_string(totalFiles) + " filtered file(s)")) {
        acc.cancelled = true;
        acc.error = "Export cancelled by user";
        return acc;
    }

    for (MyHandle h : files) {
        if (IsCancelRequested(opts)) {
            acc.cancelled = true;
            break;
        }
        if (h == kInvalidHandle || mfs.IsFolder(h)) {
            ++progress;
            continue;
        }

        const CharString fullPath = mfs.GetFullPath(h);
        const CharString fileName = mfs.GetName(h);
        fs::path relPath(fullPath);
        fs::path targetDir = relPath.has_parent_path() ? (outFolder / relPath.parent_path()) : outFolder;

        CharString dirErr;
        if (!EnsureDirectoryReady(targetDir, dirErr)) {
            RecordError(acc, dirErr);
            EmitProgress(opts, progress, totalFiles, ExtractionStage::Preparing, fileName, "ERR", dirErr, LogLevel::Error);
            ++progress;
            continue;
        }

        tmpCtx.file = h;
        tmpCtx.type = AppSession::DetectAssetType(h);

        ExtractionOptions itemCtx = tmpCtx;
        if (opts.progressEventCb) {
            itemCtx.progressEventCb = [&](const ExtractionProgressEvent& cev) -> bool {
                if (IsCancelRequested(opts)) return false;
                ExtractionProgressEvent fwd = cev;
                fwd.current = progress;
                fwd.total = totalFiles;
                if (totalFiles > 0) {
                    float subFrac = 0.0f;
                    if (cev.progressOverridePct >= 0.0f) {
                        subFrac = Clamp(cev.progressOverridePct / 100.0f, 0.0f, 0.98f);
                    } else if (cev.total > 0) {
                        subFrac = Clamp(scast<float>(cev.current) / scast<float>(cev.total), 0.0f, 0.98f);
                    }
                    fwd.progressOverridePct = Clamp(((scast<float>(progress) + subFrac) * 100.0f) / scast<float>(totalFiles), 0.0f, 99.5f);
                }
                if (fwd.stage == ExtractionStage::Finalizing) {
                    fwd.stage = (tmpCtx.type == MetroAssetType::Texture) ? ExtractionStage::Textures : ExtractionStage::Geometry;
                }
                if (!fwd.itemLabel.empty() && fwd.itemLabel != fileName) {
                    fwd.itemLabel = fileName + " · " + fwd.itemLabel;
                } else {
                    fwd.itemLabel = fileName;
                }
                return opts.progressEventCb(fwd);
            };
        }

        ExtractionResult sub;
        bool wasSkipped = false;
        if (opts.raw) {
            const bool isRawTextureFile = (tmpCtx.type == MetroAssetType::Texture) ||
                                          !ExtractVfsTextureRelativeKey(fullPath).empty();
            if (isRawTextureFile && !opts.rawExportIncludeTextures) {
                wasSkipped = true;
            } else {
                sub = ExtractRawFile(itemCtx, targetDir / fileName);
                if (sub.ok && tmpCtx.type == MetroAssetType::Model &&
                    opts.rawExportIncludeTextures && opts.mdlSaveWithTextures) {
                    MemStream st = mfs.OpenFileStream(h);
                    MetroModel rawMdl;
                    if (st && rawMdl.LoadFromData(st, h)) {
                        const size_t beforeTex = sub.writtenFiles.size();
                        ExtractRawModelTextures(&rawMdl, itemCtx, targetDir, seenTextureKeys, sub.writtenFiles);
                        sub.filesProcessed += (sub.writtenFiles.size() - beforeTex);
                    }
                }
            }
        } else {
            switch (tmpCtx.type) {
                case MetroAssetType::Texture: {
                    const CharString relKey = ExtractVfsTextureRelativeKey(fullPath);
                    if (!relKey.empty()) {
                        const CharString norm = TextureMipResolver::NormalizeTextureKey(relKey);
                        bool dup = false;
                        for (const auto& s : seenTextureKeys) {
                            if (s == norm) { dup = true; break; }
                        }
                        if (!dup) {
                            seenTextureKeys.push_back(norm);
                            EmitProgress(opts, progress, totalFiles, ExtractionStage::Textures, fileName);
                            TextureSaveHelper(targetDir, itemCtx, relKey, false, 0, sub.writtenFiles, false, false);
                            sub.filesProcessed = sub.writtenFiles.size();
                            sub.ok = !sub.writtenFiles.empty();
                            if (sub.ok) {
                                EmitProgress(opts, progress, totalFiles, ExtractionStage::Textures, fileName,
                                    sub.writtenFiles.size() > 1 ? "PBR" : "OK",
                                    fileName + " (" + std::to_string(sub.writtenFiles.size()) + " map(s))");
                            } else {
                                RecordError(sub, "Failed to write texture: " + fileName);
                                EmitProgress(opts, progress, totalFiles, ExtractionStage::Textures, fileName, "ERR", sub.error, LogLevel::Error);
                            }
                        } else {
                            wasSkipped = true;
                        }
                    } else {
                        sub = ExtractTexture(itemCtx, targetDir / MakeFileOutputName(h, itemCtx));
                    }
                } break;
                case MetroAssetType::Model: {
                    const CharString dirKey = ToLowerAsciiExt(targetDir.u8string());
                    const auto skIt = perDirSharedKeys.find(dirKey);
                    const auto ciIt = perDirCombinedIntents.find(dirKey);
                    const fs::path mdlOutPath = targetDir / MakeFileOutputName(h, itemCtx);
                    sub = ExtractModelInternal(
                        itemCtx,
                        mdlOutPath,
                        (skIt != perDirSharedKeys.end() && !skIt->second.empty()) ? &skIt->second : nullptr,
                        (ciIt != perDirCombinedIntents.end() && !ciIt->second.empty()) ? &ciIt->second : nullptr,
                        &perDirModelDedup[dirKey],
                        &exportedSkelKeys,
                        &outFolder);
                    if (sub.ok && !sub.cancelled && !sub.writtenFiles.empty() && opts.folderAttachmentsMode != FolderAttachmentsMode::Off) {
                        ExportModelAttachmentsSubfolder(h, mdlOutPath, itemCtx, acc);
                        if (acc.cancelled) {
                            sub.cancelled = true;
                        }
                    }
                } break;
                case MetroAssetType::Sound:
                    sub = ExtractSound(itemCtx, targetDir / MakeFileOutputName(h, itemCtx));
                    break;
                case MetroAssetType::Localization:
                    sub = ExtractLocalization(itemCtx, targetDir / MakeFileOutputName(h, itemCtx));
                    break;
                default:
                    if (opts.folderSkipAuxMeshFiles && EndsWithCIExt(fileName, ".mesh")) {
                        wasSkipped = true;
                    } else {
                        sub = ExtractRawFile(itemCtx, targetDir / MakeFileOutputName(h, itemCtx));
                    }
                    break;
            }
        }

        if (sub.cancelled) {
            acc.cancelled = true;
            break;
        }
        if (wasSkipped) {
            acc.skippedCount++;
        } else if (sub.ok) {
            acc.filesProcessed += sub.filesProcessed;
            acc.skippedCount += sub.skippedCount;
            acc.writtenFiles.insert(acc.writtenFiles.end(), sub.writtenFiles.begin(), sub.writtenFiles.end());
            for (const CharString& w : sub.warnings) RecordWarningUnique(acc, w);
            for (const CharString& s : sub.skippedItems) RecordSkipUnique(acc, s);
        } else {
            if (!sub.errors.empty()) {
                for (const CharString& e : sub.errors) {
                    RecordError(acc, e);
                }
            } else if (!sub.error.empty()) {
                RecordError(acc, fullPath + ": " + sub.error);
            } else {
                RecordError(acc, "Failed to export: " + fullPath);
            }
        }

        ++progress;
        const ExtractionStage curStage = (tmpCtx.type == MetroAssetType::Texture)
            ? ExtractionStage::Textures : ExtractionStage::Geometry;
        if (!EmitProgress(opts, progress, totalFiles, curStage, fileName)) {
            acc.cancelled = true;
            break;
        }
        if (progressCb) {
            if (!progressCb(progress, totalFiles, fullPath)) {
                acc.cancelled = true;
                break;
            }
        }
    }

    if (acc.cancelled || IsCancelRequested(opts)) {
        acc.cancelled = true;
        acc.ok = false;
        acc.error = "Export cancelled by user";
        return acc;
    }

    if (!acc.errors.empty()) {
        acc.ok = false;
        acc.error = "Completed with " + std::to_string(acc.errors.size()) + " error(s). First: " + acc.errors.front();
        return acc;
    }

    acc.ok = (acc.filesProcessed > 0 || acc.skippedCount > 0);
    if (!acc.ok && acc.error.empty()) {
        RecordError(acc, "No files were extracted from the filtered list");
    } else if (acc.ok) {
        EmitProgress(opts, totalFiles, totalFiles, ExtractionStage::Finalizing, "Filtered export complete",
            "OK", "Exported " + std::to_string(acc.writtenFiles.size()) + " file(s)");
    }
    return acc;
}

} // namespace mex
