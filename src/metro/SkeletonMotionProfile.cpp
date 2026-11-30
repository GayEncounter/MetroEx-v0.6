#include "metro/SkeletonMotionProfile.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroModel.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroMotion.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace mex {

namespace {

static CharString ToLowerSlash(const CharString& s) {
    CharString out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '/') out.push_back('\\');
        else out.push_back(scast<char>(std::tolower(scast<unsigned char>(c))));
    }
    while (!out.empty() && out.back() == '\\') {
        out.pop_back();
    }
    return out;
}

static CharString TrimAscii(const CharString& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(scast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(scast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

static bool WildcardMatchSingle(const CharString& str, const CharString& pat) {
    size_t s = 0, p = 0, starIdx = CharString::npos, matchIdx = 0;
    while (s < str.size()) {
        if (p < pat.size() && (pat[p] == '?' || pat[p] == str[s])) {
            ++s;
            ++p;
        } else if (p < pat.size() && pat[p] == '*') {
            starIdx = p++;
            matchIdx = s;
        } else if (starIdx != CharString::npos) {
            p = starIdx + 1;
            s = ++matchIdx;
        } else {
            return false;
        }
    }
    while (p < pat.size() && pat[p] == '*') {
        ++p;
    }
    return p == pat.size();
}

} // namespace

CharString NormalizeSkeletonKey(const CharString& path) {
    return ToLowerSlash(TrimAscii(path));
}

CharString ExtractMotionFolderRel(const CharString& fullVfsPath) {
    CharString norm = ToLowerSlash(fullVfsPath);
    const size_t lastSlash = norm.find_last_of('\\');
    if (lastSlash != CharString::npos) {
        norm = norm.substr(0, lastSlash);
    } else {
        norm.clear();
    }
    static const CharString kPrefix = "content\\motions\\";
    if (norm.rfind(kPrefix, 0) == 0) {
        norm = norm.substr(kPrefix.size());
    }
    return norm;
}

CharString ExtractMotionPrefixGroup(const CharString& clipName) {
    const CharString low = ToLowerSlash(clipName);
    if (low.empty()) return "_other";

    // Preserve DLC tags cleanly: z_dlc1_medved_idle -> z_dlc1_medved (or ak_reload -> ak)
    size_t start = 0;
    if (low.rfind("z_dlc", 0) == 0 && low.size() > 7 && low[6] == '_') {
        start = 7;
    }
    const size_t u = low.find('_', start);
    if (u == CharString::npos || u == 0) {
        return low;
    }
    return low.substr(0, u);
}

bool MatchesWildcardMasks(const CharString& text, const CharString& masksSpec) {
    const CharString trimmed = TrimAscii(masksSpec);
    if (trimmed.empty()) {
        return true;
    }
    const CharString lowText = ToLowerSlash(text);

    size_t pos = 0;
    bool anyToken = false;
    while (pos < trimmed.size()) {
        size_t sep = trimmed.find_first_of(";,|", pos);
        if (sep == CharString::npos) sep = trimmed.size();
        CharString tok = ToLowerSlash(TrimAscii(trimmed.substr(pos, sep - pos)));
        pos = (sep < trimmed.size()) ? (sep + 1) : sep;
        if (tok.empty()) continue;
        anyToken = true;

        const bool hasWild = (tok.find('*') != CharString::npos || tok.find('?') != CharString::npos);
        if (hasWild) {
            if (WildcardMatchSingle(lowText, tok)) return true;
        } else {
            if (lowText.find(tok) != CharString::npos) return true;
        }
    }
    return !anyToken;
}

bool SkeletonMotionProfile::MatchesEntry(const CharString& folderRel, const CharString& clipName) const {
    const CharString lowFolder = ToLowerSlash(folderRel);
    const CharString lowName = ToLowerSlash(clipName);

    for (const CharString& ex : excludedClips) {
        if (ToLowerSlash(ex) == lowName) {
            return false;
        }
    }
    for (const CharString& inc : includedClips) {
        if (ToLowerSlash(inc) == lowName) {
            return true;
        }
    }
    for (const CharString& f : selectedFolders) {
        const CharString lf = ToLowerSlash(f);
        if (lf.empty()) continue;
        if (lowFolder == lf) {
            return true;
        }
        // Match direct or nested subfolders if user checked a parent folder
        if (lowFolder.size() > lf.size() && lowFolder.rfind(lf, 0) == 0 && lowFolder[lf.size()] == '\\') {
            return true;
        }
    }
    return false;
}

MyArray<size_t> SkeletonMotionProfile::ResolveIndices(const MetroModel* mdl) const {
    MyArray<size_t> out;
    if (!mdl || !mdl->IsAnimated()) {
        return out;
    }
    const size_t n = mdl->GetNumMotions();
    if (n == 0) {
        return out;
    }

    std::unordered_set<CharString> folderSet;
    folderSet.reserve(selectedFolders.size() * 2 + 1);
    for (const CharString& f : selectedFolders) {
        const CharString lf = ToLowerSlash(f);
        if (!lf.empty()) folderSet.insert(lf);
    }
    std::unordered_set<CharString> incSet;
    incSet.reserve(includedClips.size() * 2 + 1);
    for (const CharString& c : includedClips) {
        const CharString lc = ToLowerSlash(c);
        if (!lc.empty()) incSet.insert(lc);
    }
    std::unordered_set<CharString> excSet;
    excSet.reserve(excludedClips.size() * 2 + 1);
    for (const CharString& c : excludedClips) {
        const CharString lc = ToLowerSlash(c);
        if (!lc.empty()) excSet.insert(lc);
    }

    out.reserve(n / 4 + 16);
    std::unordered_set<MyHandle> seenHandles;
    for (size_t i = 0; i < n; ++i) {
        const MyHandle mh = mdl->GetMotionFileHandle(i);
        if (mh != kInvalidHandle && !seenHandles.insert(mh).second) {
            continue;
        }
        const CharString lowName = ToLowerSlash(mdl->GetMotionName(i));
        if (excSet.count(lowName) > 0) {
            continue;
        }
        if (incSet.count(lowName) > 0) {
            out.push_back(i);
            continue;
        }
        if (!folderSet.empty()) {
            const CharString fRel = ExtractMotionFolderRel(mdl->GetMotionPath(i));
            if (folderSet.count(fRel) > 0) {
                out.push_back(i);
                continue;
            }
            // Check ancestor folder matches
            CharString anc = fRel;
            bool matched = false;
            while (!anc.empty()) {
                const size_t sl = anc.find_last_of('\\');
                if (sl == CharString::npos) break;
                anc = anc.substr(0, sl);
                if (folderSet.count(anc) > 0) {
                    matched = true;
                    break;
                }
            }
            if (matched) {
                out.push_back(i);
            }
        }
    }
    return out;
}

MyArray<bool> SkeletonMotionProfile::ResolveMask(const MyArray<MotionEntryMeta>& entries) const {
    MyArray<bool> mask(entries.size(), false);
    if (entries.empty()) return mask;

    std::unordered_set<CharString> folderSet;
    for (const CharString& f : selectedFolders) {
        const CharString lf = ToLowerSlash(f);
        if (!lf.empty()) folderSet.insert(lf);
    }
    std::unordered_set<CharString> incSet;
    for (const CharString& c : includedClips) {
        const CharString lc = ToLowerSlash(c);
        if (!lc.empty()) incSet.insert(lc);
    }
    std::unordered_set<CharString> excSet;
    for (const CharString& c : excludedClips) {
        const CharString lc = ToLowerSlash(c);
        if (!lc.empty()) excSet.insert(lc);
    }

    for (size_t i = 0; i < entries.size(); ++i) {
        const CharString lowName = ToLowerSlash(entries[i].name);
        if (excSet.count(lowName) > 0) {
            mask[i] = false;
            continue;
        }
        if (incSet.count(lowName) > 0) {
            mask[i] = true;
            continue;
        }
        if (!folderSet.empty()) {
            const CharString fRel = ToLowerSlash(entries[i].folderRel);
            if (folderSet.count(fRel) > 0) {
                mask[i] = true;
                continue;
            }
            CharString anc = fRel;
            while (!anc.empty()) {
                const size_t sl = anc.find_last_of('\\');
                if (sl == CharString::npos) break;
                anc = anc.substr(0, sl);
                if (folderSet.count(anc) > 0) {
                    mask[i] = true;
                    break;
                }
            }
        }
    }
    return mask;
}

SkeletonMotionProfile SkeletonMotionProfile::BuildCompactFromMask(const CharString& skeletonPath,
                                                                  const MyArray<MotionEntryMeta>& entries,
                                                                  const MyArray<bool>& selectedMask) {
    SkeletonMotionProfile prof;
    prof.skeletonPath = NormalizeSkeletonKey(skeletonPath);
    const size_t n = (std::min)(entries.size(), selectedMask.size());
    if (n == 0) return prof;

    // Group entries by exact leaf folderRel to decide whether storing Folder + Exclude is shorter than Include
    struct FolderStats {
        size_t total = 0;
        size_t selected = 0;
    };
    std::unordered_map<CharString, FolderStats> byFolder;
    for (size_t i = 0; i < n; ++i) {
        const CharString f = ToLowerSlash(entries[i].folderRel);
        FolderStats& st = byFolder[f];
        ++st.total;
        if (selectedMask[i]) ++st.selected;
    }

    std::unordered_set<CharString> pickedFolders;
    for (const auto& kv : byFolder) {
        if (kv.first.empty() || kv.second.total == 0) continue;
        // Store folder rule if 100% selected, or (>= 6 clips and > 70% selected -> fewer XML entries as Exclude)
        if (kv.second.selected == kv.second.total ||
            (kv.second.total >= 6 && kv.second.selected * 10 >= kv.second.total * 7)) {
            pickedFolders.insert(kv.first);
            prof.selectedFolders.push_back(kv.first);
        }
    }
    std::sort(prof.selectedFolders.begin(), prof.selectedFolders.end());

    // Ensure subfolder clips don't collide with an ancestor selectedFolder
    auto isCoveredByPickedFolder = [&](const CharString& fRel) -> bool {
        if (pickedFolders.count(fRel) > 0) return true;
        CharString anc = fRel;
        while (!anc.empty()) {
            const size_t sl = anc.find_last_of('\\');
            if (sl == CharString::npos) break;
            anc = anc.substr(0, sl);
            if (pickedFolders.count(anc) > 0) return true;
        }
        return false;
    };

    std::unordered_set<CharString> seenInc;
    std::unordered_set<CharString> seenExc;
    for (size_t i = 0; i < n; ++i) {
        const CharString fRel = ToLowerSlash(entries[i].folderRel);
        const CharString lowName = ToLowerSlash(entries[i].name);
        const bool covered = isCoveredByPickedFolder(fRel);
        if (selectedMask[i] && !covered) {
            if (seenInc.insert(lowName).second) {
                prof.includedClips.push_back(entries[i].name);
            }
        } else if (!selectedMask[i] && covered) {
            if (seenExc.insert(lowName).second) {
                prof.excludedClips.push_back(entries[i].name);
            }
        }
    }
    std::sort(prof.includedClips.begin(), prof.includedClips.end());
    std::sort(prof.excludedClips.begin(), prof.excludedClips.end());
    return prof;
}

MyArray<MotionEntryMeta> BuildMotionCatalogFromModel(const MetroModel* mdl) {
    MyArray<MotionEntryMeta> out;
    if (!mdl || !mdl->IsAnimated()) {
        return out;
    }
    const size_t n = mdl->GetNumMotions();
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        MotionEntryMeta m;
        m.motionIdx = i;
        m.vfsHandle = mdl->GetMotionFileHandle(i);
        m.name = mdl->GetMotionName(i);
        m.vfsPath = mdl->GetMotionPath(i);
        m.folderRel = ExtractMotionFolderRel(m.vfsPath);
        m.prefixGroup = ExtractMotionPrefixGroup(m.name);
        m.durationSec = mdl->GetMotionDuration(i);
        m.numFrames = scast<size_t>(std::round(m.durationSec * scast<float>(MetroMotion::kFrameRate)));
        m.flags = mdl->GetMotionFlags(i);
        m.category = scast<uint8_t>(mdl->GetMotionCategory(i));
        m.generation = scast<uint8_t>(mdl->GetMotionGeneration(i));
        m.isPatched = mdl->IsMotionPatched(i);
        const size_t resolved = mdl->ResolveMotionSubstIndex(i);
        if (resolved != i && resolved < n) {
            m.hasChunk34Subst = true;
            m.substTargetName = mdl->GetMotionName(resolved);
        }
        out.push_back(std::move(m));
    }
    return out;
}

MyArray<SkeletonCatalogEntry> DiscoverArchiveSkeletons(const MetroFileSystem& mfs) {
    MyArray<SkeletonCatalogEntry> out;
    if (mfs.Empty()) {
        return out;
    }

    const MyArray<MyHandle> skelFiles = mfs.FindFilesInFolder("content\\meshes\\", ".skeleton.bin", true);
    out.reserve(skelFiles.size());

    for (MyHandle fh : skelFiles) {
        MemStream st = mfs.OpenFileStream(fh);
        if (!st) continue;
        MetroSkeleton skel;
        if (!skel.LoadFromData(st)) continue;

        const CharString motionsStr = skel.GetMotionsStr();
        if (motionsStr.empty()) continue;

        SkeletonCatalogEntry entry;
        entry.skeletonPath = NormalizeSkeletonKey(mfs.GetFullPath(fh));
        entry.displayName = mfs.GetName(fh);
        entry.motionsStr = motionsStr;
        entry.numBones = skel.GetNumBones();

        StringArray folders = StrSplit(motionsStr, ',');
        std::unordered_set<MyHandle> uniqueClips;
        size_t nonEmptyFolders = 0;
        for (const CharString& rawF : folders) {
            CharString f = TrimAscii(rawF);
            for (char& c : f) { if (c == '/') c = '\\'; }
            while (!f.empty() && f.back() == '\\') f.pop_back();
            while (!f.empty() && f.front() == '\\') f.erase(f.begin());
            if (f.empty()) continue;
            ++nonEmptyFolders;
            const CharString fullDir = "content\\motions\\" + f + "\\";
            const MyArray<MyHandle> m2s = mfs.FindFilesInFolder(fullDir, ".m2");
            for (MyHandle mh : m2s) {
                uniqueClips.insert(mh);
            }
        }
        entry.numFolders = nonEmptyFolders;
        entry.estimatedClipCount = uniqueClips.size();
        if (entry.estimatedClipCount > 0) {
            out.push_back(std::move(entry));
        }
    }

    std::sort(out.begin(), out.end(), [](const SkeletonCatalogEntry& a, const SkeletonCatalogEntry& b) {
        if (a.estimatedClipCount != b.estimatedClipCount) {
            return a.estimatedClipCount > b.estimatedClipCount;
        }
        return a.skeletonPath < b.skeletonPath;
    });
    return out;
}

MyArray<MotionEntryMeta> LoadSkeletonMotionCatalog(const MetroFileSystem& mfs,
                                                   const CharString& skeletonVfsPath,
                                                   CharString* outMotionsStr,
                                                   size_t* outNumBones) {
    MyArray<MotionEntryMeta> out;
    if (mfs.Empty() || skeletonVfsPath.empty()) {
        return out;
    }

    const MyHandle fh = mfs.FindFile(skeletonVfsPath);
    if (fh == kInvalidHandle || mfs.IsFolder(fh)) {
        return out;
    }
    MemStream st = mfs.OpenFileStream(fh);
    if (!st) return out;

    MetroSkeleton skel;
    if (!skel.LoadFromData(st)) return out;

    const CharString motionsStr = skel.GetMotionsStr();
    if (outMotionsStr) *outMotionsStr = motionsStr;
    if (outNumBones) *outNumBones = skel.GetNumBones();
    if (motionsStr.empty()) return out;

    const size_t numBones = skel.GetNumBones();
    StringArray folders = StrSplit(motionsStr, ',');
    std::unordered_set<MyHandle> seenHandles;

    MyArray<MyHandle> m2Handles;
    StringArray m2Paths;
    for (const CharString& rawF : folders) {
        CharString f = TrimAscii(rawF);
        for (char& c : f) { if (c == '/') c = '\\'; }
        while (!f.empty() && f.back() == '\\') f.pop_back();
        while (!f.empty() && f.front() == '\\') f.erase(f.begin());
        if (f.empty()) continue;
        const CharString fullDir = "content\\motions\\" + f + "\\";
        const MyArray<MyHandle> files = mfs.FindFilesInFolder(fullDir, ".m2");
        for (MyHandle mh : files) {
            if (seenHandles.insert(mh).second) {
                m2Handles.push_back(mh);
                m2Paths.push_back(mfs.GetFullPath(mh));
            }
        }
    }

    out.reserve(m2Handles.size());
    for (size_t i = 0; i < m2Handles.size(); ++i) {
        const MyHandle mh = m2Handles[i];
        MemStream mst = mfs.OpenFileStream(mh);
        if (!mst) continue;
        MetroMotion mot(kEmptyString);
        if (!mot.LoadHeader(mst) || mot.GetNumBones() != numBones) {
            continue;
        }
        const CharString& fn = mfs.GetName(mh);
        const CharString stem = (fn.size() > 3) ? fn.substr(0, fn.size() - 3) : fn;

        MotionEntryMeta m;
        m.motionIdx = out.size();
        m.vfsHandle = mh;
        m.name = stem;
        m.vfsPath = m2Paths[i];
        m.folderRel = ExtractMotionFolderRel(m.vfsPath);
        m.prefixGroup = ExtractMotionPrefixGroup(m.name);
        m.numFrames = mot.GetNumFrames();
        m.durationSec = scast<float>(m.numFrames) / scast<float>(MetroMotion::kFrameRate);
        m.flags = scast<uint32_t>(mot.GetFlags());
        m.generation = scast<uint8_t>(mot.GetGeneration());
        m.isPatched = mfs.HasPatchedFile(mh);
        if (!MetroModel::IsFacialMotionName(m.name, m.vfsPath)) {
            m.category = scast<uint8_t>(MetroMotionCategory::Body);
        } else if ((m.flags & 0x40u) != 0u) {
            m.category = scast<uint8_t>(MetroMotionCategory::FaceDelta);
        } else {
            m.category = scast<uint8_t>(MetroMotionCategory::FaceModelNative);
        }
        out.push_back(std::move(m));
    }
    return out;
}

} // namespace mex
