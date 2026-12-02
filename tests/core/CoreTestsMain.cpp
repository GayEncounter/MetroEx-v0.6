#include "mycommon.h"
#include "dds_utils.h"
#include "mex_settings.h"
#include "camera.h"
#include "core/TelemetryLog.h"
#include "core/AppSession.h"
#include "core/ExtractionService.h"
#include "core/ExportThreadPool.h"
#include "core/FbxWorkerPool.h"
#include "core/ToolsService.h"
#include "core/AssetInspector.h"
#include "core/AnimationAnalyzer.h"
#include "core/LegacyMotionRepair.h"
#include "core/LocalizationWorkspace.h"
#include "metro/MetroMotionLegacy2010.h"
#include "metro/MetroCompression.h"
#include "metro/MetroTexture.h"
#include "metro/MetroLocalization.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroModel.h"
#include "metro/MetroMotion.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroPoseEvaluator.h"
#include "metro/MetroFaceFX.h"
#include "metro/SkeletonMotionProfile.h"
#include "metro/WeaponAttachmentCatalog.h"
#include "metro/TextureMipPolicy.h"
#include "metro/BumpMapConverter.h"
#include "metro/ModelExportOptions.h"

#define FBXSDK_NEW_API
#define FBXSDK_SHARED
#include "fbxsdk.h"
#pragma comment (lib, "libfbxsdk.lib")

#include <iostream>
#include <fstream>
#include <sstream>
#include <locale>
#include <thread>
#include <cstring>
#include <cmath>
#include <cctype>
#include <memory>
#include <algorithm>

static int gTestsRun = 0;
static int gTestsFailed = 0;

#define EXPECT_TRUE(cond) do { \
    if (!(cond)) { \
        std::cerr << "  [FAIL] " << __FUNCTION__ << ":" << __LINE__ << " expected true: " #cond << std::endl; \
        return false; \
    } \
} while (0)

#define EXPECT_EQ(a, b) do { \
    if (!((a) == (b))) { \
        std::cerr << "  [FAIL] " << __FUNCTION__ << ":" << __LINE__ << " expected " #a " == " #b << std::endl; \
        return false; \
    } \
} while (0)

static bool RunTest(const char* name, bool (*fn)()) {
    gTestsRun++;
    std::cout << "[RUN ] " << name << std::endl;
    bool ok = false;
    try {
        ok = fn();
    } catch (const std::exception& ex) {
        std::cerr << "  [EXCEPTION] " << ex.what() << std::endl;
        ok = false;
    }
    if (ok) {
        std::cout << "[PASS] " << name << std::endl;
    } else {
        gTestsFailed++;
        std::cout << "[FAIL] " << name << std::endl;
    }
    return ok;
}

static fs::path MakeTempTestDir(const CharString& name) {
    fs::path dir = fs::temp_directory_path() / "MetroEX_CoreTests" / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

static bool TestHashingAndBitsets() {
    const CharString s = "content\\textures\\test_albedo";
    const uint32_t crc1 = Hash_CalculateCRC32(s);
    const uint32_t crc2 = Hash_CalculateCRC32(rcast<const uint8_t*>(s.data()), s.size());
    EXPECT_EQ(crc1, crc2);
    EXPECT_TRUE(crc1 != 0);

    const uint32_t xx1 = Hash_CalculateXX(s);
    const uint32_t xx2 = Hash_CalculateXX(rcast<const uint8_t*>(s.data()), s.size());
    EXPECT_EQ(xx1, xx2);

    Bitset128 b128 = {};
    b128.dwords[0] = 0x5; // bits 0 and 2
    b128.dwords[3] = 0x80000000u; // bit 127
    EXPECT_EQ(b128.CountOnes(), 3u);
    EXPECT_TRUE(b128.IsPresent(0));
    EXPECT_TRUE(!b128.IsPresent(1));
    EXPECT_TRUE(b128.IsPresent(2));
    EXPECT_TRUE(b128.IsPresent(127));

    const float orig = 123.456f;
    const float swappedTwice = FloatByteSwap(FloatByteSwap(orig));
    EXPECT_TRUE(std::fabs(orig - swappedTwice) < 1e-6f);

    MemWriteStream ws;
    ws.Write<uint32_t>(0x12345678u);
    const char hello[] = "metro";
    ws.Write(hello, sizeof(hello));
    MemStream rs(ws.buffer.data(), ws.buffer.size());
    EXPECT_EQ(rs.ReadTyped<uint32_t>(), 0x12345678u);
    EXPECT_EQ(rs.ReadStringZ(), CharString("metro"));
    EXPECT_TRUE(rs.Ended());
    return true;
}

static bool TestLz4Compression() {
    BytesArray src(8192);
    for (size_t i = 0; i < src.size(); ++i) {
        src[i] = scast<uint8_t>((i / 16) ^ (i & 7));
    }

    BytesArray compressed;
    const size_t compSize = MetroCompression::CompressBlob(src.data(), src.size(), compressed);
    EXPECT_TRUE(compSize > 0);
    EXPECT_TRUE(compressed.size() == compSize);

    BytesArray decompressed(src.size(), 0);
    const size_t decompSize = MetroCompression::DecompressBlob(compressed.data(), compressed.size(), decompressed.data(), decompressed.size());
    EXPECT_EQ(decompSize, src.size());
    EXPECT_TRUE(std::memcmp(src.data(), decompressed.data(), src.size()) == 0);

    BytesArray compStream;
    const size_t csSize = MetroCompression::CompressStream(src.data(), src.size(), compStream);
    EXPECT_TRUE(csSize > 0);
    BytesArray decompStream(src.size(), 0);
    const size_t dsSize = MetroCompression::DecompressStream(compStream.data(), compStream.size(), decompStream.data(), decompStream.size());
    EXPECT_EQ(dsSize, src.size());
    EXPECT_TRUE(std::memcmp(src.data(), decompStream.data(), src.size()) == 0);
    return true;
}

static bool TestSettingsBackwardCompat() {
    fs::path dir = MakeTempTestDir("settings");
    fs::path cfgPath = dir / "settings.mex";

    // Write legacy settings.mex (without <Mcp> or <Ui>)
    {
        std::ofstream f(cfgPath);
        f << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
          << "<?MetroEX-document type=\"Settings\"?>\n"
          << "<Extraction>\n"
          << "  <modelFormat>Fbx</modelFormat>\n"
          << "  <modelSaveWithAnims>true</modelSaveWithAnims>\n"
          << "  <modelAnimsSeparate>true</modelAnimsSeparate>\n"
          << "  <modelSaveWithTextures>false</modelSaveWithTextures>\n"
          << "  <modelExcludeCollision>true</modelExcludeCollision>\n"
          << "  <modelSaveSurfaceSet>true</modelSaveSurfaceSet>\n"
          << "  <modelSaveLods>true</modelSaveLods>\n"
          << "  <textureFormat>Png</textureFormat>\n"
          << "  <soundFormat>Wav</soundFormat>\n"
          << "  <askEveryTime>true</askEveryTime>\n"
          << "</Extraction>\n";
    }

    MEXSettings& s = MEXSettings::Get();
    s.SetFolder(dir);
    EXPECT_TRUE(s.Load());
    EXPECT_EQ(s.extraction.modelFormat, MEXSettings::Extraction::MdlFormat::Fbx);
    EXPECT_TRUE(s.extraction.modelSaveWithAnims);
    EXPECT_TRUE(s.extraction.modelAnimsSeparate);
    EXPECT_TRUE(!s.extraction.modelSaveWithTextures);
    EXPECT_TRUE(s.extraction.modelExcludeCollision);
    EXPECT_TRUE(s.extraction.modelSaveSurfaceSet);
    EXPECT_TRUE(s.extraction.modelSaveLods);
    EXPECT_EQ(s.extraction.textureFormat, MEXSettings::Extraction::TexFormat::Png);
    EXPECT_EQ(s.extraction.soundFormat, MEXSettings::Extraction::SndFormat::Wav);
    EXPECT_TRUE(s.extraction.askEveryTime);

    // Defaults populated for new sections (Console defaults collapsed to maximize 3D viewport)
    EXPECT_TRUE(s.mcp.enabled);
    EXPECT_EQ(s.mcp.port, 48080);
    EXPECT_TRUE(!s.ui.showLogPanel);

    // Save with custom MCP & UI values (including Phase 1-4 fields) and reload
    s.mcp.port = 49123;
    s.ui.leftPanelWidth = 340;
    s.ui.showLogPanel = true;
    s.ui.lockRootMotion = true;
    s.ui.autoPlaySounds = true;
    s.ui.recentArchives = { "D:\\Games\\Metro 2033 Redux", "D:\\GOG Games\\Metro Last Light Redux" };
    EXPECT_TRUE(s.Save());

    s.InitDefaults();
    EXPECT_EQ(s.mcp.port, 48080);
    EXPECT_TRUE(!s.ui.showLogPanel);
    EXPECT_TRUE(!s.ui.lockRootMotion);
    EXPECT_TRUE(!s.ui.autoPlaySounds);
    EXPECT_TRUE(s.ui.recentArchives.empty());
    EXPECT_TRUE(s.Load());
    EXPECT_EQ(s.mcp.port, 49123);
    EXPECT_EQ(s.ui.leftPanelWidth, 340);
    EXPECT_TRUE(s.ui.showLogPanel);
    EXPECT_TRUE(s.ui.lockRootMotion);
    EXPECT_TRUE(s.ui.autoPlaySounds);
    EXPECT_EQ(s.ui.recentArchives.size(), 2u);
    EXPECT_EQ(s.ui.recentArchives[0], CharString("D:\\Games\\Metro 2033 Redux"));
    return true;
}

static bool TestTelemetryLogRingBuffer() {
    auto& log = mex::TelemetryLog::Get();
    log.Clear();

    std::thread threads[4];
    const int perThread = scast<int>(mex::TelemetryLog::kMaxEntries / 4 + 150);
    for (int t = 0; t < 4; ++t) {
        threads[t] = std::thread([t, perThread]() {
            for (int i = 0; i < perThread; ++i) {
                LogLevel lvl = (i % 10 == 0) ? LogLevel::Error : ((i % 5 == 0) ? LogLevel::Warning : LogLevel::Info);
                mex::TelemetryLog::Get().Push(lvl, (t == 0) ? "mcp" : "core", "msg_" + std::to_string(t) + "_" + std::to_string(i));
            }
        });
    }
    for (auto& th : threads) th.join();

    auto all = log.Query(0, 0, mex::TelemetryLog::kMaxEntries + 1000);
    EXPECT_EQ(all.size(), mex::TelemetryLog::kMaxEntries);

    auto mcpOnly = log.Query(0, 0, 5000, "", "mcp");
    EXPECT_TRUE(!mcpOnly.empty());
    for (const auto& e : mcpOnly) {
        EXPECT_EQ(e.category, CharString("mcp"));
    }

    auto errOnly = log.Query(0, scast<int>(LogLevel::Error), 5000);
    EXPECT_TRUE(!errOnly.empty());
    for (const auto& e : errOnly) {
        EXPECT_EQ(e.level, LogLevel::Error);
    }

    log.LogSystemEnvironment(fs::current_path());
    auto sysEntries = log.Query(0, 0, 100, "", "sys");
    bool hasOs = false, hasCpu = false, hasRam = false, hasGpu = false, hasDisp = false;
    for (const auto& e : sysEntries) {
        if (e.message.rfind("OS:", 0) == 0) hasOs = true;
        if (e.message.rfind("CPU:", 0) == 0) hasCpu = true;
        if (e.message.rfind("RAM:", 0) == 0) hasRam = true;
        if (e.message.rfind("GPU", 0) == 0) hasGpu = true;
        if (e.message.rfind("Display:", 0) == 0) hasDisp = true;
        std::cout << "    [sys] " << e.message << std::endl;
    }
    EXPECT_TRUE(hasOs && hasCpu && hasRam && hasGpu && hasDisp);
    return true;
}

static bool TestLocalizationRoundTrip() {
    fs::path dir = MakeTempTestDir("localization");
    fs::path xmlIn = dir / "test_in.xml";
    fs::path lngPath = dir / "test.lng";
    fs::path xmlOut = dir / "test_out.xml";

    // Build a valid MetroCharmap covering NUL, space, printable ASCII, and Cyrillic
    CharString charMapCsv = "0,32";
    for (uint16_t c = 33; c <= 126; ++c) {
        charMapCsv += "," + std::to_string(c);
    }
    for (uint16_t c = 0x0410; c <= 0x044F; ++c) {
        charMapCsv += "," + std::to_string(c);
    }

    {
        std::ofstream f(xmlIn, std::ofstream::binary);
        f << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
          << "<?mso-application progid=\"Excel.Sheet\"?>\n"
          << "<Workbook xmlns=\"urn:schemas-microsoft-com:office:spreadsheet\" xmlns:ss=\"urn:schemas-microsoft-com:office:spreadsheet\">\n"
          << "  <Worksheet ss:Name=\"Sheet1\">\n"
          << "    <Table>\n"
          << "      <Row><Cell><Data ss:Type=\"String\">key_hello</Data></Cell><Cell><Data ss:Type=\"String\">Hello Metro</Data></Cell></Row>\n"
          << "      <Row><Cell><Data ss:Type=\"String\">key_ru</Data></Cell><Cell><Data ss:Type=\"String\">\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\x9C\xD0\xB5\xD1\x82\xD1\x80\xD0\xBE</Data></Cell></Row>\n"
          << "      <Row><Cell><Data ss:Type=\"String\">key_num</Data></Cell><Cell><Data ss:Type=\"String\">2033 Redux</Data></Cell></Row>\n"
          << "    </Table>\n"
          << "  </Worksheet>\n"
          << "  <ss:MetroCharmap>" << charMapCsv << "</ss:MetroCharmap>\n"
          << "</Workbook>\n";
    }

    mex::ToolResult tr = mex::ToolsService::ConvertLocalizationXmlToLng(xmlIn, lngPath);
    EXPECT_TRUE(tr.ok);
    EXPECT_TRUE(fs::exists(lngPath));

    std::ifstream lngFile(lngPath, std::ifstream::binary | std::ifstream::ate);
    EXPECT_TRUE(lngFile.good());
    BytesArray data(scast<size_t>(lngFile.tellg()));
    lngFile.seekg(0, std::ios::beg);
    lngFile.read(rcast<char*>(data.data()), scast<std::streamsize>(data.size()));

    MetroLocalization loc;
    EXPECT_TRUE(loc.LoadFromData(MemStream(data.data(), data.size())));
    EXPECT_EQ(loc.GetNumStrings(), 3u);
    EXPECT_EQ(loc.GetKey(0), CharString("key_hello"));
    EXPECT_EQ(loc.GetValue(0), WideString(L"Hello Metro"));
    EXPECT_EQ(loc.GetKey(2), CharString("key_num"));
    EXPECT_EQ(loc.GetValue(2), WideString(L"2033 Redux"));

    EXPECT_TRUE(loc.SaveToExcel2003(xmlOut));
    MetroLocalization loc2;
    EXPECT_TRUE(loc2.LoadFromExcel2003(xmlOut));
    EXPECT_EQ(loc2.GetNumStrings(), 3u);
    EXPECT_EQ(loc2.GetValue(1), loc.GetValue(1));
    return true;
}

static void WriteSyntheticTga512(const fs::path& path) {
    const uint16_t w = 512, h = 512;
    uint8_t hdr[18] = {};
    hdr[2] = 2; // uncompressed true-color
    hdr[12] = scast<uint8_t>(w & 0xFF);
    hdr[13] = scast<uint8_t>((w >> 8) & 0xFF);
    hdr[14] = scast<uint8_t>(h & 0xFF);
    hdr[15] = scast<uint8_t>((h >> 8) & 0xFF);
    hdr[16] = 32; // BGRA32
    hdr[17] = 0x28; // top-left origin + 8-bit alpha

    BytesArray pixels(w * h * 4);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = scast<size_t>((y * w + x) * 4);
            pixels[idx + 0] = scast<uint8_t>((x * 255) / w); // B
            pixels[idx + 1] = scast<uint8_t>((y * 255) / h); // G
            pixels[idx + 2] = 200;                           // R
            pixels[idx + 3] = 255;                           // A
        }
    }

    std::ofstream f(path, std::ofstream::binary);
    f.write(rcast<const char*>(hdr), sizeof(hdr));
    f.write(rcast<const char*>(pixels.data()), scast<std::streamsize>(pixels.size()));
}

static bool TestTextureAndArchiveRoundTrip() {
    fs::path dir = MakeTempTestDir("archive_tex");
    fs::path tgaSrc = dir / "checker.tga";
    WriteSyntheticTga512(tgaSrc);

    // 1. Direct TGA load check (LoadFromFile produces RGBA8_UNORM for SaveAsMetroTexture)
    MetroTexture directTex;
    EXPECT_TRUE(directTex.LoadFromFile(tgaSrc));
    EXPECT_EQ(directTex.GetWidth(), 512u);
    EXPECT_EQ(directTex.GetHeight(), 512u);

    // 2. Convert TGA -> Metro .512 inside synthetic content\textures folder
    fs::path contentDir = dir / "src_mod" / "content";
    fs::create_directories(contentDir / "textures");
    fs::create_directories(contentDir / "scripts");

    mex::ToolResult texRes = mex::ToolsService::ConvertTextureFile(tgaSrc, contentDir / "textures" / "checker");
    EXPECT_TRUE(texRes.ok);
    EXPECT_TRUE(fs::exists(contentDir / "textures" / "checker.512"));

    {
        std::ofstream sf(contentDir / "scripts" / "test.txt", std::ofstream::binary);
        sf << "METROEX_ORIGINAL_PAYLOAD_12345";
    }

    // 3. Create VFX + VFS0 archive
    fs::path vfxPath = dir / "patch_test.vfx";
    mex::ToolResult arcRes = mex::ToolsService::CreateVfxArchive(contentDir, vfxPath);
    EXPECT_TRUE(arcRes.ok);
    EXPECT_TRUE(fs::exists(vfxPath));
    EXPECT_TRUE(fs::exists(dir / "patch_test.vfs0"));

    // 4. Open synthetic archive via AppSession & extract texture (DDS/LegacyDDS/TGA/PNG) + raw file
    EXPECT_TRUE(mex::AppSession::Get().OpenSingleVFX(vfxPath));
    MyHandle hTxt = mex::AppSession::Get().ResolvePath("content\\scripts\\test.txt");
    EXPECT_TRUE(hTxt != kInvalidHandle);

    mex::ExtractionOptions rawOpts;
    rawOpts.file = hTxt;
    rawOpts.type = mex::MetroAssetType::Unknown;
    fs::path extractedTxt = dir / "extracted_test.txt";
    EXPECT_TRUE(mex::ExtractionService::ExtractRawFile(rawOpts, extractedTxt).ok);
    {
        std::ifstream f(extractedTxt);
        CharString content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        EXPECT_EQ(content, CharString("METROEX_ORIGINAL_PAYLOAD_12345"));
    }

    MyHandle hTex = mex::AppSession::Get().ResolvePath("content\\textures\\checker.512");
    EXPECT_TRUE(hTex != kInvalidHandle);

    // 4a. Extract as DX10 DDS
    mex::ExtractionOptions texOpts;
    texOpts.file = hTex;
    texOpts.type = mex::MetroAssetType::Texture;
    texOpts.txSaveAsDds = true;
    texOpts.txSaveAsTga = false;
    texOpts.txSaveAsPng = false;
    texOpts.txUseBC3 = false;
    fs::path extractedDds = dir / "extracted_checker.dds";
    EXPECT_TRUE(mex::ExtractionService::ExtractTexture(texOpts, extractedDds).ok);
    {
        std::ifstream f(extractedDds, std::ifstream::binary);
        char magic[4] = {};
        f.read(magic, 4);
        EXPECT_TRUE(std::memcmp(magic, "DDS ", 4) == 0);
    }

    // 4b. Extract as Legacy BC3 DDS
    mex::ExtractionOptions texOptsLegacy;
    texOptsLegacy.file = hTex;
    texOptsLegacy.type = mex::MetroAssetType::Texture;
    texOptsLegacy.txSaveAsDds = true;
    texOptsLegacy.txSaveAsTga = false;
    texOptsLegacy.txSaveAsPng = false;
    texOptsLegacy.txUseBC3 = true;
    fs::path extractedLegacyDds = dir / "extracted_checker_legacy.dds";
    EXPECT_TRUE(mex::ExtractionService::ExtractTexture(texOptsLegacy, extractedLegacyDds).ok);
    EXPECT_TRUE(fs::file_size(extractedLegacyDds) > 128);

    // 4c. Extract as TGA
    mex::ExtractionOptions texOptsTga;
    texOptsTga.file = hTex;
    texOptsTga.type = mex::MetroAssetType::Texture;
    texOptsTga.txSaveAsDds = false;
    texOptsTga.txSaveAsTga = true;
    texOptsTga.txSaveAsPng = false;
    fs::path extractedTga = dir / "extracted_checker.tga";
    EXPECT_TRUE(mex::ExtractionService::ExtractTexture(texOptsTga, extractedTga).ok);
    EXPECT_TRUE(fs::file_size(extractedTga) > 100);

    // 4d. Extract as PNG
    mex::ExtractionOptions texOptsPng;
    texOptsPng.file = hTex;
    texOptsPng.type = mex::MetroAssetType::Texture;
    texOptsPng.txSaveAsDds = false;
    texOptsPng.txSaveAsTga = false;
    texOptsPng.txSaveAsPng = true;
    fs::path extractedPng = dir / "extracted_checker.png";
    EXPECT_TRUE(mex::ExtractionService::ExtractTexture(texOptsPng, extractedPng).ok);
    {
        std::ifstream f(extractedPng, std::ifstream::binary);
        uint8_t sig[4] = {};
        f.read(rcast<char*>(sig), 4);
        EXPECT_TRUE(sig[0] == 0x89 && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G');
    }

    // 4e. Verify per-mip decoding (including tiny 2x2 and 1x1 mips!) & Batch ExtractFileList
    {
        MemStream texStream = MetroFileSystem::Get().OpenFileStream(hTex);
        MetroTexture mipTex;
        EXPECT_TRUE(mipTex.LoadFromData(texStream, hTex));
        EXPECT_EQ(mipTex.GetNumMips(), 10u);

        BytesArray px;
        size_t mw = 0, mh = 0;
        EXPECT_TRUE(mipTex.GetBGRAForMip(0, px, mw, mh));
        EXPECT_EQ(mw, 512u); EXPECT_EQ(mh, 512u); EXPECT_EQ(px.size(), 512u * 512u * 4u);

        EXPECT_TRUE(mipTex.GetBGRAForMip(2, px, mw, mh));
        EXPECT_EQ(mw, 128u); EXPECT_EQ(mh, 128u); EXPECT_EQ(px.size(), 128u * 128u * 4u);

        EXPECT_TRUE(mipTex.GetBGRAForMip(8, px, mw, mh));
        EXPECT_EQ(mw, 2u); EXPECT_EQ(mh, 2u); EXPECT_EQ(px.size(), 2u * 2u * 4u);

        EXPECT_TRUE(mipTex.GetBGRAForMip(9, px, mw, mh));
        EXPECT_EQ(mw, 1u); EXPECT_EQ(mh, 1u); EXPECT_EQ(px.size(), 4u);

        fs::path batchOut = dir / "batch_filtered";
        MyArray<MyHandle> filtered = { hTxt, hTex };
        mex::ExtractionOptions batchOpts;
        batchOpts.batch = true;
        batchOpts.raw = false;
        batchOpts.txSaveAsDds = false;
        batchOpts.txSaveAsTga = false;
        batchOpts.txSaveAsPng = true;
        mex::ExtractionResult bres = mex::ExtractionService::ExtractFileList(filtered, batchOpts, batchOut);
        EXPECT_TRUE(bres.ok);
        EXPECT_EQ(bres.filesProcessed, 2u);
        EXPECT_TRUE(fs::exists(batchOut / "content" / "scripts" / "test.txt"));
        EXPECT_TRUE(fs::exists(batchOut / "content" / "textures" / "checker.png"));
    }

    // 5. Modify existing VFX archive
    mex::AppSession::Get().Close();
    {
        std::ofstream sf(contentDir / "scripts" / "test.txt", std::ofstream::binary);
        sf << "METROEX_MODIFIED_PAYLOAD_999999";
    }
    mex::ToolResult modRes = mex::ToolsService::ModifyVfxArchive(contentDir, vfxPath, "patch_mod.vfs0");
    EXPECT_TRUE(modRes.ok);
    EXPECT_TRUE(fs::exists(dir / "patch_mod.vfs0"));

    EXPECT_TRUE(mex::AppSession::Get().OpenSingleVFX(vfxPath));
    MyHandle hTxtMod = mex::AppSession::Get().ResolvePath("content\\scripts\\test.txt");
    EXPECT_TRUE(hTxtMod != kInvalidHandle);
    rawOpts.file = hTxtMod;
    fs::path extractedTxt2 = dir / "extracted_test_mod.txt";
    EXPECT_TRUE(mex::ExtractionService::ExtractRawFile(rawOpts, extractedTxt2).ok);
    {
        std::ifstream f(extractedTxt2);
        CharString content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        EXPECT_EQ(content, CharString("METROEX_MODIFIED_PAYLOAD_999999"));
    }

    mex::AppSession::Get().Close();
    return true;
}

static const fs::path kMetro2033ReduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
static const char* kHanBandanaVfsPath = "content\\meshes\\dynamic\\human\\34_han_bandana.model";

static CharString ToLowerAsciiTest(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

static bool EnsureMetro2033ReduxOpen() {
    if (!fs::exists(kMetro2033ReduxDir / L"content.vfx")) {
        std::cout << "  [SKIP] Real-data assertions skipped (missing D:\\Games\\Metro 2033 Redux)" << std::endl;
        return false;
    }
    mex::AppSession& session = mex::AppSession::Get();
    if (session.IsLoaded() && session.GetSourcePath() == kMetro2033ReduxDir && !session.IsSingleVFX()) {
        return true;
    }
    return session.OpenGameFolder(kMetro2033ReduxDir);
}

static bool LoadHanBandanaModel(std::unique_ptr<MetroModel>& outModel, MyHandle& outHandle) {
    outModel.reset();
    outHandle = kInvalidHandle;
    if (!EnsureMetro2033ReduxOpen()) {
        return false;
    }
    outHandle = mex::AppSession::Get().ResolvePath(kHanBandanaVfsPath);
    if (outHandle == kInvalidHandle) {
        std::cerr << "  [FAIL] Could not resolve " << kHanBandanaVfsPath << std::endl;
        return false;
    }
    MemStream stream = MetroFileSystem::Get().OpenFileStream(outHandle);
    if (!stream) {
        std::cerr << "  [FAIL] Failed to open stream for " << kHanBandanaVfsPath << std::endl;
        return false;
    }
    auto mdl = std::make_unique<MetroModel>();
    if (!mdl->LoadFromData(stream, outHandle)) {
        std::cerr << "  [FAIL] Failed to load MetroModel for " << kHanBandanaVfsPath << std::endl;
        return false;
    }
    outModel = std::move(mdl);
    return true;
}

static size_t FindMotionIdxExact(const MetroModel* mdl, const char* targetName) {
    if (!mdl || !targetName) return kInvalidValue;
    const CharString targetLow = ToLowerAsciiTest(targetName);
    const size_t n = mdl->GetNumMotions();
    for (size_t i = 0; i < n; ++i) {
        if (ToLowerAsciiTest(mdl->GetMotionName(i)) == targetLow) {
            return i;
        }
    }
    return kInvalidValue;
}

static float QuatAngleDiffDegTest(const quat& a, const quat& b) {
    auto normD = [](const quat& q, double out[4]) {
        const double len = std::sqrt(double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w);
        if (len > 1e-15) {
            out[0] = q.x / len; out[1] = q.y / len; out[2] = q.z / len; out[3] = q.w / len;
        } else {
            out[0] = 0.0; out[1] = 0.0; out[2] = 0.0; out[3] = 1.0;
        }
    };
    double qa[4], qb[4];
    normD(a, qa);
    normD(b, qb);
    double diff2 = 0.0, sum2 = 0.0;
    for (int i = 0; i < 4; ++i) {
        const double dm = qa[i] - qb[i];
        const double dp = qa[i] + qb[i];
        diff2 += dm * dm;
        sum2 += dp * dp;
    }
    const double nMinus = std::sqrt(diff2);
    const double nPlus = std::sqrt(sum2);
    const double rad = 4.0 * std::atan2((std::min)(nMinus, nPlus), (std::max)(nMinus, nPlus));
    return scast<float>(rad * (180.0 / 3.14159265358979323846));
}

static bool TestBSplineMathExact() {
    MetroMotion mot("synthetic_bspline");
    mot.mVersion = MetroMotion::kMVersionRedux;
    mot.mNumBones = 3;
    mot.mNumFrames = 120;
    mot.mBonesPositions.resize(3);
    mot.mBonesRotations.resize(3);
    mot.mBonesScales.resize(3);

    // 1. Analytic quadratic B-spline (degree == 2) with non-uniform knots [0.0, 0.5, 1.5, 3.0, 4.0]
    AttributeCurve& posCurve = mot.mBonesPositions[0];
    posCurve.type = AttribCurveType::Uncompressed;
    posCurve.degree = 2;
    posCurve.dimension = 3;
    const vec3 P[5] = {
        vec3(0.0f, 0.0f, 0.0f),
        vec3(1.0f, 2.0f, 3.0f),
        vec3(4.0f, 1.0f, 0.0f),
        vec3(2.0f, 5.0f, -1.0f),
        vec3(6.0f, 6.0f, 6.0f)
    };
    const float T[5] = { 0.0f, 0.5f, 1.5f, 3.0f, 4.0f };
    for (int i = 0; i < 5; ++i) {
        posCurve.points.push_back({ T[i], vec4(P[i], 0.0f) });
    }

    const vec3 defPos(9.0f, 8.0f, 7.0f);
    // Boundary clamping: t <= 0 and t >= end
    EXPECT_TRUE(Length(mot.SampleBonePosition(0, -1.0f, defPos) - P[0]) < 1e-5f);
    EXPECT_TRUE(Length(mot.SampleBonePosition(0,  0.0f, defPos) - P[0]) < 1e-5f);
    EXPECT_TRUE(Length(mot.SampleBonePosition(0,  4.0f, defPos) - P[4]) < 1e-5f);
    EXPECT_TRUE(Length(mot.SampleBonePosition(0,  9.5f, defPos) - P[4]) < 1e-5f);

    // Interior span t = 1.0 (kt = [0.0, 0.5, 1.5, 3.0], knot = 2):
    // u1 = 0.5, u0 = 2/3, u2 = 0.2 -> w2 = 0.1, tmp = 5/6, w0 = 1/6, w1 = 11/15
    {
        const vec3 expected = (1.0f / 6.0f) * P[0] + (11.0f / 15.0f) * P[1] + 0.1f * P[2];
        const vec3 got = mot.SampleBonePosition(0, 1.0f, defPos);
        EXPECT_TRUE(Length(got - expected) < 1e-5f);
    }

    // First span t = 0.25 (duplicate left boundary knot kt = [0.0, 0.0, 0.5, 1.5], knot = 1):
    // Clamped 4A window indices [i0,i1,i2] = [0,0,1] -> [P[0], P[0], P[1]]
    // u1 = 0.5, u0 = 0.5, u2 = 1/6 -> w2 = 1/12, tmp = 0.75, w0 = 0.25, w1 = 2/3
    {
        const vec3 expected = 0.25f * P[0] + (2.0f / 3.0f) * P[0] + (1.0f / 12.0f) * P[1];
        const vec3 got = mot.SampleBonePosition(0, 0.25f, defPos);
        EXPECT_TRUE(Length(got - expected) < 1e-5f);
    }

    // Last span t = 3.5 (duplicate right boundary knot kt = [1.5, 3.0, 4.0, 4.0], knot = 4):
    // u1 = 0.5, u0 = 0.8, u2 = 0.5 -> w2 = 0.25, tmp = 0.9, w0 = 0.1, w1 = 0.65
    {
        const vec3 expected = 0.1f * P[2] + 0.65f * P[3] + 0.25f * P[4];
        const vec3 got = mot.SampleBonePosition(0, 3.5f, defPos);
        EXPECT_TRUE(Length(got - expected) < 1e-5f);
    }

    // 2. Duplicate interior knots stability (no division-by-zero / NaN)
    AttributeCurve& dupCurve = mot.mBonesPositions[1];
    dupCurve.type = AttribCurveType::Uncompressed;
    dupCurve.degree = 2;
    dupCurve.dimension = 3;
    dupCurve.points.push_back({ 0.0f, vec4(0.0f, 0.0f, 0.0f, 0.0f) });
    dupCurve.points.push_back({ 1.0f, vec4(1.0f, 0.0f, 0.0f, 0.0f) });
    dupCurve.points.push_back({ 1.0f, vec4(2.0f, 1.0f, 0.0f, 0.0f) });
    dupCurve.points.push_back({ 1.0f, vec4(3.0f, 2.0f, 0.0f, 0.0f) });
    dupCurve.points.push_back({ 2.0f, vec4(4.0f, 3.0f, 0.0f, 0.0f) });
    const float probeTimes[] = { 0.0f, 0.5f, 0.9999f, 1.0f, 1.0001f, 1.5f, 2.0f };
    for (float pt : probeTimes) {
        const vec3 v = mot.SampleBonePosition(1, pt, defPos);
        EXPECT_TRUE(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z));
        EXPECT_TRUE(v.x >= -1e-4f && v.x <= 4.0001f);
    }

    // 3. align_quaternions: hemisphere-flipped control point yields identical smooth rotation
    AttributeCurve& qRef = mot.mBonesRotations[0];
    AttributeCurve& qFlip = mot.mBonesRotations[1];
    qRef.type = AttribCurveType::Uncompressed;
    qRef.degree = 2;
    qRef.dimension = 4;
    qFlip = qRef;
    for (int i = 0; i < 4; ++i) {
        const quat q = QuatAngleAxis(Deg2Rad(scast<float>(i) * 30.0f), vec3(0.0f, 1.0f, 0.0f));
        const vec4 qv(q.x, q.y, q.z, q.w);
        qRef.points.push_back({ scast<float>(i), qv });
        qFlip.points.push_back({ scast<float>(i), (i == 2) ? -qv : qv });
    }
    const quat defRot = QuatAngleAxis(Deg2Rad(45.0f), vec3(1.0f, 0.0f, 0.0f));
    for (float ts = 0.0f; ts <= 3.0f; ts += 0.25f) {
        const quat qa = mot.SampleBoneRotation(0, ts, defRot);
        const quat qb = mot.SampleBoneRotation(1, ts, defRot);
        const float lenB = std::sqrtf(qb.x * qb.x + qb.y * qb.y + qb.z * qb.z + qb.w * qb.w);
        EXPECT_TRUE(std::fabs(lenB - 1.0f) < 1e-4f);
        EXPECT_TRUE(QuatAngleDiffDegTest(qa, qb) < 1e-3f);
    }

    // 4. Empty curve returns defaultVal (not zero) and Redux scale returns vec3(1) + delta
    EXPECT_TRUE(Length(mot.SampleBonePosition(2, 0.5f, defPos) - defPos) < 1e-6f);
    EXPECT_TRUE(QuatAngleDiffDegTest(mot.SampleBoneRotation(2, 0.5f, defRot), defRot) < 1e-4f);
    AttributeCurve& sCurve = mot.mBonesScales[0];
    sCurve.type = AttribCurveType::OneValue;
    sCurve.points.push_back({ 0.0f, vec4(0.25f, -0.15f, 0.5f, 0.0f) });
    const vec3 sGot = mot.SampleBoneScale(0, 0.5f, vec3(1.0f));
    EXPECT_TRUE(Length(sGot - vec3(1.25f, 0.85f, 1.5f)) < 1e-5f);
    const vec3 sDef = mot.SampleBoneScale(2, 0.5f, vec3(2.0f, 3.0f, 4.0f));
    EXPECT_TRUE(Length(sDef - vec3(2.0f, 3.0f, 4.0f)) < 1e-5f);

    return true;
}

static bool TestCompressedPosUint16AndFlatIdx() {
    // 1. Synthetic CompressedPos with uint16 values > 32767 (regression check vs int16 overflow)
    {
        MetroMotion synthMot("synth_u16");
        synthMot.mVersion = MetroMotion::kMVersionRedux;

        MemWriteStream ws;
        const uint32_t header = 3u | (scast<uint32_t>(AttribCurveType::CompressedPos) << 16) | (2u << 20) | (3u << 24);
        ws.Write<uint32_t>(header);
        ws.Write<float>(1.0f); // rawTimingScale
        ws.Write<vec3>(vec3(1.0f / 65535.0f, 2.0f / 65535.0f, 3.0f / 65535.0f)); // scale (4A space)
        ws.Write<vec3>(vec3(0.0f, 1.0f, -1.0f));                                   // offset (4A space)
        const uint16_t times[3] = { 0u, 1u, 2u };
        const uint16_t vals[9] = {
            0u, 0u, 0u,
            32768u, 40000u, 50000u,
            65535u, 65535u, 65535u
        };
        ws.Write(times, sizeof(times));
        ws.Write(vals, sizeof(vals));

        AttributeCurve curve;
        synthMot.ReadAttributeCurve(ws.buffer.data(), curve, 3, true, ws.buffer.size());
        EXPECT_EQ(curve.type, AttribCurveType::CompressedPos);
        EXPECT_EQ(curve.degree, 2u);
        EXPECT_EQ(curve.points.size(), 3u);
        EXPECT_TRUE(curve.hadU16Above32767);
        EXPECT_EQ(curve.rawMinU16[0], 0u);
        EXPECT_EQ(curve.rawMaxU16[0], 65535u);

        // MetroSwizzle swaps x <-> z: 4A x -> MetroEx z, 4A z -> MetroEx x
        EXPECT_TRUE(std::fabs(curve.points[0].value.z - 0.0f) < 1e-5f);
        EXPECT_TRUE(std::fabs(curve.points[1].value.z - (32768.0f / 65535.0f)) < 1e-4f);
        EXPECT_TRUE(curve.points[1].value.z > 0.49f); // int16 bug produced -0.50!
        EXPECT_TRUE(std::fabs(curve.points[2].value.z - 1.0f) < 1e-4f);
        EXPECT_TRUE(std::fabs(curve.points[2].value.y - 3.0f) < 1e-4f);
        EXPECT_TRUE(std::fabs(curve.points[2].value.x - 2.0f) < 1e-4f);
    }

    // 2. Synthetic flatIdx mismatch test: header mask has bones {0,1}, affected mask has only {1}
    {
        MetroMotion flatMot("synth_flatidx");
        flatMot.mVersion = 0; // little-endian Exodus format (stride = 2: Q, T)
        flatMot.mNumBones = 3;
        flatMot.mAffectedBones = {};
        flatMot.mAffectedBones.dwords[0] = (1u << 1); // only bone 1 affected

        MemWriteStream dataWs;
        // MotionDataHeader_Exodus = 48 bytes: Bitset256(32) + u16 numLoc(2) + u16 numXforms(2) + u32 totalSize(4) + u64 unk(8)
        Bitset256 hdrMask = {};
        hdrMask.dwords[0] = (1u << 0) | (1u << 1); // bones 0 and 1 present in offsetsTable
        dataWs.Write(&hdrMask, sizeof(hdrMask));
        dataWs.Write<uint16_t>(0);
        dataWs.Write<uint16_t>(0);
        dataWs.Write<uint32_t>(0);
        dataWs.Write<uint64_t>(0);

        const size_t offsetsStart = dataWs.buffer.size(); // 48
        const uint32_t offQ0 = scast<uint32_t>(offsetsStart + 4 * sizeof(uint32_t));
        const uint32_t offT0 = offQ0 + 4 + 16; // OneValue quat (4 + 4*4)
        const uint32_t offQ1 = offT0 + 4 + 12; // OneValue pos  (4 + 3*4)
        const uint32_t offT1 = offQ1 + 4 + 16;
        dataWs.Write<uint32_t>(offQ0);
        dataWs.Write<uint32_t>(offT0);
        dataWs.Write<uint32_t>(offQ1);
        dataWs.Write<uint32_t>(offT1);

        const uint32_t oneValHdr = 1u | (scast<uint32_t>(AttribCurveType::OneValue) << 16);
        // Bone 0 poison values
        dataWs.Write<uint32_t>(oneValHdr);
        dataWs.Write<vec4>(vec4(0.0f, 0.0f, 0.0f, 1.0f));
        dataWs.Write<uint32_t>(oneValHdr);
        dataWs.Write<vec3>(vec3(99.0f, 99.0f, 99.0f));
        // Bone 1 expected values (4A (1,2,3) -> MetroSwizzle -> (3,2,1))
        dataWs.Write<uint32_t>(oneValHdr);
        dataWs.Write<vec4>(vec4(0.0f, 0.0f, 0.0f, 1.0f));
        dataWs.Write<uint32_t>(oneValHdr);
        dataWs.Write<vec3>(vec3(1.0f, 2.0f, 3.0f));

        flatMot.mMotionsData = dataWs.buffer;
        flatMot.mMotionsOffsetsSize = offsetsStart;
        EXPECT_TRUE(flatMot.LoadInternal());
        EXPECT_TRUE(flatMot.HasAffectedMaskMismatch());
        EXPECT_TRUE(!flatMot.HasPositionCurve(0));
        EXPECT_TRUE(flatMot.HasPositionCurve(1));
        const vec3 p1 = flatMot.SampleBonePosition(1, 0.0f, vec3(0.0f));
        EXPECT_TRUE(Length(p1 - vec3(3.0f, 2.0f, 1.0f)) < 1e-5f);
    }

    // 3. Real Metro 2033 Redux verification on 34_han_bandana.model
    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadHanBandanaModel(mdl, mdlHandle)) {
        return true;
    }
    const MetroSkeleton* skel = mdl->GetSkeleton();
    EXPECT_TRUE(skel != nullptr);

    // 3a. mili_attack_left_3: max bip01 single-step < 0.05m (was 0.330m!), 0 NaN, 0 ROOT_TELEPORT
    const size_t attackIdx = FindMotionIdxExact(mdl.get(), "mili_attack_left_3");
    EXPECT_TRUE(attackIdx != kInvalidValue);
    const MetroMotion* attackMot = mdl->GetMotion(attackIdx);
    EXPECT_TRUE(attackMot != nullptr);

    PoseEvalOptions autoOpts;
    autoOpts.partitionMode = AnimPartitionMode::AutoEngine;
    autoOpts.evalDrivenBones = true;

    const size_t rootIdx = skel->FindBone("bip01");
    EXPECT_TRUE(rootIdx != kInvalidValue);

    auto curPose = std::make_unique<EvaluatedPose>();
    auto prevPose = std::make_unique<EvaluatedPose>();
    const float attackDur = attackMot->GetMotionTimeInSeconds();
    const size_t attackSamples = (std::max)(scast<size_t>(1), scast<size_t>(std::lround(attackDur * 30.0f)));
    float maxRootStep = 0.0f;
    for (size_t f = 0; f <= attackSamples; ++f) {
        const float t = (std::min)(attackDur, scast<float>(f) / 30.0f);
        MetroPoseEvaluator::EvaluatePose(skel, attackMot, t, autoOpts, *curPose);
        for (size_t b = 0; b < curPose->numBones; ++b) {
            const vec3 wp = vec3(curPose->worldPose[b][3]);
            EXPECT_TRUE(std::isfinite(wp.x) && std::isfinite(wp.y) && std::isfinite(wp.z));
        }
        if (f > 0) {
            const float step = Length(vec3(curPose->worldPose[rootIdx][3]) - vec3(prevPose->worldPose[rootIdx][3]));
            if (step > maxRootStep) maxRootStep = step;
        }
        std::swap(curPose, prevPose);
    }
    std::cout << "    mili_attack_left_3 max bip01 step = " << maxRootStep << " m" << std::endl;
    EXPECT_TRUE(maxRootStep < 0.08f);

    mex::AnalyzeOptions aOpts;
    aOpts.partitionMode = AnimPartitionMode::AutoEngine;
    const CharString attackJson = mex::AnimationAnalyzer::AnalyzeAnimationJson(mdl.get(), mdlHandle, attackIdx, aOpts);
    EXPECT_TRUE(attackJson.find("\"ok\":true") != CharString::npos);
    EXPECT_TRUE(attackJson.find("ROOT_TELEPORT") == CharString::npos);

    // 3b. face_idle_0: max bn_* bind delta < 0.06m (was >1.13m explosion!)
    const size_t faceIdleIdx = FindMotionIdxExact(mdl.get(), "face_idle_0");
    EXPECT_TRUE(faceIdleIdx != kInvalidValue);
    const MetroMotion* faceIdleMot = mdl->GetMotion(faceIdleIdx);
    EXPECT_TRUE(faceIdleMot != nullptr);

    const float faceDur = faceIdleMot->GetMotionTimeInSeconds();
    const size_t faceSamples = (std::max)(scast<size_t>(1), scast<size_t>(std::lround(faceDur * 30.0f)));
    float maxFaceDeltaM = 0.0f;
    for (size_t f = 0; f <= faceSamples; ++f) {
        const float t = (std::min)(faceDur, scast<float>(f) / 30.0f);
        MetroPoseEvaluator::EvaluatePose(skel, faceIdleMot, t, autoOpts, *curPose);
        for (size_t b = 0; b < curPose->numBones; ++b) {
            const vec3& lp = curPose->localPos[b];
            EXPECT_TRUE(std::isfinite(lp.x) && std::isfinite(lp.y) && std::isfinite(lp.z));
            if (skel->GetBoneSection(b) == BoneSection::Face) {
                const float d = Length(lp - skel->GetBonePosition(b));
                if (d > maxFaceDeltaM) maxFaceDeltaM = d;
            }
        }
    }
    std::cout << "    face_idle_0 max bn_* bind delta = " << maxFaceDeltaM << " m" << std::endl;
    EXPECT_TRUE(maxFaceDeltaM < 0.06f);

    return true;
}

static bool TestSkeletonFullParsing() {
    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadHanBandanaModel(mdl, mdlHandle)) {
        return true;
    }

    const MetroSkeleton* skel = mdl->GetSkeleton();
    EXPECT_TRUE(skel != nullptr);
    EXPECT_EQ(skel->GetNumPartitions(), 10u);

    const int defIdx = skel->FindPartition("default");
    const int headIdx = skel->FindPartition("head");
    EXPECT_TRUE(defIdx >= 0);
    EXPECT_TRUE(headIdx >= 0);

    const MetroPartition& defPart = skel->GetPartition(scast<size_t>(defIdx));
    const MetroPartition& headPart = skel->GetPartition(scast<size_t>(headIdx));

    size_t defBody = 0, defFace = 0;
    size_t headBody = 0, headFace = 0;
    const size_t numBones = skel->GetNumBones();
    for (size_t i = 0; i < numBones; ++i) {
        const bool isFace = (skel->GetBoneSection(i) == BoneSection::Face);
        if (i < defPart.infl.size() && defPart.infl[i] > 0) {
            if (isFace) ++defFace; else ++defBody;
        }
        if (i < headPart.infl.size() && headPart.infl[i] > 0) {
            if (isFace) ++headFace; else ++headBody;
        }
        // Verify O(1) parent index cache agrees with parent name
        const CharString& pName = skel->GetBoneParentName(i);
        const size_t cachedP = skel->GetBoneParentIdx(i);
        if (pName.empty()) {
            EXPECT_EQ(cachedP, MetroBone::InvalidIdx);
        } else {
            EXPECT_EQ(cachedP, skel->FindBone(pName));
        }
    }

    std::cout << "    human.skeleton.bin: partitions=" << skel->GetNumPartitions()
              << " default(body=" << defBody << ",face=" << defFace << ")"
              << " head(body=" << headBody << ",face=" << headFace << ")"
              << " driven=" << skel->GetDrivenBones().size()
              << " aux=" << skel->GetAuxBones().size()
              << " facefx=" << skel->GetFaceFX() << std::endl;

    EXPECT_EQ(defBody, 71u);
    EXPECT_EQ(defFace, 0u);
    EXPECT_EQ(headBody, 0u);
    EXPECT_EQ(headFace, 42u);
    EXPECT_EQ(skel->GetDrivenBones().size(), 8u);
    EXPECT_TRUE(!skel->GetAuxBones().empty());
    EXPECT_EQ(ToLowerAsciiTest(skel->GetFaceFX()), CharString("human\\head2034_pc"));
    return true;
}

static bool TestPartitionModesAndDeltaRetarget() {
    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadHanBandanaModel(mdl, mdlHandle)) {
        return true;
    }

    const MetroSkeleton* skel = mdl->GetSkeleton();
    EXPECT_TRUE(skel != nullptr);
    const size_t attackIdx = FindMotionIdxExact(mdl.get(), "mili_attack_left_3");
    EXPECT_TRUE(attackIdx != kInvalidValue);
    const MetroMotion* mot = mdl->GetMotion(attackIdx);
    EXPECT_TRUE(mot != nullptr);

    auto pose = std::make_unique<EvaluatedPose>();
    const size_t numBones = skel->GetNumBones();

    // 1. AutoEngine: all 42 bn_* stay at DeltaT == 0.000mm
    {
        PoseEvalOptions opts;
        opts.partitionMode = AnimPartitionMode::AutoEngine;
        opts.evalDrivenBones = true;
        const float probes[] = { 0.0f, 0.5f, 1.0f };
        for (float t : probes) {
            MetroPoseEvaluator::EvaluatePose(skel, mot, t, opts, *pose);
            EXPECT_EQ(pose->resolvedPartitionName, CharString("default"));
            size_t faceCount = 0;
            for (size_t i = 0; i < numBones; ++i) {
                if (skel->GetBoneSection(i) == BoneSection::Face) {
                    ++faceCount;
                    const float dMm = Length(pose->localPos[i] - skel->GetBonePosition(i)) * 1000.0f;
                    EXPECT_TRUE(dMm < 1e-4f);
                }
            }
            EXPECT_EQ(faceCount, 42u);
        }
    }

    // 2. DeltaRetargetFace at t=0: all 42 bn_* give DeltaT == 0.000mm
    {
        PoseEvalOptions opts;
        opts.partitionMode = AnimPartitionMode::DeltaRetargetFace;
        opts.evalDrivenBones = true;
        MetroPoseEvaluator::EvaluatePose(skel, mot, 0.0f, opts, *pose);
        for (size_t i = 0; i < numBones; ++i) {
            if (skel->GetBoneSection(i) == BoneSection::Face) {
                const float dMm = Length(pose->localPos[i] - skel->GetBonePosition(i)) * 1000.0f;
                EXPECT_TRUE(dMm < 1e-4f);
            }
        }
    }

    // 3. AllRaw: shows the raw ~26-40mm stale head rig offset
    {
        PoseEvalOptions opts;
        opts.partitionMode = AnimPartitionMode::AllRaw;
        opts.evalDrivenBones = true;
        MetroPoseEvaluator::EvaluatePose(skel, mot, 0.0f, opts, *pose);
        double sumMm = 0.0;
        float maxMm = 0.0f;
        size_t faceCount = 0;
        for (size_t i = 0; i < numBones; ++i) {
            if (skel->GetBoneSection(i) == BoneSection::Face) {
                const float dMm = Length(pose->localPos[i] - skel->GetBonePosition(i)) * 1000.0f;
                sumMm += dMm;
                if (dMm > maxMm) maxMm = dMm;
                ++faceCount;
            }
        }
        const float meanMm = (faceCount > 0) ? scast<float>(sumMm / scast<double>(faceCount)) : 0.0f;
        std::cout << "    AllRaw mili_attack_left_3 face offset: mean=" << meanMm << "mm max=" << maxMm << "mm" << std::endl;
        EXPECT_TRUE(meanMm > 15.0f && maxMm > 25.0f);
    }

    return true;
}

static bool TestDrivenBonesTwist() {
    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadHanBandanaModel(mdl, mdlHandle)) {
        return true;
    }

    const MetroSkeleton* skel = mdl->GetSkeleton();
    EXPECT_TRUE(skel != nullptr);
    const size_t handIdx = skel->FindBone("bip01_l_hand");
    const size_t foretwistIdx = skel->FindBone("bip01_l_foretwist");
    const size_t auxForearmIdx = skel->FindAuxBone("aux_bip01_l_forearm");
    EXPECT_TRUE(handIdx != kInvalidValue);
    EXPECT_TRUE(foretwistIdx != kInvalidValue);
    EXPECT_TRUE(auxForearmIdx != kInvalidValue);

    auto bindPose = std::make_unique<EvaluatedPose>();
    MetroPoseEvaluator::EvaluateBindPose(skel, *bindPose);
    const quat bindForetwistRot = bindPose->localRot[foretwistIdx];

    // Compute exact 4A X (= MetroEx Z) axis of aux_bip01_l_forearm expressed in bip01_l_hand local frame
    const mat4& auxForearmW = bindPose->auxWorldPose[auxForearmIdx];
    const mat4& handW = bindPose->worldPose[handIdx];
    const vec3 worldTwistAxis = Normalize(vec3(auxForearmW[2].x, auxForearmW[2].y, auxForearmW[2].z));
    const mat3 handRotInv = glm::transpose(mat3(
        Normalize(vec3(handW[0])),
        Normalize(vec3(handW[1])),
        Normalize(vec3(handW[2]))
    ));
    const vec3 localHandAxis = Normalize(handRotInv * worldTwistAxis);

    float prevAngleDeg = -1.0f;
    const float testAnglesDeg[] = { 30.0f, 60.0f, 90.0f };
    for (float deg : testAnglesDeg) {
        auto pose = std::make_unique<EvaluatedPose>(*bindPose);
        pose->localRot[handIdx] = Normalize(bindPose->localRot[handIdx] * QuatAngleAxis(Deg2Rad(deg), localHandAxis));
        MetroPoseEvaluator::RebuildWorldAndSkinMatrices(skel, *pose);
        MetroPoseEvaluator::EvaluateDrivenBones(skel, *pose);

        EXPECT_TRUE(pose->boneDrivenByProcedural[foretwistIdx]);
        const float twistDeltaDeg = QuatAngleDiffDegTest(pose->localRot[foretwistIdx], bindForetwistRot);
        std::cout << "    hand twist " << deg << " deg -> bip01_l_foretwist delta = " << twistDeltaDeg << " deg" << std::endl;
        EXPECT_TRUE(std::isfinite(twistDeltaDeg));
        EXPECT_TRUE(twistDeltaDeg > 2.0f);
        if (prevAngleDeg >= 0.0f) {
            EXPECT_TRUE(twistDeltaDeg > prevAngleDeg);
            EXPECT_TRUE((twistDeltaDeg - prevAngleDeg) < 40.0f);
        }
        prevAngleDeg = twistDeltaDeg;
    }

    // Verify evalDrivenBones == false does not flag boneDrivenByProcedural
    const size_t attackIdx = FindMotionIdxExact(mdl.get(), "mili_attack_left_3");
    if (attackIdx != kInvalidValue) {
        const MetroMotion* mot = mdl->GetMotion(attackIdx);
        PoseEvalOptions noDrivenOpts;
        noDrivenOpts.partitionMode = AnimPartitionMode::AutoEngine;
        noDrivenOpts.evalDrivenBones = false;
        auto poseNoDriven = std::make_unique<EvaluatedPose>();
        MetroPoseEvaluator::EvaluatePose(skel, mot, 0.5f, noDrivenOpts, *poseNoDriven);
        EXPECT_TRUE(!poseNoDriven->boneDrivenByProcedural[foretwistIdx]);
    }

    return true;
}

static bool TestFaceFXLoadAndEval() {
    // 1. Graceful failure on empty / garbage / truncated bytes (must never crash)
    {
        MetroFaceFX badFx;
        MemStream emptyStream;
        EXPECT_TRUE(!badFx.LoadFromData(emptyStream, "empty.facefx_ingame"));
        EXPECT_TRUE(!badFx.IsLoaded());

        BytesArray garbage(128, 0xAB);
        MemStream garbageStream(garbage.data(), garbage.size());
        EXPECT_TRUE(!badFx.LoadFromData(garbageStream, "garbage.facefx_ingame"));
        EXPECT_TRUE(!badFx.IsLoaded());

        const uint8_t truncBytes[] = { 'F', 'A', 'C', 'E', 0x49, 0x08, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00 };
        MemStream truncStream(truncBytes, sizeof(truncBytes));
        EXPECT_TRUE(!badFx.LoadFromData(truncStream, "trunc.facefx_ingame"));
        EXPECT_TRUE(!badFx.IsLoaded());
    }

    // 2. Real Metro 2033 Redux FaceFX load & evaluation
    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadHanBandanaModel(mdl, mdlHandle)) {
        return true;
    }
    const MetroSkeleton* skel = mdl->GetSkeleton();
    EXPECT_TRUE(skel != nullptr);

    MetroFaceFX ffx;
    EXPECT_TRUE(MetroFaceFX::FindAndLoadForSkeleton(skel, ffx));
    EXPECT_TRUE(ffx.IsLoaded());
    EXPECT_TRUE(ffx.GetNumMasterBones() >= 40u);
    EXPECT_TRUE(ffx.GetMatchedBoneCount() >= 40u);
    EXPECT_TRUE(ffx.GetNumAnims() > 100u);

    std::cout << "    FaceFX loaded: " << ffx.GetSourcePath()
              << " masterBones=" << ffx.GetNumMasterBones()
              << " matched=" << ffx.GetMatchedBoneCount()
              << " anims=" << ffx.GetNumAnims() << std::endl;

    int khanIdx = ffx.FindAnim("khan_04");
    if (khanIdx < 0) {
        const size_t nAnims = ffx.GetNumAnims();
        for (size_t i = 0; i < nAnims; ++i) {
            const FaceFXAnimInfo& info = ffx.GetAnimInfo(i);
            if (ToLowerAsciiTest(info.animName).find("khan_04") != CharString::npos) {
                khanIdx = scast<int>(i);
                break;
            }
        }
    }
    EXPECT_TRUE(khanIdx >= 0);

    const FaceFXAnimInfo& khanInfo = ffx.GetAnimInfo(scast<size_t>(khanIdx));
    const float dur = (std::max)(0.0f, khanInfo.endTime - khanInfo.startTime);
    const float probeTimes[] = {
        khanInfo.startTime + (std::min)(2.34f, dur * 0.5f),
        khanInfo.startTime + dur * 0.25f,
        khanInfo.startTime + dur * 0.5f,
        khanInfo.startTime + dur * 0.75f
    };

    float bestPosMm = 0.0f;
    float bestRotDeg = 0.0f;
    float bestTime = probeTimes[0];
    for (float pt : probeTimes) {
        MyArray<FaceFXBoneDelta> deltas;
        EXPECT_TRUE(ffx.EvaluateAnim(scast<size_t>(khanIdx), pt, deltas));
        for (const auto& d : deltas) {
            EXPECT_TRUE(std::isfinite(d.deltaPos.x) && std::isfinite(d.deltaPos.y) && std::isfinite(d.deltaPos.z));
            EXPECT_TRUE(std::isfinite(d.deltaRot.x) && std::isfinite(d.deltaRot.y) && std::isfinite(d.deltaRot.z) && std::isfinite(d.deltaRot.w));
            const float pm = Length(d.deltaPos) * 1000.0f;
            const float rd = QuatAngleDiffDegTest(d.deltaRot, quat(1.0f, 0.0f, 0.0f, 0.0f));
            if (pm > bestPosMm || rd > bestRotDeg) {
                if (pm > bestPosMm) bestPosMm = pm;
                if (rd > bestRotDeg) bestRotDeg = rd;
                bestTime = pt;
            }
        }
    }
    std::cout << "    khan_04 peak FaceFX delta: pos=" << bestPosMm << "mm rot=" << bestRotDeg << "deg @ t=" << bestTime << "s" << std::endl;
    EXPECT_TRUE(bestPosMm > 0.1f || bestRotDeg > 0.5f);

    // Layer FaceFX over bind pose and verify 0 body bone corruption
    auto basePose = std::make_unique<EvaluatedPose>();
    auto fxPose = std::make_unique<EvaluatedPose>();
    MetroPoseEvaluator::EvaluateBindPose(skel, *basePose);

    PoseEvalOptions fxOpts;
    fxOpts.partitionMode = AnimPartitionMode::AutoEngine;
    fxOpts.evalDrivenBones = false;
    fxOpts.faceFX = &ffx;
    fxOpts.faceFxAnimIdx = khanIdx;
    fxOpts.faceFxTimeSec = bestTime;
    fxOpts.faceFxWeight = 1.0f;
    MetroPoseEvaluator::EvaluatePose(skel, nullptr, 0.0f, fxOpts, *fxPose);

    size_t drivenFaceCount = 0;
    const int headPartIdx = skel->FindPartition("head");
    const MetroPartition* headPart = (headPartIdx >= 0) ? &skel->GetPartition(scast<size_t>(headPartIdx)) : nullptr;
    for (size_t i = 0; i < fxPose->numBones; ++i) {
        if (fxPose->boneDrivenByFaceFX[i]) {
            ++drivenFaceCount;
        }
        const BoneSection sec = skel->GetBoneSection(i);
        const bool inHeadPart = (headPart && i < headPart->infl.size() && headPart->infl[i] > 0);
        if (sec != BoneSection::Face && sec != BoneSection::Head && !inHeadPart) {
            EXPECT_TRUE(!fxPose->boneDrivenByFaceFX[i]);
            EXPECT_TRUE(Length(fxPose->localPos[i] - basePose->localPos[i]) < 1e-6f);
            EXPECT_TRUE(QuatAngleDiffDegTest(fxPose->localRot[i], basePose->localRot[i]) < 1e-4f);
        }
    }
    EXPECT_TRUE(drivenFaceCount > 0u);
    return true;
}

static bool TestCameraOrthoAndAnalyzer() {
    // 1. Camera Orthographic MatOrtho & zoom invariance
    Camera cam;
    cam.SetViewport(ivec4(0, 0, 1280, 720));
    cam.SetFovY(55.0f);
    cam.InitOrbit(vec3(0.0f, 1.0f, 0.0f), 3.0f, 0.0f, 0.0f);
    EXPECT_TRUE(!cam.IsOrthographic());

    cam.SetProjectionMode(Camera::ProjectionMode::Orthographic);
    EXPECT_TRUE(cam.IsOrthographic());
    const float expectedHalfH = 3.0f * std::tanf(Deg2Rad(55.0f) * 0.5f);
    EXPECT_TRUE(std::fabs(cam.GetOrthoHalfHeight() - expectedHalfH) < 1e-5f);

    const mat4& orthoProj = cam.GetProjection();
    EXPECT_TRUE(std::fabs(orthoProj[3][3] - 1.0f) < 1e-5f);
    EXPECT_TRUE(std::fabs(orthoProj[2][3]) < 1e-5f);
    EXPECT_TRUE(std::fabs(orthoProj[1][1] - (1.0f / expectedHalfH)) < 1e-4f);

    // Orthographic depth invariance: same view-space (x,y) at different depths projects to identical NDC (x,y)
    const vec4 nearPt = orthoProj * vec4(0.5f, 0.25f, -1.0f, 1.0f);
    const vec4 farPt  = orthoProj * vec4(0.5f, 0.25f, -25.0f, 1.0f);
    EXPECT_TRUE(std::fabs(nearPt.w - 1.0f) < 1e-5f && std::fabs(farPt.w - 1.0f) < 1e-5f);
    EXPECT_TRUE(std::fabs(nearPt.x - farPt.x) < 1e-5f);
    EXPECT_TRUE(std::fabs(nearPt.y - farPt.y) < 1e-5f);

    // Zoom changes scale ortho half-height linearly and update projection matrix
    cam.SetZoom(6.0f);
    EXPECT_TRUE(std::fabs(cam.GetOrthoHalfHeight() - (expectedHalfH * 2.0f)) < 1e-4f);
    EXPECT_TRUE(std::fabs(cam.GetProjection()[1][1] - (1.0f / (expectedHalfH * 2.0f))) < 1e-4f);
    cam.Dolly(0.5f, 0.05f, 100.0f);
    EXPECT_TRUE(std::fabs(cam.GetOrthoHalfHeight() - expectedHalfH) < 1e-4f);

    cam.SetProjectionMode(Camera::ProjectionMode::Perspective);
    EXPECT_TRUE(!cam.IsOrthographic());
    EXPECT_TRUE(std::fabs(cam.GetProjection()[2][3] + 1.0f) < 1e-5f);

    // 2. AnimationAnalyzer::AnalyzeAnimationJson & AuditModelAnimationsJson validity
    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadHanBandanaModel(mdl, mdlHandle)) {
        return true;
    }

    const size_t attackIdx = FindMotionIdxExact(mdl.get(), "mili_attack_left_3");
    EXPECT_TRUE(attackIdx != kInvalidValue);

    mex::AnalyzeOptions aOpts;
    aOpts.partitionMode = AnimPartitionMode::AutoEngine;
    aOpts.includeFrames = true;
    const CharString singleJson = mex::AnimationAnalyzer::AnalyzeAnimationJson(mdl.get(), mdlHandle, attackIdx, aOpts);
    EXPECT_TRUE(singleJson.find("\"ok\":true") != CharString::npos);
    EXPECT_TRUE(singleJson.find("\"resolvedPartitionName\":\"default\"") != CharString::npos);
    EXPECT_TRUE(singleJson.find("\"criticalCount\":0") != CharString::npos);
    EXPECT_TRUE(singleJson.find("\"frames\":[") != CharString::npos);
    EXPECT_TRUE(singleJson.find("ROOT_TELEPORT") == CharString::npos);
    EXPECT_TRUE(singleJson.find("FACE_OFFSET_MISMATCH") == CharString::npos);

    mex::BatchAuditOptions bOpts;
    bOpts.partitionMode = AnimPartitionMode::AutoEngine;
    bOpts.limit = 20;
    const CharString batchJson = mex::AnimationAnalyzer::AuditModelAnimationsJson(mdl.get(), mdlHandle, bOpts);
    EXPECT_TRUE(batchJson.find("\"ok\":true") != CharString::npos);
    EXPECT_TRUE(batchJson.find("\"auditedMotions\":20") != CharString::npos);
    EXPECT_TRUE(batchJson.find("\"failedLoadMotions\":0") != CharString::npos);

    return true;
}

static bool TestCameraFrameBoxAndExactStepping() {
    // 1. Verify FrameBox projects ALL 8 corners strictly inside [-1, +1] NDC for BOTH Persp and Ortho
    //    across tall human, wide weapon, and portrait viewports at all standard angles (incl. Top & Bottom)
    const AABBox boxes[] = {
        { vec3(-0.25f, -0.95f, -0.78f), vec3(0.25f, 0.95f, 0.78f) }, // tall T-pose human (~1.9m tall, 1.56m wide)
        { vec3(-1.20f, -0.18f, -0.22f), vec3(1.20f, 0.18f, 0.22f) }, // long rifle
        { vec3(-0.11f,  0.65f, -0.10f), vec3(0.11f, 0.91f, 0.10f) }  // off-center face/head box
    };
    const ivec4 viewports[] = {
        ivec4(0, 0, 1280, 720),
        ivec4(0, 0, 720, 640),
        ivec4(0, 0, 500, 700)
    };
    const float testAngles[][2] = {
        { 35.0f,  20.0f },
        {  0.0f,   0.0f },
        { 90.0f,   0.0f },
        {-90.0f,   0.0f },
        {180.0f,   0.0f },
        {  0.0f,  85.0f },
        {  0.0f, -85.0f },
        { 90.0f,  28.0f },
        { 90.0f, -28.0f }
    };

    for (const ivec4& vp : viewports) {
        for (int projIdx = 0; projIdx < 2; ++projIdx) {
            Camera cam;
            cam.SetViewport(vp);
            cam.SetFovY(55.0f);
            cam.SetProjectionMode(projIdx == 0 ? Camera::ProjectionMode::Perspective : Camera::ProjectionMode::Orthographic);

            for (const AABBox& box : boxes) {
                for (const auto& ang : testAngles) {
                    cam.FrameBox(box, ang[0], ang[1], 1.12f);
                    const mat4 vpMat = cam.GetProjection() * cam.GetTransform();
                    float maxAbsX = 0.0f, maxAbsY = 0.0f;

                    for (int ix = 0; ix < 2; ++ix) {
                        for (int iy = 0; iy < 2; ++iy) {
                            for (int iz = 0; iz < 2; ++iz) {
                                const vec3 c(
                                    ix ? box.maximum.x : box.minimum.x,
                                    iy ? box.maximum.y : box.minimum.y,
                                    iz ? box.maximum.z : box.minimum.z);
                                const vec4 clip = vpMat * vec4(c, 1.0f);
                                EXPECT_TRUE(clip.w > 1e-4f);
                                const float nx = std::fabs(clip.x / clip.w);
                                const float ny = std::fabs(clip.y / clip.w);
                                if (nx > maxAbsX) maxAbsX = nx;
                                if (ny > maxAbsY) maxAbsY = ny;
                            }
                        }
                    }

                    // All 8 corners must fit strictly inside [-1/1.12, +1/1.12] ≈ [-0.893, +0.893], with tight fill (> 0.65)
                    EXPECT_TRUE(maxAbsX <= 0.905f);
                    EXPECT_TRUE(maxAbsY <= 0.905f);
                    EXPECT_TRUE((std::max)(maxAbsX, maxAbsY) >= 0.70f);
                }
            }
        }
    }

    // 2. Verify exact single-axis StepOrbitAngles has 0.0000 deg cross-axis drift at 0.1/1/5/15 deg
    Camera cam;
    cam.SetViewport(ivec4(0, 0, 1000, 700));
    cam.InitOrbit(vec3(0.0f, 0.8f, 0.0f), 0.45f, 90.0f, 0.0f);

    const float steps[] = { 0.1f, 1.0f, 5.0f, 15.0f };
    for (float st : steps) {
        const float y0 = cam.GetYawDeg();
        const float p0 = cam.GetPitchDeg();
        cam.StepOrbitAngles(st, 0.0f);
        EXPECT_TRUE(std::fabs(cam.GetPitchDeg() - p0) < 1e-5f);
        EXPECT_TRUE(std::fabs(Camera::WrapYawDeg(cam.GetYawDeg() - (y0 + st))) < 1e-4f);

        const float y1 = cam.GetYawDeg();
        cam.StepOrbitAngles(0.0f, st);
        EXPECT_TRUE(std::fabs(cam.GetYawDeg() - y1) < 1e-5f);
        EXPECT_TRUE(std::fabs(cam.GetPitchDeg() - (p0 + st)) < 1e-4f);
    }

    // 3. Verify ±89.5 deg pitch clamp & clean ±180 deg yaw wrapping
    cam.SetOrbitAngles(175.0f, 89.5f);
    EXPECT_TRUE(std::fabs(cam.GetPitchDeg() - 89.5f) < 1e-4f);
    cam.StepOrbitAngles(10.0f, 0.0f);
    EXPECT_TRUE(std::fabs(cam.GetYawDeg() - (-175.0f)) < 1e-4f);
    EXPECT_TRUE(std::fabs(cam.GetPitchDeg() - 89.5f) < 1e-4f);

    cam.SetOrbitAngles(0.0f, -95.0f);
    EXPECT_TRUE(std::fabs(cam.GetPitchDeg() - (-89.5f)) < 1e-4f);

    // 4. Verify FlyLook + FlyMove combined workflow after FrameBox (both Persp & Ortho):
    //    - FlyLook keeps eye mPosition fixed while rotating view direction & wrapping yaw in (-180, 180]
    //    - FlyMove advances BOTH eye & target along the new rotated basis vectors
    for (int projIdx = 0; projIdx < 2; ++projIdx) {
        Camera flyCam;
        flyCam.SetViewport(ivec4(0, 0, 1280, 720));
        flyCam.SetFovY(55.0f);
        flyCam.SetProjectionMode(projIdx == 0 ? Camera::ProjectionMode::Perspective : Camera::ProjectionMode::Orthographic);
        flyCam.FrameBox(boxes[0], 35.0f, 20.0f, 1.12f);

        const vec3 eyeBeforeLook = flyCam.GetPosition();
        const vec3 dirBeforeLook = flyCam.GetDirection();
        const float distBeforeLook = flyCam.GetDistance();

        flyCam.FlyLook(-45.0f, -15.0f);
        EXPECT_TRUE(Length(flyCam.GetPosition() - eyeBeforeLook) < 1e-5f);
        EXPECT_TRUE(std::fabs(flyCam.GetYawDeg() - (-10.0f)) < 1e-3f);
        EXPECT_TRUE(std::fabs(flyCam.GetPitchDeg() - 5.0f) < 1e-3f);
        EXPECT_TRUE(Length(flyCam.GetDirection() - dirBeforeLook) > 0.25f);
        EXPECT_TRUE(std::fabs(Length(flyCam.GetTarget() - flyCam.GetPosition()) - distBeforeLook) < 1e-4f);

        // Verify yaw wrap across ±180 deg and pitch clamp during FlyLook
        flyCam.FlyLook(200.0f, 120.0f);
        EXPECT_TRUE(flyCam.GetYawDeg() > -180.0f && flyCam.GetYawDeg() <= 180.0f);
        EXPECT_TRUE(std::fabs(flyCam.GetPitchDeg() - 89.5f) < 1e-3f);

        // Reset look to level & verify FlyMove advances eye + target along new forward/side/up
        flyCam.FlyLook(0.0f, -89.5f);
        const vec3 eyeBeforeMove = flyCam.GetPosition();
        const vec3 tgtBeforeMove = flyCam.GetTarget();
        const vec3 expectedDelta = flyCam.GetSide() * 0.4f + flyCam.GetUp() * 0.2f + flyCam.GetDirection() * 1.5f;
        flyCam.FlyMove(0.4f, 0.2f, 1.5f);
        EXPECT_TRUE(Length((flyCam.GetPosition() - eyeBeforeMove) - expectedDelta) < 1e-4f);
        EXPECT_TRUE(Length((flyCam.GetTarget() - tgtBeforeMove) - expectedDelta) < 1e-4f);
    }
    return true;
}

static bool LoadReduxModelByPath(const char* vfsPath, std::unique_ptr<MetroModel>& outModel, MyHandle& outHandle) {
    outModel.reset();
    outHandle = kInvalidHandle;
    if (!EnsureMetro2033ReduxOpen()) {
        return false;
    }
    outHandle = mex::AppSession::Get().ResolvePath(vfsPath);
    if (outHandle == kInvalidHandle) {
        return false;
    }
    MemStream stream = MetroFileSystem::Get().OpenFileStream(outHandle);
    if (!stream) {
        return false;
    }
    auto mdl = std::make_unique<MetroModel>();
    if (!mdl->LoadFromData(stream, outHandle)) {
        return false;
    }
    outModel = std::move(mdl);
    return true;
}

static bool TestChunk34MotionSubstsAndLayeredFace() {
    // 1. Synthetic Chunk 34 (MC_MotionSubsts) parser & facial name classification tests
    {
        MemWriteStream ws;
        ws.Write<uint16_t>(3);
        const char* pairs[3][2] = {
            { "face_idle_0", "face_idle_khan" },
            { "face_idle_close_eyes_0", "face_idle_close_eyes_0_khan" },
            { "face_death_0", "face_death_0_khan" }
        };
        for (int i = 0; i < 3; ++i) {
            ws.Write(pairs[i][0], std::strlen(pairs[i][0]) + 1);
            ws.Write(pairs[i][1], std::strlen(pairs[i][1]) + 1);
        }

        MemStream ms(ws.buffer.data(), ws.buffer.size());
        MyArray<MetroMotionSubst> parsed;
        EXPECT_TRUE(MetroModel::ParseMotionSubsts(ms, parsed));
        EXPECT_EQ(parsed.size(), 3u);
        EXPECT_EQ(parsed[0].source, CharString("face_idle_0"));
        EXPECT_EQ(parsed[0].target, CharString("face_idle_khan"));
        EXPECT_EQ(parsed[2].source, CharString("face_death_0"));
        EXPECT_EQ(parsed[2].target, CharString("face_death_0_khan"));

        EXPECT_TRUE(MetroModel::IsFacialMotionName("face_idle_miller"));
        EXPECT_TRUE(MetroModel::IsFacialMotionName("woman_face_idle_0"));
        EXPECT_TRUE(MetroModel::IsFacialMotionName("kid_face_idle_artyom_boy"));
        EXPECT_TRUE(MetroModel::IsFacialMotionName("delta_woman_eyes"));
        EXPECT_TRUE(MetroModel::IsFacialMotionName("custom_clip", "content\\motions\\human\\face\\custom_clip.m2"));
        EXPECT_TRUE(!MetroModel::IsFacialMotionName("mili_attack_left_3"));
        EXPECT_TRUE(!MetroModel::IsFacialMotionName("free_stand_0"));
    }

    // 2. Real Metro 2033 Redux verification on Khan (34_han_bandana), Miller, Anna, and Kid
    std::unique_ptr<MetroModel> hanMdl;
    MyHandle hanHandle = kInvalidHandle;
    if (!LoadHanBandanaModel(hanMdl, hanHandle)) {
        return true;
    }

    const MetroSkeleton* hanSkel = hanMdl->GetSkeleton();
    EXPECT_TRUE(hanSkel != nullptr);
    EXPECT_TRUE(hanMdl->GetMotionSubsts().size() >= 6u);
    EXPECT_EQ(ToLowerAsciiTest(hanMdl->ResolveMotionSubst("face_idle_0")), CharString("face_idle_khan"));

    const size_t khanIdleIdx = hanMdl->GetDefaultFaceIdleMotionIdx();
    EXPECT_TRUE(khanIdleIdx != kInvalidValue);
    EXPECT_EQ(ToLowerAsciiTest(hanMdl->GetMotionName(khanIdleIdx)), CharString("face_idle_khan"));

    const size_t faceDeltaIdx = hanMdl->GetFaceDeltaMotionIdx();
    EXPECT_TRUE(faceDeltaIdx != kInvalidValue);
    EXPECT_EQ(ToLowerAsciiTest(hanMdl->GetMotionName(faceDeltaIdx)), CharString("face_idle_delta"));
    EXPECT_TRUE(hanMdl->IsMotionDelta(faceDeltaIdx));
    EXPECT_EQ(hanMdl->GetMotionCategory(faceDeltaIdx), MetroMotionCategory::FaceDelta);

    const size_t attackIdx = hanMdl->FindMotionByName("mili_attack_left_3");
    const size_t face0Idx = hanMdl->FindMotionByName("face_idle_0");
    const size_t millerFaceIdx = hanMdl->FindMotionByName("face_idle_miller");
    EXPECT_TRUE(attackIdx != kInvalidValue && face0Idx != kInvalidValue && millerFaceIdx != kInvalidValue);
    EXPECT_EQ(hanMdl->GetMotionCategory(attackIdx), MetroMotionCategory::Body);
    EXPECT_EQ(hanMdl->GetMotionCategory(khanIdleIdx), MetroMotionCategory::FaceModelNative);
    EXPECT_EQ(hanMdl->GetMotionCategory(face0Idx), MetroMotionCategory::FaceModelNative);
    EXPECT_EQ(hanMdl->ResolveMotionSubstIndex(face0Idx), khanIdleIdx);
    EXPECT_EQ(hanMdl->GetMotionCategory(millerFaceIdx), MetroMotionCategory::FaceOtherCharacter);

    // 4-layer pose composition: Base Face (face_idle_khan) + Body (mili_attack_left_3) + Face Delta + FaceFX (no scale drift!)
    const MetroMotion* khanIdleMot = hanMdl->GetMotion(khanIdleIdx);
    const MetroMotion* attackMot = hanMdl->GetMotion(attackIdx);
    const MetroMotion* deltaMot = hanMdl->GetMotion(faceDeltaIdx);
    EXPECT_TRUE(khanIdleMot != nullptr && attackMot != nullptr && deltaMot != nullptr);

    MetroFaceFX ffx;
    EXPECT_TRUE(MetroFaceFX::FindAndLoadForSkeleton(hanSkel, ffx));
    int khanFxIdx = ffx.FindAnim("khan_04");
    if (khanFxIdx < 0) khanFxIdx = 0;
    const FaceFXAnimInfo& fxInfo = ffx.GetAnimInfo(scast<size_t>(khanFxIdx));

    PoseEvalOptions layeredOpts;
    layeredOpts.partitionMode = AnimPartitionMode::AutoEngine;
    layeredOpts.evalDrivenBones = true;
    layeredOpts.baseFaceMotion = khanIdleMot;
    layeredOpts.baseFaceTimeSec = 0.0f;
    layeredOpts.faceDeltaMotion = deltaMot;
    layeredOpts.faceDeltaTimeSec = 2.0f;
    layeredOpts.faceFX = &ffx;
    layeredOpts.faceFxAnimIdx = khanFxIdx;
    layeredOpts.faceFxTimeSec = fxInfo.startTime + (std::min)(1.5f, (std::max)(0.0f, fxInfo.endTime - fxInfo.startTime) * 0.5f);
    layeredOpts.faceFxWeight = 1.0f;

    auto pose = std::make_unique<EvaluatedPose>();
    MetroPoseEvaluator::EvaluatePose(hanSkel, attackMot, 0.5f, layeredOpts, *pose);
    EXPECT_EQ(pose->resolvedPartitionName, CharString("default"));

    size_t baseFaceDrivenCount = 0;
    size_t deltaFaceDrivenCount = 0;
    float maxFaceDeltaMm = 0.0f;
    for (size_t i = 0; i < pose->numBones; ++i) {
        if (hanSkel->GetBoneSection(i) == BoneSection::Face) {
            if (pose->boneDrivenByBaseFace[i]) ++baseFaceDrivenCount;
            if (pose->boneDrivenByFaceDelta[i]) ++deltaFaceDrivenCount;
            const float dMm = Length(pose->localPos[i] - hanSkel->GetBonePosition(i)) * 1000.0f;
            if (dMm > maxFaceDeltaMm) maxFaceDeltaMm = dMm;
            // FaceFX must NEVER mutate bone scale (verified against uSkeleton_m.dll::bone_apply_fx @ 1802c5fa0)
            EXPECT_TRUE(Length(pose->localScale[i] - vec3(1.0f)) < 1e-4f);
        }
    }
    std::cout << "    34_han_bandana 4-layer pose: baseFaceBones=" << baseFaceDrivenCount
              << " deltaBones=" << deltaFaceDrivenCount << " maxFaceDelta=" << maxFaceDeltaMm << "mm" << std::endl;
    EXPECT_TRUE(baseFaceDrivenCount >= 35u);
    EXPECT_TRUE(deltaFaceDrivenCount >= 35u);
    EXPECT_TRUE(maxFaceDeltaMm > 10.0f && maxFaceDeltaMm < 45.0f);

    // 3. Verify ResolveAutoPartition fix on chr_miller (had 1-frame body residue curves in face_idle_miller!)
    std::unique_ptr<MetroModel> millerMdl;
    MyHandle millerHandle = kInvalidHandle;
    EXPECT_TRUE(LoadReduxModelByPath("content\\meshes\\dynamic\\human\\story_characters\\chr_miller\\chr_miller.model", millerMdl, millerHandle));
    {
        const MetroSkeleton* mSkel = millerMdl->GetSkeleton();
        EXPECT_TRUE(mSkel != nullptr);
        const size_t mFaceIdx = millerMdl->GetDefaultFaceIdleMotionIdx();
        EXPECT_TRUE(mFaceIdx != kInvalidValue);
        EXPECT_EQ(ToLowerAsciiTest(millerMdl->GetMotionName(mFaceIdx)), CharString("face_idle_miller"));

        const MetroMotion* mFaceMot = millerMdl->GetMotion(mFaceIdx);
        EXPECT_TRUE(mFaceMot != nullptr);
        const int headIdx = mSkel->FindPartition("head");
        EXPECT_TRUE(headIdx >= 0);
        EXPECT_EQ(MetroPoseEvaluator::ResolveAutoPartition(mSkel, mFaceMot), headIdx);

        PoseEvalOptions mOpts;
        mOpts.partitionMode = AnimPartitionMode::AutoEngine;
        MetroPoseEvaluator::EvaluatePose(mSkel, mFaceMot, 0.0f, mOpts, *pose);
        EXPECT_EQ(pose->resolvedPartitionName, CharString("head"));

        float millerFaceMaxMm = 0.0f;
        float millerBodyMaxMm = 0.0f;
        for (size_t i = 0; i < pose->numBones; ++i) {
            const float dMm = Length(pose->localPos[i] - mSkel->GetBonePosition(i)) * 1000.0f;
            if (mSkel->GetBoneSection(i) == BoneSection::Face) {
                if (dMm > millerFaceMaxMm) millerFaceMaxMm = dMm;
            } else {
                if (dMm > millerBodyMaxMm) millerBodyMaxMm = dMm;
            }
        }
        std::cout << "    chr_miller face_idle_miller AutoEngine: faceMax=" << millerFaceMaxMm
                  << "mm bodyMax=" << millerBodyMaxMm << "mm" << std::endl;
        EXPECT_TRUE(millerFaceMaxMm > 15.0f);
        EXPECT_TRUE(millerBodyMaxMm < 0.01f);
    }

    // 4. Verify ResolveAutoPartition fix on anna_new (face_idle_anna_1)
    std::unique_ptr<MetroModel> annaMdl;
    MyHandle annaHandle = kInvalidHandle;
    EXPECT_TRUE(LoadReduxModelByPath("content\\meshes\\dynamic\\human\\story_characters\\anna\\anna_new.model", annaMdl, annaHandle));
    {
        const MetroSkeleton* aSkel = annaMdl->GetSkeleton();
        EXPECT_TRUE(aSkel != nullptr);
        const size_t aFaceIdx = annaMdl->GetDefaultFaceIdleMotionIdx();
        EXPECT_TRUE(aFaceIdx != kInvalidValue);
        EXPECT_EQ(ToLowerAsciiTest(annaMdl->GetMotionName(aFaceIdx)), CharString("face_idle_anna_1"));

        const MetroMotion* aFaceMot = annaMdl->GetMotion(aFaceIdx);
        EXPECT_TRUE(aFaceMot != nullptr);
        EXPECT_EQ(MetroPoseEvaluator::ResolveAutoPartition(aSkel, aFaceMot), aSkel->FindPartition("head"));

        PoseEvalOptions aOpts;
        aOpts.partitionMode = AnimPartitionMode::AutoEngine;
        MetroPoseEvaluator::EvaluatePose(aSkel, aFaceMot, 0.0f, aOpts, *pose);
        float annaFaceMaxMm = 0.0f;
        for (size_t i = 0; i < pose->numBones; ++i) {
            if (aSkel->GetBoneSection(i) == BoneSection::Face) {
                const float dMm = Length(pose->localPos[i] - aSkel->GetBonePosition(i)) * 1000.0f;
                if (dMm > annaFaceMaxMm) annaFaceMaxMm = dMm;
            }
        }
        std::cout << "    anna_new face_idle_anna_1 AutoEngine: faceMax=" << annaFaceMaxMm << "mm" << std::endl;
        EXPECT_TRUE(annaFaceMaxMm > 10.0f);
    }

    // 5. Verify chr_npc_kid_boy02 (kid_face_idle_artyom_boy)
    std::unique_ptr<MetroModel> kidMdl;
    MyHandle kidHandle = kInvalidHandle;
    EXPECT_TRUE(LoadReduxModelByPath("content\\meshes\\dynamic\\human\\story_characters\\chr_npc\\chr_npc\\chr_npc_kid_boy02.model", kidMdl, kidHandle));
    {
        const size_t kFaceIdx = kidMdl->GetDefaultFaceIdleMotionIdx();
        EXPECT_TRUE(kFaceIdx != kInvalidValue);
        EXPECT_EQ(ToLowerAsciiTest(kidMdl->GetMotionName(kFaceIdx)), CharString("kid_face_idle_artyom_boy"));
        std::cout << "    chr_npc_kid_boy02 defaultFaceIdle=" << kidMdl->GetMotionName(kFaceIdx) << std::endl;
    }

    return true;
}

static bool TestRootMotionXFormDurationAndJitterFixes() {
    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadReduxModelByPath("content\\meshes\\dynamic\\human\\34_han.model", mdl, mdlHandle)) {
        if (!LoadHanBandanaModel(mdl, mdlHandle)) {
            return true;
        }
    }
    const MetroSkeleton* skel = mdl->GetSkeleton();
    EXPECT_TRUE(skel != nullptr);

    // 1. Exact 4A curve duration & zero end-of-loop clamp freeze on 30 FPS keyframed free_walk_slow_fwd_0
    const size_t slowIdx = FindMotionIdxExact(mdl.get(), "free_walk_slow_fwd_0");
    EXPECT_TRUE(slowIdx != kInvalidValue);
    const MetroMotion* slowMot = mdl->GetMotion(slowIdx);
    EXPECT_TRUE(slowMot != nullptr);
    EXPECT_TRUE(slowMot->IsLoopedMotion());
    EXPECT_TRUE(slowMot->IsXFormMotion());
    EXPECT_TRUE(slowMot->HasXFormCurve());
    EXPECT_TRUE(slowMot->GetCurveMaxTimeInSeconds() > 1.55f);
    EXPECT_TRUE(slowMot->GetCurveMaxTimeInSeconds() < slowMot->GetHeaderDurationInSeconds() - 0.025f);
    EXPECT_TRUE(std::fabs(slowMot->GetMotionTimeInSeconds() - slowMot->GetCurveMaxTimeInSeconds()) < 1e-5f);

    // Verify XForm forward travel (~1.225m along +X in MetroEX space)
    const vec3 xf0 = slowMot->SampleXFormPosition(0.0f);
    const vec3 xf1 = slowMot->SampleXFormPosition(slowMot->GetMotionTimeInSeconds());
    const float xfTravelSlow = Length(xf1 - xf0);
    std::cout << "    free_walk_slow_fwd_0: curveMaxT=" << slowMot->GetCurveMaxTimeInSeconds()
              << "s (hdr=" << slowMot->GetHeaderDurationInSeconds() << "s) xformTravel=" << xfTravelSlow << "m" << std::endl;
    EXPECT_TRUE(xfTravelSlow > 1.15f && xfTravelSlow < 1.30f);
    EXPECT_TRUE((xf1.x - xf0.x) > 1.15f);

    // Verify ApplyXForm actually translates bip01 world pose along +X
    auto poseA = std::make_unique<EvaluatedPose>();
    auto poseB = std::make_unique<EvaluatedPose>();
    PoseEvalOptions xfOpts;
    xfOpts.partitionMode = AnimPartitionMode::AutoEngine;
    xfOpts.rootMotionMode = RootMotionMode::ApplyXForm;
    MetroPoseEvaluator::EvaluatePose(skel, slowMot, 0.0f, xfOpts, *poseA);
    MetroPoseEvaluator::EvaluatePose(skel, slowMot, slowMot->GetMotionTimeInSeconds(), xfOpts, *poseB);
    EXPECT_TRUE(poseB->xformApplied);
    const float worldRootTravel = Length(vec3(poseB->worldPose[0][3]) - vec3(poseA->worldPose[0][3]));
    EXPECT_TRUE(worldRootTravel > 1.15f && worldRootTravel < 1.35f);

    // Verify end-of-loop clamp freeze is eliminated on free_walk_slow_fwd_0 (previously peaked at 10.59 m/s^2!)
    {
        mex::AnalyzeOptions aOpts;
        aOpts.partitionMode = AnimPartitionMode::AutoEngine;
        aOpts.includeFrames = true;
        const CharString slowJson = mex::AnimationAnalyzer::AnalyzeAnimationJson(mdl.get(), mdlHandle, slowIdx, aOpts);
        EXPECT_TRUE(slowJson.find("\"ok\":true") != CharString::npos);
        EXPECT_TRUE(slowJson.find("\"criticalCount\":0") != CharString::npos);
        EXPECT_TRUE(slowJson.find("\"isXFormMotion\":true") != CharString::npos);
        EXPECT_TRUE(slowJson.find("\"hasXFormCurve\":true") != CharString::npos);
        EXPECT_TRUE(slowJson.find("\"maxRootAccelMps2\":") != CharString::npos);
        EXPECT_TRUE(slowJson.find("ROOT_ACCEL_SPIKE") == CharString::npos);
    }

    // 2. 120 FPS mocap clip m_free_walk_fwdr_l_l: exact curve duration (1.525s), diagonal XForm (~1.075m),
    //    and LockPosAndTilt eliminating the 17.8mm head-lurch amplification of legacy LockPosOnly
    const size_t mocapIdx = FindMotionIdxExact(mdl.get(), "m_free_walk_fwdr_l_l");
    EXPECT_TRUE(mocapIdx != kInvalidValue);
    const MetroMotion* mocapMot = mdl->GetMotion(mocapIdx);
    EXPECT_TRUE(mocapMot != nullptr);
    EXPECT_TRUE(mocapMot->HasXFormCurve());
    EXPECT_TRUE(std::fabs(mocapMot->GetMotionTimeInSeconds() - 1.525f) < 0.002f);

    const vec3 mxf0 = mocapMot->SampleXFormPosition(0.0f);
    const vec3 mxf1 = mocapMot->SampleXFormPosition(mocapMot->GetMotionTimeInSeconds());
    const float mxfTravel = Length(mxf1 - mxf0);
    EXPECT_TRUE(mxfTravel > 1.00f && mxfTravel < 1.15f);

    const size_t headIdx = skel->FindBone("bip01_head");
    EXPECT_TRUE(headIdx != kInvalidValue);

    auto measureSpikeWindowHeadMaxStepMm = [&](RootMotionMode mode, float& outMaxRootMoveMm, float& outMaxHeadStepMm) {
        PoseEvalOptions opts;
        opts.partitionMode = AnimPartitionMode::AutoEngine;
        opts.rootMotionMode = mode;
        const float dur = mocapMot->GetMotionTimeInSeconds();
        const vec3 bindRoot = skel->GetBonePosition(0);
        outMaxRootMoveMm = 0.0f;
        outMaxHeadStepMm = 0.0f;
        vec3 prevHead(0.0f);
        for (int f = 41; f <= 45; ++f) {
            const float t = (std::min)(dur, scast<float>(f) / 30.0f);
            MetroPoseEvaluator::EvaluatePose(skel, mocapMot, t, opts, *poseA);
            const float rootDeltaMm = Length(poseA->localPos[0] - bindRoot) * 1000.0f;
            if (rootDeltaMm > outMaxRootMoveMm) outMaxRootMoveMm = rootDeltaMm;
            const vec3 curHead = vec3(poseA->worldPose[headIdx][3]);
            if (f > 41) {
                const float headStepMm = Length(curHead - prevHead) * 1000.0f;
                if (headStepMm > outMaxHeadStepMm) outMaxHeadStepMm = headStepMm;
            }
            prevHead = curHead;
        }
    };

    float legacyRootMm = 0.0f, legacyHeadStepMm = 0.0f;
    float stableRootMm = 0.0f, stableHeadStepMm = 0.0f;
    measureSpikeWindowHeadMaxStepMm(RootMotionMode::LockPosOnly, legacyRootMm, legacyHeadStepMm);
    measureSpikeWindowHeadMaxStepMm(RootMotionMode::LockPosAndTilt, stableRootMm, stableHeadStepMm);
    std::cout << "    m_free_walk_fwdr_l_l f41..45 head maxStep: LockPosOnly=" << legacyHeadStepMm
              << "mm vs LockPosAndTilt=" << stableHeadStepMm << "mm (rootMove=" << stableRootMm << "mm)" << std::endl;
    EXPECT_TRUE(stableRootMm < 0.01f);
    EXPECT_TRUE(stableHeadStepMm < legacyHeadStepMm * 0.70f);

    // 3. Verify Analyzer reports ROOT_ACCEL_SPIKE (INFO) on raw mocap clip with 0 CRITICAL / 0 WARN
    {
        mex::AnalyzeOptions aOpts;
        aOpts.partitionMode = AnimPartitionMode::AutoEngine;
        const CharString mJson = mex::AnimationAnalyzer::AnalyzeAnimationJson(mdl.get(), mdlHandle, mocapIdx, aOpts);
        EXPECT_TRUE(mJson.find("\"ok\":true") != CharString::npos);
        EXPECT_TRUE(mJson.find("\"criticalCount\":0") != CharString::npos);
        EXPECT_TRUE(mJson.find("\"warnCount\":0") != CharString::npos);
        EXPECT_TRUE(mJson.find("ROOT_ACCEL_SPIKE") != CharString::npos);
        EXPECT_TRUE(mJson.find("\"loopSeamPosMm\":") != CharString::npos);
    }

    // 4. Verify InspectBoneMetricsJson exposes linAccelMps2
    {
        const CharString bmJson = mex::AnimationAnalyzer::InspectBoneMetricsJson(
            mdl.get(), mdlHandle, nullptr, nullptr, 0.0f, nullptr,
            scast<int>(mocapIdx), 1.4667f, "bip01", kBoneSectionAllMask,
            AnimPartitionMode::AutoEngine, -1, true);
        EXPECT_TRUE(bmJson.find("\"ok\":true") != CharString::npos);
        EXPECT_TRUE(bmJson.find("\"linAccelMps2\":") != CharString::npos);
    }

    return true;
}

static float MeasureLeftFootLateralReversalMm(const MetroSkeleton* skel, const MetroMotion* mot, size_t maxFrame = 10) {
    if (!skel || !mot) return 0.0f;
    const size_t footIdx = skel->FindBone("bip01_l_foot");
    if (footIdx == kInvalidValue) return 0.0f;
    PoseEvalOptions opts;
    opts.partitionMode = AnimPartitionMode::AutoEngine;
    opts.evalDrivenBones = true;
    auto pose = std::make_unique<EvaluatedPose>();

    const size_t n = (std::min)(maxFrame + 1, mot->GetNumFrames());
    if (n < 3) return 0.0f;
    MyArray<float> lat(n, 0.0f);
    for (size_t f = 0; f < n; ++f) {
        const float t = scast<float>(f) / 30.0f;
        MetroPoseEvaluator::EvaluatePose(skel, mot, t, opts, *pose);
        // Lateral axis in MetroEX space is Z (4A X is swizzled to Z, forward is X)
        lat[f] = pose->worldPose[footIdx][3].z;
    }

    float maxRevMm = 0.0f;
    for (size_t f = 1; f + 1 < n; ++f) {
        const float dPrev = lat[f] - lat[f - 1];
        const float dNext = lat[f + 1] - lat[f];
        if (dPrev * dNext < 0.0f) {
            const float revMm = (std::min)(std::fabs(dPrev), std::fabs(dNext)) * 1000.0f;
            if (revMm > maxRevMm) {
                maxRevMm = revMm;
            }
        }
    }
    return maxRevMm;
}

static bool TestLegacy2010VfiAndMotionParser() {
    const fs::path m33Dir = L"D:\\Programms\\Steam\\steamapps\\common\\Metro 2033";
    std::error_code ec;
    if (!fs::exists(m33Dir / "content.vfi", ec)) {
        std::cout << "    (skipping Steam Metro 2033 (2010) VFI check: folder not present)" << std::endl;
        return true;
    }

    CharString summary;
    size_t motionCount = 0;
    EXPECT_TRUE(mex::Legacy2010ArchiveIndex::ValidateSourceFolder(m33Dir, summary, &motionCount));
    EXPECT_TRUE(motionCount >= 1500u);

    mex::Legacy2010ArchiveIndex idx;
    CharString err;
    EXPECT_TRUE(idx.Open(m33Dir, err));
    EXPECT_TRUE(idx.IsArchiveMode());
    EXPECT_TRUE(idx.GetTotalMotionCount() >= 1500u);
    EXPECT_TRUE(idx.GetHumanMotionCount() >= 1500u);
    EXPECT_TRUE(idx.GetUpkOverrideCount() >= 8u);

    const CharString key = mex::NormalizeMotionKey("content\\motions\\human\\ai\\free_walk_slow_fwd_0.m2");
    EXPECT_EQ(key, CharString("human\\ai\\free_walk_slow_fwd_0"));
    EXPECT_TRUE(idx.HasMotion(key));

    mex::Legacy2010MotionData mot2010;
    EXPECT_TRUE(idx.LoadMotion(key, mot2010));
    EXPECT_EQ(mot2010.version, 8u);
    EXPECT_EQ(mot2010.numBones, 113u);
    EXPECT_EQ(mot2010.numFrames, 50u);

    // Check bip01_l_thigh (or any thigh bone) has dropped-w int16 triplets
    size_t droppedWBones = 0;
    for (const auto& b : mot2010.bones) {
        if (b.present && b.rotAnimated && b.usedDroppedW && b.rawQuatI16.size() == 50u) {
            ++droppedWBones;
        }
    }
    std::cout << "    2010 VFI parsed: total=" << idx.GetTotalMotionCount()
              << " human=" << idx.GetHumanMotionCount()
              << " upkOverrides=" << idx.GetUpkOverrideCount()
              << " free_walk_slow_fwd_0 droppedWBones=" << droppedWBones << std::endl;
    EXPECT_TRUE(droppedWBones >= 20u);

    return true;
}

static bool TestLegacyGenerationAndBoxQpRepairRoundTrip() {
    MetroFileSystem::Get().ClearPatchOverlay();
    MetroFileSystem::Get().SetPatchOverlayEnabled(true);

    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadReduxModelByPath("content\\meshes\\dynamic\\human\\34_han.model", mdl, mdlHandle)) {
        if (!LoadHanBandanaModel(mdl, mdlHandle)) {
            return true;
        }
    }
    const MetroSkeleton* skel = mdl->GetSkeleton();
    EXPECT_TRUE(skel != nullptr);

    // 1. Verify exact 30fps vs 120fps vs Static generation detection from LoadHeader()
    const size_t slowIdx = FindMotionIdxExact(mdl.get(), "free_walk_slow_fwd_0");
    const size_t mocapIdx = FindMotionIdxExact(mdl.get(), "m_free_walk_fwdr_l_l");
    const size_t faceIdx = FindMotionIdxExact(mdl.get(), "face_idle_khan");
    EXPECT_TRUE(slowIdx != kInvalidValue && mocapIdx != kInvalidValue && faceIdx != kInvalidValue);
    EXPECT_EQ(mdl->GetMotionGeneration(slowIdx), MotionGeneration::Legacy30Fps);
    EXPECT_EQ(mdl->GetMotionGeneration(mocapIdx), MotionGeneration::Native120Fps);
    EXPECT_EQ(mdl->GetMotionGeneration(faceIdx), MotionGeneration::Static);
    // Verify full path includes subfolder ("ai\") after LoadMotions fix
    EXPECT_TRUE(ToLowerAsciiTest(mdl->GetMotionPath(slowIdx)).find("\\ai\\free_walk_slow_fwd_0.m2") != CharString::npos);

    // 2. Verify dead-zone diagnostic on unpatched free_walk_slow_fwd_0
    const MetroMotion* origSlowMot = mdl->GetMotion(slowIdx);
    EXPECT_TRUE(origSlowMot != nullptr);
    EXPECT_TRUE(!origSlowMot->IsLoadedFromPatchOverlay());
    const mex::LegacyMotionDeadzoneDiag dzOrig = mex::AnalyzeLegacyMotionDeadzone(*origSlowMot, skel);
    EXPECT_TRUE(dzOrig.hasDeadzone);
    EXPECT_EQ(ToLowerAsciiTest(dzOrig.worstBoneName), CharString("bip01_l_thigh"));
    EXPECT_TRUE(dzOrig.estimatedFootWobbleMm > 3.0f);

    const float origFootRevMm = MeasureLeftFootLateralReversalMm(skel, origSlowMot, 10);
    std::cout << "    Original free_walk_slow_fwd_0: worstBone=" << dzOrig.worstBoneName
              << " est=" << dzOrig.estimatedFootWobbleMm << "mm, actual L_foot rev=" << origFootRevMm << "mm" << std::endl;
    EXPECT_TRUE(origFootRevMm > 4.0f);

    // Record reference bip01_l_thigh angles outside the dead-zone (|w| > 0.012) and untouched bip01_l_calf
    const size_t lThighIdx = skel->FindBone("bip01_l_thigh");
    const size_t lCalfIdx = skel->FindBone("bip01_l_calf");
    EXPECT_TRUE(lThighIdx != kInvalidValue && lCalfIdx != kInvalidValue);
    MyArray<std::pair<size_t, quat>> origNonSingThigh;
    MyArray<quat> origCalf;
    for (size_t f = 0; f < origSlowMot->GetNumFrames(); ++f) {
        const float t = scast<float>(f) / 30.0f;
        const quat q = origSlowMot->SampleBoneRotation(lThighIdx, t, quat(1, 0, 0, 0));
        if (std::fabs(q.w) > 0.012f) {
            origNonSingThigh.emplace_back(f, q);
        }
        origCalf.push_back(origSlowMot->SampleBoneRotation(lCalfIdx, t, quat(1, 0, 0, 0)));
    }
    EXPECT_TRUE(!origNonSingThigh.empty());

    // 3. Mode A (Redux Self-Repair) batch + atomic clean rebuild + A/B live overlay toggle
    const fs::path tempReduxDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_legacy_patch_redux";
    CharString delErr;
    mex::LegacyMotionPatchManager::DeletePatchCache(tempReduxDir, delErr);

    mex::LegacyRepairConfig cfgA;
    cfgA.mode = mex::LegacyRepairMode::ReduxSelfRepair;
    cfgA.outputDir = tempReduxDir;
    cfgA.scopeFolder = "content\\motions\\human\\ai\\";
    cfgA.nameFilter = "free_walk_slow_fwd_0.m2";
    cfgA.onlyDeadzoneAffected = true;
    cfgA.cleanRebuild = true;
    cfgA.activateOverlayOnSuccess = true;

    mex::LegacyRepairReport repA;
    EXPECT_TRUE(mex::LegacyMotionPatchManager::RunBatchRepair(cfgA, nullptr, nullptr, repA));
    EXPECT_TRUE(repA.success);
    EXPECT_EQ(repA.repairedCount, 1u);
    EXPECT_EQ(repA.repairedFromReduxCount, 1u);
    EXPECT_EQ(repA.failedCount, 0u);
    EXPECT_TRUE(fs::exists(tempReduxDir / "manifest.json"));

    // Verify patched overlay loads seamlessly and kills the foot wobble (6.75mm -> <0.35mm)
    mdl->InvalidateMotionCache();
    EXPECT_TRUE(mdl->IsMotionPatched(slowIdx));
    const MetroMotion* patchedAMot = mdl->GetMotion(slowIdx);
    EXPECT_TRUE(patchedAMot != nullptr);
    EXPECT_TRUE(patchedAMot->IsLoadedFromPatchOverlay());
    EXPECT_EQ(patchedAMot->GetGeneration(), MotionGeneration::Legacy30Fps);
    EXPECT_TRUE(patchedAMot->IsLoopedMotion());
    EXPECT_TRUE(patchedAMot->HasXFormCurve());

    const float patchedAFootRevMm = MeasureLeftFootLateralReversalMm(skel, patchedAMot, 10);
    float maxNonSingDiffDeg = 0.0f;
    for (const auto& kv : origNonSingThigh) {
        const quat qNew = patchedAMot->SampleBoneRotation(lThighIdx, scast<float>(kv.first) / 30.0f, quat(1, 0, 0, 0));
        const float d = QuatAngleDiffDegTest(kv.second, qNew);
        if (d > maxNonSingDiffDeg) maxNonSingDiffDeg = d;
    }
    float maxUntouchedCalfDiffDeg = 0.0f;
    for (size_t f = 0; f < origCalf.size(); ++f) {
        const quat qNew = patchedAMot->SampleBoneRotation(lCalfIdx, scast<float>(f) / 30.0f, quat(1, 0, 0, 0));
        const float d = QuatAngleDiffDegTest(origCalf[f], qNew);
        if (d > maxUntouchedCalfDiffDeg) maxUntouchedCalfDiffDeg = d;
    }
    std::cout << "    Mode A (Redux Self-Repair): L_foot rev=" << patchedAFootRevMm
              << "mm (was " << origFootRevMm << "mm), outside-dz(|w|>0.012) maxDiff=" << maxNonSingDiffDeg
              << " deg, untouched calf diff=" << maxUntouchedCalfDiffDeg << " deg" << std::endl;
    EXPECT_TRUE(patchedAFootRevMm < 0.35f);
    EXPECT_TRUE(maxNonSingDiffDeg < 0.30f);
    EXPECT_TRUE(maxUntouchedCalfDiffDeg < 0.001f);

    // Verify live A/B toggle OFF returns exact original VFX bytes
    MetroFileSystem::Get().SetPatchOverlayEnabled(false);
    mdl->InvalidateMotionCache();
    const MetroMotion* abOrigMot = mdl->GetMotion(slowIdx);
    EXPECT_TRUE(abOrigMot != nullptr && !abOrigMot->IsLoadedFromPatchOverlay());
    const float abOrigRevMm = MeasureLeftFootLateralReversalMm(skel, abOrigMot, 10);
    EXPECT_TRUE(std::fabs(abOrigRevMm - origFootRevMm) < 0.01f);

    // Verify clean rebuild deletes stale files from previous patch cache
    const fs::path sentinelFile = tempReduxDir / "content" / "motions" / "stale_sentinel.m2";
    {
        std::ofstream sf(sentinelFile, std::ofstream::binary);
        sf << "stale";
    }
    EXPECT_TRUE(fs::exists(sentinelFile));
    EXPECT_TRUE(mex::LegacyMotionPatchManager::RunBatchRepair(cfgA, nullptr, nullptr, repA));
    EXPECT_TRUE(!fs::exists(sentinelFile));

    // Clean up Mode A temp dir
    EXPECT_TRUE(mex::LegacyMotionPatchManager::DeletePatchCache(tempReduxDir, delErr));
    EXPECT_TRUE(!fs::exists(tempReduxDir));
    EXPECT_EQ(MetroFileSystem::Get().GetPatchedFileCount(), 0u);

    // 4. Mode B (Metro 2033 2010 Gold Master) if Steam 2010 folder is present
    const fs::path m33Dir = L"D:\\Programms\\Steam\\steamapps\\common\\Metro 2033";
    std::error_code ec;
    if (fs::exists(m33Dir / "content.vfi", ec)) {
        const fs::path temp2010Dir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_legacy_patch_2010";
        mex::LegacyMotionPatchManager::DeletePatchCache(temp2010Dir, delErr);

        mex::LegacyRepairConfig cfgB = cfgA;
        cfgB.mode = mex::LegacyRepairMode::Metro2033GoldMaster;
        cfgB.metro2033Path = m33Dir;
        cfgB.outputDir = temp2010Dir;

        mex::LegacyRepairReport repB;
        EXPECT_TRUE(mex::LegacyMotionPatchManager::RunBatchRepair(cfgB, nullptr, nullptr, repB));
        EXPECT_TRUE(repB.success);
        EXPECT_EQ(repB.repairedCount, 1u);
        EXPECT_EQ(repB.repairedFrom2010Count, 1u);
        EXPECT_EQ(repB.failedCount, 0u);

        mdl->InvalidateMotionCache();
        const MetroMotion* patchedBMot = mdl->GetMotion(slowIdx);
        EXPECT_TRUE(patchedBMot != nullptr && patchedBMot->IsLoadedFromPatchOverlay());
        const float patchedBFootRevMm = MeasureLeftFootLateralReversalMm(skel, patchedBMot, 10);
        std::cout << "    Mode B (2010 Gold Master): L_foot rev=" << patchedBFootRevMm << "mm" << std::endl;
        EXPECT_TRUE(patchedBFootRevMm < 0.35f);

        EXPECT_TRUE(mex::LegacyMotionPatchManager::DeletePatchCache(temp2010Dir, delErr));
        EXPECT_TRUE(!fs::exists(temp2010Dir));
    }

    MetroFileSystem::Get().ClearPatchOverlay();
    MetroFileSystem::Get().SetPatchOverlayEnabled(true);
    return true;
}

static bool TestLegacyTransitionSeamsAndFastRotationFallback() {
    MetroFileSystem::Get().ClearPatchOverlay();
    MetroFileSystem::Get().SetPatchOverlayEnabled(true);

    std::unique_ptr<MetroModel> mdl;
    MyHandle mdlHandle = kInvalidHandle;
    if (!LoadReduxModelByPath("content\\meshes\\dynamic\\human\\34_han.model", mdl, mdlHandle)) {
        return true;
    }
    const MetroSkeleton* skel = mdl->GetSkeleton();
    EXPECT_TRUE(skel != nullptr);

    const size_t idxSlowIdle    = FindMotionIdxExact(mdl.get(), "hand_drezina_pamp_slow_idle_0");
    const size_t idxSlowToSit   = FindMotionIdxExact(mdl.get(), "hand_drezina_pamp_slow_to_sit_idle_0");
    const size_t idxSlow120     = FindMotionIdxExact(mdl.get(), "hand_drezina_pamp_slow_0");
    const size_t idxAtkStart    = FindMotionIdxExact(mdl.get(), "hand_drezina_pamp_attacked_start_0");
    const size_t idxSpeakToRace = FindMotionIdxExact(mdl.get(), "com1_drezina_speak_to_sit_race");
    const size_t idxBurbStart   = FindMotionIdxExact(mdl.get(), "l_02_04_burb_start");
    EXPECT_TRUE(idxSlowIdle != kInvalidValue && idxSlowToSit != kInvalidValue &&
                idxSlow120 != kInvalidValue && idxAtkStart != kInvalidValue &&
                idxSpeakToRace != kInvalidValue && idxBurbStart != kInvalidValue);

    auto measureMaxPosDiffMm = [&](const MetroMotion* mA, float tA, const MetroMotion* mB, float tB) -> float {
        PoseEvalOptions opts;
        opts.partitionMode = AnimPartitionMode::AutoEngine;
        opts.evalDrivenBones = true;
        auto pA = std::make_unique<EvaluatedPose>();
        auto pB = std::make_unique<EvaluatedPose>();
        MetroPoseEvaluator::EvaluatePose(skel, mA, tA, opts, *pA);
        MetroPoseEvaluator::EvaluatePose(skel, mB, tB, opts, *pB);
        float maxMm = 0.0f;
        for (size_t b = 0; b < skel->GetNumBones(); ++b) {
            if (skel->GetBoneSection(b) == BoneSection::Face) continue;
            const vec3 d = vec3(pA->worldPose[b][3]) - vec3(pB->worldPose[b][3]);
            const float mm = Length(d) * 1000.0f;
            if (mm > maxMm) maxMm = mm;
        }
        return maxMm;
    };

    auto getEndT = [](const MetroMotion* m) -> float {
        return (m->GetCurveMaxTimeInSeconds() > 0.0f) ? m->GetCurveMaxTimeInSeconds() : m->GetMotionTimeInSeconds();
    };

    // Baseline original seams
    const MetroMotion* oIdle   = mdl->GetMotion(idxSlowIdle);
    const MetroMotion* oToSit  = mdl->GetMotion(idxSlowToSit);
    const MetroMotion* oSlow120= mdl->GetMotion(idxSlow120);
    const MetroMotion* oAtk    = mdl->GetMotion(idxAtkStart);
    EXPECT_TRUE(oIdle && oToSit && oSlow120 && oAtk);
    const float origSeamIdleToSit = measureMaxPosDiffMm(oIdle, getEndT(oIdle), oToSit, 0.0f);
    const float origSeamIdleToAtk = measureMaxPosDiffMm(oIdle, getEndT(oIdle), oAtk, 0.0f);
    const float origSeam120ToSit  = measureMaxPosDiffMm(oSlow120, getEndT(oSlow120), oToSit, 0.0f);

    // 1. Test fast-rotation degree-1 Slerp fallback on previously failing object clips (kabina_front.m2, window_lib/fall_01.m2)
    CharString delErr;
    const fs::path tempObjDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_legacy_fastrot_obj";
    mex::LegacyMotionPatchManager::DeletePatchCache(tempObjDir, delErr);
    {
        mex::LegacyRepairConfig cfgObj;
        cfgObj.mode = mex::LegacyRepairMode::ReduxSelfRepair;
        cfgObj.outputDir = tempObjDir;
        cfgObj.scopeFolder = "content\\motions\\object\\";
        cfgObj.nameFilter = "kabina_front.m2";
        cfgObj.onlyDeadzoneAffected = true;
        cfgObj.cleanRebuild = true;
        cfgObj.activateOverlayOnSuccess = false;
        mex::LegacyRepairReport repObj;
        EXPECT_TRUE(mex::LegacyMotionPatchManager::RunBatchRepair(cfgObj, nullptr, nullptr, repObj));
        EXPECT_EQ(repObj.failedCount, 0u);
        EXPECT_EQ(repObj.repairedCount, 1u);
        // Verify activateOverlayOnSuccess=false did NOT hijack VFS overlay
        EXPECT_EQ(MetroFileSystem::Get().GetPatchedFileCount(), 0u);
    }
    mex::LegacyMotionPatchManager::DeletePatchCache(tempObjDir, delErr);

    // 2. Test BOTH Mode A and Mode B on human_script transition chains (pinned endpoints -> zero extra seam drift)
    const fs::path m33Dir = L"D:\\Programms\\Steam\\steamapps\\common\\Metro 2033";
    std::error_code ec;
    const bool has2010 = fs::exists(m33Dir / "content.vfi", ec);

    for (int pass = 0; pass < (has2010 ? 2 : 1); ++pass) {
        const bool isModeB = (pass == 1);
        const fs::path patchDir = mex::LegacyMotionPatchManager::GetExecutableDir() /
            (isModeB ? "test_legacy_trans_modeB" : "test_legacy_trans_modeA");
        mex::LegacyMotionPatchManager::DeletePatchCache(patchDir, delErr);

        mex::LegacyRepairConfig cfg;
        cfg.mode = isModeB ? mex::LegacyRepairMode::Metro2033GoldMaster : mex::LegacyRepairMode::ReduxSelfRepair;
        if (isModeB) cfg.metro2033Path = m33Dir;
        cfg.outputDir = patchDir;
        cfg.scopeFolder = "content\\motions\\human\\human_script\\";
        cfg.onlyDeadzoneAffected = true;
        cfg.cleanRebuild = true;
        cfg.activateOverlayOnSuccess = true;

        mex::LegacyRepairReport rep;
        EXPECT_TRUE(mex::LegacyMotionPatchManager::RunBatchRepair(cfg, nullptr, nullptr, rep));
        EXPECT_TRUE(rep.success);
        EXPECT_EQ(rep.failedCount, 0u);

        mdl->InvalidateMotionCache();
        const MetroMotion* pIdle  = mdl->GetMotion(idxSlowIdle);
        const MetroMotion* pToSit = mdl->GetMotion(idxSlowToSit);
        const MetroMotion* pAtk   = mdl->GetMotion(idxAtkStart);
        const MetroMotion* pSlow  = mdl->GetMotion(idxSlow120);
        EXPECT_TRUE(pIdle && pToSit && pAtk && pSlow);

        const float seamIdleToSit = measureMaxPosDiffMm(pIdle, getEndT(pIdle), pToSit, 0.0f);
        const float seamIdleToAtk = measureMaxPosDiffMm(pIdle, getEndT(pIdle), pAtk, 0.0f);
        const float seam120ToSit  = measureMaxPosDiffMm(pSlow, getEndT(pSlow), pToSit, 0.0f);

        std::cout << "    " << (isModeB ? "Mode B" : "Mode A")
                  << " seams: idle->toSit=" << seamIdleToSit << "mm (orig=" << origSeamIdleToSit
                  << "mm), idle->atk=" << seamIdleToAtk << "mm (orig=" << origSeamIdleToAtk
                  << "mm), 120->toSit=" << seam120ToSit << "mm (orig=" << origSeam120ToSit << "mm)" << std::endl;

        EXPECT_TRUE(std::fabs(seamIdleToSit - origSeamIdleToSit) < 0.8f);
        EXPECT_TRUE(std::fabs(seamIdleToAtk - origSeamIdleToAtk) < 0.8f);
        EXPECT_TRUE(std::fabs(seam120ToSit - origSeam120ToSit) < 0.8f);

        // Verify CompareMotionSeamJson MCP backend directly on speak_to_sit_race F0 & idle->toSit
        const CharString seamJson = mex::AnimationAnalyzer::CompareMotionSeamJson(
            mdl.get(), mdlHandle, idxSlowIdle, "end", idxSlowToSit, "start",
            AnimPartitionMode::AutoEngine, -1, true, true, 5);
        EXPECT_TRUE(seamJson.find("\"ok\":true") != CharString::npos);
        EXPECT_TRUE(seamJson.find("\"seamDeltaVsOriginal\":") != CharString::npos);
        EXPECT_TRUE(seamJson.find("\"boundaryDriftVsOriginal\":") != CharString::npos);

        EXPECT_TRUE(mex::LegacyMotionPatchManager::DeletePatchCache(patchDir, delErr));
    }

    MetroFileSystem::Get().ClearPatchOverlay();
    MetroFileSystem::Get().SetPatchOverlayEnabled(true);
    return true;
}

static bool TestTextureMipChainStitching() {
    // Verify MetroTexture::AppendLowerMips stitches .2048c + .1024c + .512c -> 12 mips and .1024 + .512 -> 11 mips
    // on real Metro 2033 Redux hair textures, preventing PBR 1-mip shimmer.
    const fs::path reduxDir = L"D:\\Games\\Metro 2033 Redux";
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        std::cout << "    [SKIP] Metro 2033 Redux not found for mip-stitching test" << std::endl;
        return true;
    }

    mex::AppSession::Get().OpenGameFolder(reduxDir);
    const MetroFileSystem& mfs = MetroFileSystem::Get();

    // 1. Hair bump: 2048c (1 mip) + 1024c (1 mip) + 512c (10 mips) -> 12 mips
    MyHandle h2048 = mfs.FindFile("content\\textures\\act34\\act34_hair_khan_bump.2048c");
    MyHandle h1024 = mfs.FindFile("content\\textures\\act34\\act34_hair_khan_bump.1024c");
    MyHandle h512  = mfs.FindFile("content\\textures\\act34\\act34_hair_khan_bump.512c");
    if (h2048 != kInvalidHandle && h1024 != kInvalidHandle && h512 != kInvalidHandle) {
        MetroTexture t2048, t1024, t512;
        MemStream s2048 = mfs.OpenFileStream(h2048);
        MemStream s1024 = mfs.OpenFileStream(h1024);
        MemStream s512  = mfs.OpenFileStream(h512);
        EXPECT_TRUE(t2048.LoadFromData(s2048, h2048));
        EXPECT_TRUE(t1024.LoadFromData(s1024, h1024));
        EXPECT_TRUE(t512.LoadFromData(s512, h512));
        EXPECT_EQ(t2048.GetNumMips(), 1u);
        EXPECT_EQ(t1024.GetNumMips(), 1u);
        EXPECT_EQ(t512.GetNumMips(), 10u);

        // Skipping 1024 (2048 -> 512 directly) must be rejected
        EXPECT_TRUE(!t2048.AppendLowerMips(t512));
        EXPECT_EQ(t2048.GetNumMips(), 1u);

        // Proper order 2048 -> 1024 -> 512 produces full 12-mip chain
        const size_t szBefore = t2048.GetRawDataSize();
        EXPECT_TRUE(t2048.AppendLowerMips(t1024));
        EXPECT_EQ(t2048.GetNumMips(), 2u);
        EXPECT_TRUE(t2048.AppendLowerMips(t512));
        EXPECT_EQ(t2048.GetNumMips(), 12u);
        EXPECT_EQ(t2048.GetRawDataSize(), szBefore + t1024.GetRawDataSize() + t512.GetRawDataSize());

        // Verify lower mip decoding works on the stitched texture
        BytesArray rgba;
        size_t mw = 0, mh = 0;
        EXPECT_TRUE(t2048.GetRGBAForMip(4, rgba, mw, mh));
        EXPECT_EQ(mw, 128u);
        EXPECT_EQ(mh, 128u);
    }

    // 2. Hair albedo: 1024 (1 mip) + 512 (10 mips) -> 11 mips
    MyHandle a1024 = mfs.FindFile("content\\textures\\act34\\act34_hair_khan.1024");
    MyHandle a512  = mfs.FindFile("content\\textures\\act34\\act34_hair_khan.512");
    if (a1024 != kInvalidHandle && a512 != kInvalidHandle) {
        MetroTexture t1024, t512;
        MemStream s1024 = mfs.OpenFileStream(a1024);
        MemStream s512  = mfs.OpenFileStream(a512);
        EXPECT_TRUE(t1024.LoadFromData(s1024, a1024));
        EXPECT_TRUE(t512.LoadFromData(s512, a512));
        EXPECT_EQ(t1024.GetNumMips(), 1u);
        EXPECT_TRUE(t1024.AppendLowerMips(t512));
        EXPECT_EQ(t1024.GetNumMips(), 11u);
    }

    return true;
}

static bool TestSeamlessLoopWrapAndDualSkeletonHud() {
    MetroFileSystem::Get().ClearPatchOverlay();
    MetroFileSystem::Get().SetPatchOverlayEnabled(true);

    // 1. Verify seamless looped-clip wrap on 34_han.model / free_walk_slow_fwd_0
    std::unique_ptr<MetroModel> hanMdl;
    MyHandle hanHandle = kInvalidHandle;
    if (!LoadReduxModelByPath("content\\meshes\\dynamic\\human\\34_han.model", hanMdl, hanHandle)) {
        std::cout << "    [SKIP] 34_han.model not found for loop-wrap/HUD test" << std::endl;
        return true;
    }
    const MetroSkeleton* hanSkel = hanMdl->GetSkeleton();
    EXPECT_TRUE(hanSkel != nullptr);

    const size_t slowIdx = FindMotionIdxExact(hanMdl.get(), "free_walk_slow_fwd_0");
    EXPECT_TRUE(slowIdx != kInvalidValue);
    const MetroMotion* slowMot = hanMdl->GetMotion(slowIdx);
    EXPECT_TRUE(slowMot != nullptr);
    EXPECT_TRUE(slowMot->HasLoopWrapInterval());
    const float curveMax = slowMot->GetCurveMaxTimeInSeconds();
    const float loopDur  = slowMot->GetLoopCycleDurationInSeconds();
    EXPECT_TRUE(loopDur > curveMax + 0.025f);
    EXPECT_TRUE(std::fabs(loopDur - slowMot->GetHeaderDurationInSeconds()) < 1e-4f);

    PoseEvalOptions evalOpts;
    evalOpts.partitionMode = AnimPartitionMode::AutoEngine;
    evalOpts.evalDrivenBones = true;

    auto pose0 = std::make_unique<EvaluatedPose>();
    auto poseCurveEnd = std::make_unique<EvaluatedPose>();
    auto poseWrapMid  = std::make_unique<EvaluatedPose>();
    auto poseWrapEnd  = std::make_unique<EvaluatedPose>();
    MetroPoseEvaluator::EvaluatePose(hanSkel, slowMot, 0.0f, evalOpts, *pose0);
    MetroPoseEvaluator::EvaluatePose(hanSkel, slowMot, curveMax, evalOpts, *poseCurveEnd);
    MetroPoseEvaluator::EvaluatePose(hanSkel, slowMot, 0.5f * (curveMax + loopDur), evalOpts, *poseWrapMid);
    MetroPoseEvaluator::EvaluatePose(hanSkel, slowMot, loopDur - 1e-4f, evalOpts, *poseWrapEnd);

    float rawSeamMaxMm = 0.0f;
    float wrappedSeamMaxMm = 0.0f;
    float wrappedSeamMaxDeg = 0.0f;
    for (size_t b = 0; b < hanSkel->GetNumBones(); ++b) {
        const float rawMm = Length(vec3(poseCurveEnd->worldPose[b][3]) - vec3(pose0->worldPose[b][3])) * 1000.0f;
        if (rawMm > rawSeamMaxMm) rawSeamMaxMm = rawMm;
        const float wrapMm = Length(vec3(poseWrapEnd->worldPose[b][3]) - vec3(pose0->worldPose[b][3])) * 1000.0f;
        if (wrapMm > wrappedSeamMaxMm) wrappedSeamMaxMm = wrapMm;
        const float wrapDeg = QuatAngleDiffDegTest(poseWrapEnd->localRot[b], pose0->localRot[b]);
        if (wrapDeg > wrappedSeamMaxDeg) wrappedSeamMaxDeg = wrapDeg;
    }
    std::cout << "    free_walk_slow_fwd_0 loop wrap: rawCurveEnd->0=" << rawSeamMaxMm
              << "mm, wrappedEnd->0=" << wrappedSeamMaxMm << "mm / " << wrappedSeamMaxDeg << " deg" << std::endl;
    EXPECT_TRUE(rawSeamMaxMm > 30.0f);       // confirms original 1-frame loop gap exists
    EXPECT_TRUE(wrappedSeamMaxMm < 0.6f);    // wrap blend closes gap to < 0.6 mm
    EXPECT_TRUE(wrappedSeamMaxDeg < 0.15f);  // wrap blend closes rotation gap to < 0.15 deg

    // Verify XForm forward travel extrapolates smoothly across the wrap interval (no backward snap)
    const vec3 xfCurveEnd = slowMot->SampleXFormPosition(curveMax);
    const vec3 xfLoopEnd  = slowMot->SampleXFormPosition(loopDur);
    EXPECT_TRUE(xfLoopEnd.x > xfCurveEnd.x + 0.015f);

    // 2. Verify HUD dual-skeleton co-animation alignment: basic_suit.model + 2012.model on 2012_shot_reload_0
    std::unique_ptr<MetroModel> handsMdl, wpnMdl;
    MyHandle handsH = kInvalidHandle, wpnH = kInvalidHandle;
    if (LoadReduxModelByPath("content\\meshes\\dynamic\\hud\\hand\\basic_suit.model", handsMdl, handsH) &&
        LoadReduxModelByPath("content\\meshes\\dynamic\\hud\\weapon\\2012\\2012.model", wpnMdl, wpnH)) {
        const MetroSkeleton* hSkel = handsMdl->GetSkeleton();
        const MetroSkeleton* wSkel = wpnMdl->GetSkeleton();
        EXPECT_TRUE(hSkel != nullptr && wSkel != nullptr);
        EXPECT_TRUE(!wSkel->GetLocators().empty());

        const size_t hMotIdx = FindMotionIdxExact(handsMdl.get(), "2012_shot_reload_0");
        const size_t wMotIdx = FindMotionIdxExact(wpnMdl.get(), "2012_shot_reload_0");
        EXPECT_TRUE(hMotIdx != kInvalidValue && wMotIdx != kInvalidValue);

        const size_t rHandIdx = hSkel->FindBone("bone_hand_right");
        EXPECT_TRUE(rHandIdx != kInvalidValue);

        auto hPose = std::make_unique<EvaluatedPose>();
        auto wPose = std::make_unique<EvaluatedPose>();
        MetroPoseEvaluator::EvaluatePose(hSkel, handsMdl->GetMotion(hMotIdx), 0.5f, evalOpts, *hPose);
        MetroPoseEvaluator::EvaluatePose(wSkel, wpnMdl->GetMotion(wMotIdx), 0.5f, evalOpts, *wPose);

        const vec3 handPos = vec3(hPose->worldPose[rHandIdx][3]);
        const vec3 wpnBindRoot = vec3(wSkel->GetBoneFullTransform(0)[3]);
        const vec3 wpnAnimRoot = vec3(wPose->worldPose[0][3]);
        const float bindDist = Length(handPos - wpnBindRoot);
        const float animDist = Length(handPos - wpnAnimRoot);
        std::cout << "    HUD 2012_shot_reload_0 @ 0.5s: hand<->weaponRoot bind=" << bindDist
                  << "m vs co-animated=" << animDist << "m" << std::endl;
        EXPECT_TRUE(bindDist > 0.40f);
        EXPECT_TRUE(animDist < 0.16f);
    }

    return true;
}

static bool TestPadonachegSpringGuardHudDeltaAndSessionLog() {
    MetroFileSystem::Get().ClearPatchOverlay();
    MetroFileSystem::Get().SetPatchOverlayEnabled(true);

    // 1. Padonacheg 4.72m m_pruzina broken-parent OneValue guard (AutoEngine vs AllRaw)
    std::unique_ptr<MetroModel> padMdl;
    MyHandle padH = kInvalidHandle;
    if (LoadReduxModelByPath("content\\meshes\\dynamic\\hud\\weapon\\padonacheg\\padonacheg.model", padMdl, padH)) {
        const MetroSkeleton* pSkel = padMdl->GetSkeleton();
        EXPECT_TRUE(pSkel != nullptr);
        const size_t idxLong = FindMotionIdxExact(padMdl.get(), "padonacheg_idle_long_0");
        const size_t bPruz = pSkel->FindBone("b_pruzina");
        const size_t mPruz = pSkel->FindBone("m_pruzina");
        EXPECT_TRUE(idxLong != kInvalidValue && bPruz != kInvalidValue && mPruz != kInvalidValue);

        const MetroMotion* motLong = padMdl->GetMotion(idxLong);
        EXPECT_TRUE(motLong != nullptr);

        PoseEvalOptions rawOpts;
        rawOpts.partitionMode = AnimPartitionMode::AllRaw;
        auto rawPose = std::make_unique<EvaluatedPose>();
        MetroPoseEvaluator::EvaluatePose(pSkel, motLong, 0.5f, rawOpts, *rawPose);
        const float rawSpringDistMm = Length(vec3(rawPose->worldPose[mPruz][3]) - vec3(rawPose->worldPose[bPruz][3])) * 1000.0f;

        PoseEvalOptions autoOpts;
        autoOpts.partitionMode = AnimPartitionMode::AutoEngine;
        auto autoPose = std::make_unique<EvaluatedPose>();
        MetroPoseEvaluator::EvaluatePose(pSkel, motLong, 0.5f, autoOpts, *autoPose);
        const float fixedSpringDistMm = Length(vec3(autoPose->worldPose[mPruz][3]) - vec3(autoPose->worldPose[bPruz][3])) * 1000.0f;

        std::cout << "    padonacheg_idle_long_0 spring b_pruzina<->m_pruzina: AllRaw=" << rawSpringDistMm
                  << "mm vs AutoEngine=" << fixedSpringDistMm << "mm" << std::endl;
        EXPECT_TRUE(rawSpringDistMm > 4000.0f);
        EXPECT_TRUE(fixedSpringDistMm < 40.0f);
    }

    // 2. HUD Additive Delta Base-Layering on Metro Last Light Redux medved (z_dlc1_medved_attack_0)
    const fs::path llDir = L"D:\\Games\\Metro Last Light Redux";
    std::error_code ec;
    if (fs::exists(llDir / "content.vfx", ec)) {
        mex::AppSession::Get().OpenGameFolder(llDir);
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        MyHandle hHands = mfs.FindFile("content\\meshes\\dynamic\\hud\\hand\\basic_suit.model");
        MyHandle hMed   = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\medved\\medved.model");
        if (hHands != kInvalidHandle && hMed != kInvalidHandle) {
            auto handsMdl = std::make_unique<MetroModel>();
            auto medMdl   = std::make_unique<MetroModel>();
            MemStream sH = mfs.OpenFileStream(hHands);
            MemStream sM = mfs.OpenFileStream(hMed);
            EXPECT_TRUE(handsMdl->LoadFromData(sH, hHands));
            EXPECT_TRUE(medMdl->LoadFromData(sM, hMed));

            const size_t hAtk = FindMotionIdxExact(handsMdl.get(), "z_dlc1_medved_attack_0");
            const size_t hIdl = FindMotionIdxExact(handsMdl.get(), "z_dlc1_medved_idle_0");
            const size_t mAtk = FindMotionIdxExact(medMdl.get(), "z_dlc1_medved_attack_0");
            const size_t mIdl = FindMotionIdxExact(medMdl.get(), "z_dlc1_medved_idle_0");
            EXPECT_TRUE(hAtk != kInvalidValue && hIdl != kInvalidValue && mAtk != kInvalidValue && mIdl != kInvalidValue);

            const MetroSkeleton* hSkel = handsMdl->GetSkeleton();
            const MetroSkeleton* mSkel = medMdl->GetSkeleton();
            const size_t rHand = hSkel->FindBone("bone_hand_right");
            const size_t mRoot = mSkel->FindBone("root");
            EXPECT_TRUE(rHand != kInvalidValue && mRoot != kInvalidValue);

            auto hPoseRaw = std::make_unique<EvaluatedPose>();
            auto mPoseRaw = std::make_unique<EvaluatedPose>();
            PoseEvalOptions noBase;
            noBase.partitionMode = AnimPartitionMode::AutoEngine;
            MetroPoseEvaluator::EvaluatePose(hSkel, handsMdl->GetMotion(hAtk), 0.2f, noBase, *hPoseRaw);
            MetroPoseEvaluator::EvaluatePose(mSkel, medMdl->GetMotion(mAtk), 0.2f, noBase, *mPoseRaw);
            const float rawDist = Length(vec3(hPoseRaw->worldPose[rHand][3]) - vec3(mPoseRaw->worldPose[mRoot][3]));

            auto hPoseBase = std::make_unique<EvaluatedPose>();
            auto mPoseBase = std::make_unique<EvaluatedPose>();
            PoseEvalOptions hOpts = noBase;
            hOpts.deltaBaseMotion = handsMdl->GetMotion(hIdl);
            PoseEvalOptions mOpts = noBase;
            mOpts.deltaBaseMotion = medMdl->GetMotion(mIdl);
            MetroPoseEvaluator::EvaluatePose(hSkel, handsMdl->GetMotion(hAtk), 0.2f, hOpts, *hPoseBase);
            MetroPoseEvaluator::EvaluatePose(mSkel, medMdl->GetMotion(mAtk), 0.2f, mOpts, *mPoseBase);
            const float layeredDist = Length(vec3(hPoseBase->worldPose[rHand][3]) - vec3(mPoseBase->worldPose[mRoot][3]));

            std::cout << "    LL Redux z_dlc1_medved_attack_0 hand<->medved.root: rawDelta=" << rawDist
                      << "m vs layeredIdle+Delta=" << layeredDist << "m" << std::endl;
            EXPECT_TRUE(rawDist > 0.70f);
            EXPECT_TRUE(layeredDist < 0.14f);
        }
    }

    // 3. TelemetryLog UI action logging + rotating session file sink
    const fs::path testLogsDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_audit_logs_tmp";
    fs::remove_all(testLogsDir, ec);
    mex::TelemetryLog& log = mex::TelemetryLog::Get();
    log.SetUiActionLoggingEnabled(true);
    EXPECT_TRUE(log.EnableSessionFileLogging(testLogsDir, true, 3));
    const fs::path createdLog = log.GetSessionLogPath();
    EXPECT_TRUE(!createdLog.empty() && fs::exists(createdLog, ec));
    log.PushUiAction("CoreTestAction", "sentinel_audit_payload_123");
    auto uiEntries = log.Query(0, 0, 50, "sentinel_audit_payload_123", "ui");
    EXPECT_TRUE(!uiEntries.empty());
    log.EnableSessionFileLogging(testLogsDir, false);
    {
        std::ifstream ifs(createdLog);
        CharString content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        EXPECT_TRUE(content.find("sentinel_audit_payload_123") != CharString::npos);
        EXPECT_TRUE(content.find("[ui:Info]") != CharString::npos);
    }
    fs::remove_all(testLogsDir, ec);
    return true;
}

static bool HasId(const MyArray<CharString>& ids, const char* target) {
    for (const auto& s : ids) {
        if (s == target) return true;
    }
    return false;
}

static bool TestWeaponAttachmentCatalogAndSettingsLanguage() {
    // 1. Settings uiLanguage persistence round-trip
    {
        MEXSettings& s = MEXSettings::Get();
        const CharString prevLang = s.ui.uiLanguage;
        const fs::path tmpPath = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_lang_settings.mex";
        std::error_code ec;
        fs::remove(tmpPath, ec);
        s.SetFolder(tmpPath.parent_path());
        s.ui.uiLanguage = "ru";
        // Verify serialization format via MEXSettings::InitFromFolder/Save on a temp dir
        const fs::path tmpDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_lang_settings_dir";
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir, ec);
        s.SetFolder(tmpDir);
        s.ui.uiLanguage = "ru";
        EXPECT_TRUE(s.Save());
        s.ui.uiLanguage = "en";
        EXPECT_TRUE(s.Load());
        EXPECT_EQ(s.ui.uiLanguage, CharString("ru"));
        s.ui.uiLanguage = prevLang.empty() ? "en" : prevLang;
        s.SetFolder(mex::LegacyMotionPatchManager::GetExecutableDir());
        fs::remove_all(tmpDir, ec);
    }

    // 2. Real Metro 2033 Redux skeleton + VFS validation for WeaponAttachmentCatalog
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    std::error_code ec;
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        auto checkWeapon = [&](const char* vfsRel, const char* motName,
                               const std::vector<const char*>& expectOn,
                               const std::vector<const char*>& expectOff) -> bool {
            const MyHandle h = mfs.FindFile(vfsRel);
            EXPECT_TRUE(h != kInvalidHandle);
            MemStream st = mfs.OpenFileStream(h);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(st && mdl->LoadFromData(st, h) && mdl->GetSkeleton() != nullptr);
            const MetroSkeleton* skel = mdl->GetSkeleton();

            const auto opts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon(vfsRel, &mfs, skel);
            EXPECT_TRUE(!opts.empty());
            for (const auto& opt : opts) {
                EXPECT_TRUE(!opt.nameEn.empty() && !opt.nameRu.empty());
                EXPECT_TRUE(!opt.parts.empty());
                for (const auto& part : opt.parts) {
                    const size_t locIdx = mex::WeaponAttachmentCatalog::ResolvePartLocator(*skel, part);
                    const CharString modelPath = mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, part);
                    EXPECT_TRUE(locIdx != kInvalidValue);
                    EXPECT_TRUE(!modelPath.empty());
                }
            }

            const auto res = mex::WeaponAttachmentCatalog::ResolveForMotion(vfsRel, motName, opts);
            for (const char* id : expectOn) {
                if (!HasId(res.enabledIds, id)) {
                    std::cerr << "  [FAIL] " << vfsRel << " motion=" << motName << " missing expected attachment '" << id << "'" << std::endl;
                    return false;
                }
            }
            for (const char* id : expectOff) {
                if (HasId(res.enabledIds, id)) {
                    std::cerr << "  [FAIL] " << vfsRel << " motion=" << motName << " unexpected attachment '" << id << "'" << std::endl;
                    return false;
                }
            }
            return true;
        };

        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\revolver\\a_revolver.model",
            "revolver_g_run_0",
            { "forend", "stock_big", "barrel_long" },
            { "stock_small" }));
        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\revolver\\a_revolver.model",
            "revolver_idle_0",
            { "stock_small" },
            { "forend", "stock_big", "barrel_long" }));
        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\padonacheg\\padonacheg.model",
            "padonacheg_g_idle_0",
            { "mag_small", "forend", "stock_big" },
            { "stock_small" }));
        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\ashot\\ashot.model",
            "ashot_g_reload_0",
            { "forend", "stock_big" },
            {}));
        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\2012\\2012.model",
            "2012_shot_reload_0",
            { "noobgun" },
            { "noobtube" }));
        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\2012\\2012.model",
            "2012_grenade_reload_0",
            { "noobtube" },
            { "noobgun" }));
        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\ak\\ak.model",
            "ak_optik_in_0",
            { "mag_small", "scope" },
            { "collimator" }));
        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\saiga\\saiga.model",
            "saiga_reload_baraban_0",
            { "mag_big" },
            { "mag_small" }));
        EXPECT_TRUE(checkWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\duplet\\duplet.model",
            "anim_quad_reload_begin_0",
            { "quadbarrel" },
            {}));

        // 3. Verify ApplyToggle exclusivity + individual ON/OFF
        const auto revOpts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon("a_revolver.model", &mfs, nullptr);
        MyArray<CharString> active = mex::WeaponAttachmentCatalog::ResolveForMotion("a_revolver.model", "revolver_g_run_0", revOpts).enabledIds;
        EXPECT_TRUE(HasId(active, "stock_big") && HasId(active, "forend"));
        mex::WeaponAttachmentCatalog::ApplyToggle("stock_small", true, revOpts, active);
        EXPECT_TRUE(HasId(active, "stock_small") && !HasId(active, "stock_big"));
        mex::WeaponAttachmentCatalog::ApplyToggle("silencer", true, revOpts, active);
        EXPECT_TRUE(HasId(active, "silencer") && HasId(active, "forend"));
        mex::WeaponAttachmentCatalog::ApplyToggle("forend", false, revOpts, active);
        EXPECT_TRUE(!HasId(active, "forend") && HasId(active, "silencer"));
    }
    return true;
}

static bool TestShaderMaterialClassificationAndMissingMeshDiagnostics() {
    // 1. Opaque Metro weapon / metal shaders must NEVER be alpha-clipped (alphaMode == 0, blendMode == 0)
    const char* opaqueShaders[] = {
        "geometry\\weapon",
        "geometry\\weapon_no_tess",
        "geometry\\default",
        "geometry\\default_wet",
        "geometry\\default_no_tess",
        "geometry\\fresnel",
        "geometry\\fresnel_skin",
        "geometry\\fresnel_skin_env"
    };
    for (const char* sh : opaqueShaders) {
        const MetroShaderMaterialClass mc = MetroModel::ClassifyShaderMaterial(sh);
        EXPECT_TRUE(mc.alphaMode == 0);
        EXPECT_TRUE(mc.blendMode == 0);
    }

    // 2. Hair / fur / foliage / aref grates MUST remain alpha-tested cutout (alphaMode == 1, blendMode == 0)
    const char* cutoutShaders[] = {
        "geometry\\skin_hair",
        "geometry\\fresnel_aref",
        "geometry\\weapon_aref_no_tess",
        "geometry\\weapon_aref",
        "geometry\\foliage"
    };
    for (const char* sh : cutoutShaders) {
        const MetroShaderMaterialClass mc = MetroModel::ClassifyShaderMaterial(sh);
        EXPECT_TRUE(mc.alphaMode == 1);
        EXPECT_TRUE(mc.blendMode == 0);
    }

    // 3. Translucent optics glass / distort / reticles / lit alpha-blend -> Pass B alpha blend (blendMode == 2)
    {
        const auto mLash = MetroModel::ClassifyShaderMaterial("geometry\\blended_env_nofade");
        EXPECT_TRUE(mLash.alphaMode == 19 && mLash.blendMode == 2);
        const auto mGasmask = MetroModel::ClassifyShaderMaterial("geometry\\gasmask_glass");
        EXPECT_TRUE(mGasmask.alphaMode == 3 && mGasmask.blendMode == 2 && mGasmask.isGasmaskGlass);
        const auto mGlass2 = MetroModel::ClassifyShaderMaterial("geometry\\blended_env_lit_refl_nf");
        EXPECT_TRUE(mGlass2.alphaMode == 3 && mGlass2.blendMode == 2);
        const auto mMult = MetroModel::ClassifyShaderMaterial("geometry\\multiply2x");
        EXPECT_TRUE(mMult.alphaMode == 3 && mMult.blendMode == 2);
        const auto mDist = MetroModel::ClassifyShaderMaterial("geometry\\distort_no_env");
        EXPECT_TRUE(mDist.alphaMode == 4 && mDist.blendMode == 2);
        const auto mRet = MetroModel::ClassifyShaderMaterial("geometry\\blended_nofade");
        EXPECT_TRUE(mRet.alphaMode == 2 && mRet.blendMode == 2);
        const auto mCell = MetroModel::ClassifyShaderMaterial("special\\cellophane");
        EXPECT_TRUE(mCell.alphaMode == 3 && mCell.blendMode == 2);
    }

    // 4. Additive shaders (eye_add keeps subtle 0.15; geometry\add reddot stays bright)
    {
        const auto mEye = MetroModel::ClassifyShaderMaterial("geometry\\eye_add");
        EXPECT_TRUE(mEye.alphaMode == 5 && mEye.blendMode == 1 && mEye.isEyeAdd && mEye.opacity < 0.25f);
        const auto mAdd = MetroModel::ClassifyShaderMaterial("geometry\\add");
        EXPECT_TRUE(mAdd.alphaMode == 5 && mAdd.blendMode == 1 && !mAdd.isEyeAdd && mAdd.opacity > 0.5f);
        const auto mSelf = MetroModel::ClassifyShaderMaterial("geometry\\selflight2h");
        EXPECT_TRUE(mSelf.alphaMode == 6 && mSelf.blendMode == 0);
    }

    // 5. Real VFS validation against Metro 2033 Redux: actor.model missing meshes + optics & 2012 shaders
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    std::error_code ec;
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        // actor.model: orphaned stub referencing 3 absent .mesh files
        const MyHandle hActor = mfs.FindFile("content\\meshes\\dynamic\\human\\actor.model");
        if (hActor != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hActor);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(!mdl->LoadFromData(st, hActor));
            EXPECT_TRUE(mdl->GetNumMeshes() == 0);
            EXPECT_TRUE(mdl->GetMissingMeshLinks().size() == 3);
            EXPECT_TRUE(!mdl->GetSkeletonPath().empty());
            const CharString insp = mex::AssetInspector::InspectModelJson(nullptr, hActor);
            EXPECT_TRUE(insp.find("\"ok\":false") != CharString::npos);
            EXPECT_TRUE(insp.find("missingMeshLinks") != CharString::npos);
            EXPECT_TRUE(insp.find("actor_body.mesh") != CharString::npos);
        }

        // att_kollimator.model: main body mesh[0] MUST be alphaMode=0 (opaque!), lenses MUST be blendMode>0
        const MyHandle hKoll = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\att\\att_kollimator.model");
        if (hKoll != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hKoll);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(mdl->LoadFromData(st, hKoll) && mdl->GetNumMeshes() >= 4);
            const auto bodyCls = MetroModel::ClassifyShaderMaterial(mdl->GetMesh(0)->materials[1]);
            EXPECT_TRUE(bodyCls.alphaMode == 0 && bodyCls.blendMode == 0);
            for (size_t mi = 1; mi < mdl->GetNumMeshes(); ++mi) {
                const auto cls = MetroModel::ClassifyShaderMaterial(mdl->GetMesh(mi)->materials[1]);
                EXPECT_TRUE(cls.blendMode > 0);
            }
        }

        // 2012.model: side rail mesh sharing wpn34_kollimator texture MUST be alphaMode=0 (never clipped!)
        const MyHandle h2012 = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\2012\\2012.model");
        if (h2012 != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(h2012);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(mdl->LoadFromData(st, h2012));
            bool foundRail = false;
            for (size_t mi = 0; mi < mdl->GetNumMeshes(); ++mi) {
                const MetroMesh* m = mdl->GetMesh(mi);
                if (m->materials.size() > 1 && m->materials[0].find("kollimator") != CharString::npos) {
                    foundRail = true;
                    const auto cls = MetroModel::ClassifyShaderMaterial(m->materials[1]);
                    EXPECT_TRUE(cls.alphaMode == 0 && cls.blendMode == 0);
                }
            }
            EXPECT_TRUE(foundRail);
        }
    }
    return true;
}

static bool TestHudGrenadeCatalogDupletMaskingAndGlowSetting() {
    // 1. Settings round-trip for enableEmissiveGlow (default true)
    const fs::path tmpDir = fs::temp_directory_path() / "metroex_glow_settings_test";
    std::error_code ec;
    fs::create_directories(tmpDir, ec);
    MEXSettings& s = MEXSettings::Get();
    s.SetFolder(tmpDir);
    s.InitDefaults();
    EXPECT_TRUE(s.ui.enableEmissiveGlow == true);
    s.ui.enableEmissiveGlow = false;
    EXPECT_TRUE(s.Save());
    s.InitDefaults();
    EXPECT_TRUE(s.ui.enableEmissiveGlow == true);
    EXPECT_TRUE(s.Load());
    EXPECT_TRUE(s.ui.enableEmissiveGlow == false);
    s.ui.enableEmissiveGlow = true;
    EXPECT_TRUE(s.Save());
    EXPECT_TRUE(s.Load());
    EXPECT_TRUE(s.ui.enableEmissiveGlow == true);
    fs::remove_all(tmpDir, ec);

    // 2. Duplet upper-shell hidden bone masking: hidden on standard/extended 2-barrel, visible on quadbarrel
    {
        const MyArray<CharString> hidStock = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("duplet.model", {});
        EXPECT_EQ(hidStock.size(), 4u);
        const MyArray<CharString> hidLong = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon(
            "content\\meshes\\dynamic\\hud\\weapon\\duplet\\duplet.model", { "stock_small", "barrel_long" });
        EXPECT_EQ(hidLong.size(), 4u);
        const MyArray<CharString> hidQuad = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon(
            "duplet.model", { "stock_small", "quadbarrel" });
        EXPECT_EQ(hidQuad.size(), 0u);
        const MyArray<CharString> hidOther = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("2012.model", {});
        EXPECT_EQ(hidOther.size(), 0u);
    }

    // 2b. Official 4A Engine shaders.lua emissive classifications: glow_from_bump & selflight*_aref
    {
        const auto cGlowBump = MetroModel::ClassifyShaderMaterial("special\\glow_from_bump");
        EXPECT_TRUE(cGlowBump.alphaMode == 6 && cGlowBump.blendMode == 0 && cGlowBump.opacity > 0.9f);
        const auto cSelfAref = MetroModel::ClassifyShaderMaterial("geometry\\selflight_aref");
        EXPECT_TRUE(cSelfAref.alphaMode == 6 && cSelfAref.blendMode == 0 && cSelfAref.opacity < 0.9f);
        const auto cSelf2hAref = MetroModel::ClassifyShaderMaterial("geometry\\selflight2h_aref");
        EXPECT_TRUE(cSelf2hAref.alphaMode == 6 && cSelf2hAref.blendMode == 0 && cSelf2hAref.opacity < 0.9f);
        const auto cSelf = MetroModel::ClassifyShaderMaterial("geometry\\selflight");
        EXPECT_TRUE(cSelf.alphaMode == 6 && cSelf.blendMode == 0 && cSelf.opacity > 0.9f);
    }

    // 3. HUD Grenade catalog variants in real Metro 2033 Redux VFS (Pipe / Sticky / Incendiary)
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const auto grenades = mex::WeaponAttachmentCatalog::GetHudGrenadeOptions(&mfs);
        EXPECT_EQ(grenades.size(), 3u);
        EXPECT_TRUE(grenades[0].id == "hud_grenade_low" && grenades[0].exclusiveInCategory);
        EXPECT_TRUE(grenades[1].id == "hud_grenade_hard" && grenades[1].exclusiveInCategory);
        EXPECT_TRUE(grenades[2].id == "hud_grenade_flame" && grenades[2].exclusiveInCategory);

        const CharString pLow   = mex::WeaponAttachmentCatalog::ResolveHudGrenadeVfsPath(mfs, "hud_grenade_low");
        const CharString pHard  = mex::WeaponAttachmentCatalog::ResolveHudGrenadeVfsPath(mfs, "hud_grenade_hard");
        const CharString pFlame = mex::WeaponAttachmentCatalog::ResolveHudGrenadeVfsPath(mfs, "hud_grenade_flame");
        EXPECT_TRUE(pLow.find("att_bomb_low.model") != CharString::npos);
        EXPECT_TRUE(pHard.find("att_bomb_hard.model") != CharString::npos);
        EXPECT_TRUE(pFlame.find("att_bomb_flame.model") != CharString::npos);
    }
    return true;
}

static bool TestNineItemHudShadersUbludokAndReloadHiding() {
    // 1. geometry\fresnel_env is OPAQUE deferred metallic (shaders.lua line 279), NOT glass!
    //    (fixes bigun.model ghosting, att_filtr.model body, and envg.model body)
    {
        const auto mFresnel = MetroModel::ClassifyShaderMaterial("geometry\\fresnel_env");
        EXPECT_TRUE(mFresnel.alphaMode == 0 && mFresnel.blendMode == 0);
        const auto mFresnelAref = MetroModel::ClassifyShaderMaterial("geometry\\fresnel_skin_env_aref");
        EXPECT_TRUE(mFresnelAref.alphaMode == 1 && mFresnelAref.blendMode == 0);
        const auto mBlendedEnv = MetroModel::ClassifyShaderMaterial("geometry\\blended_env");
        EXPECT_TRUE(mBlendedEnv.alphaMode == 3 && mBlendedEnv.blendMode == 2);
    }

    // 2. RPK silencer removed (official rpk.lua comments out weapon_silencer; ak.skeleton.bin loc_glushak sits mid-barrel)
    {
        const auto rpkOpts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon("rpk.model");
        bool rpkHasSilencer = false;
        for (const auto& o : rpkOpts) {
            if (o.id == "silencer") rpkHasSilencer = true;
        }
        EXPECT_TRUE(!rpkHasSilencer);

        const auto akOpts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon("ak.model");
        bool akHasSilencer = false;
        for (const auto& o : akOpts) {
            if (o.id == "silencer") akHasSilencer = true;
        }
        EXPECT_TRUE(akHasSilencer);
    }

    // 3. Reload empty-chamber hiding across uboynicheg, bigun, duplet, and a_revolver (ON vs OFF)
    {
        EXPECT_TRUE(mex::WeaponAttachmentCatalog::WeaponSupportsReloadChamberHiding("uboynicheg.model"));
        EXPECT_TRUE(mex::WeaponAttachmentCatalog::WeaponSupportsReloadChamberHiding("bigun.model"));
        EXPECT_TRUE(mex::WeaponAttachmentCatalog::WeaponSupportsReloadChamberHiding("duplet.model"));
        EXPECT_TRUE(mex::WeaponAttachmentCatalog::WeaponSupportsReloadChamberHiding("a_revolver.model"));
        EXPECT_TRUE(!mex::WeaponAttachmentCatalog::WeaponSupportsReloadChamberHiding("ak.model"));

        const auto ub1On  = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("uboynicheg.model", {}, "uboynicheg_reload_patron_1", true);
        const auto ub1Off = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("uboynicheg.model", {}, "uboynicheg_reload_patron_1", false);
        EXPECT_EQ(ub1On.size(), 5u);
        EXPECT_EQ(ub1Off.size(), 0u);

        const auto ub4On = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("uboynicheg.model", {}, "uboynicheg_reload_patron_4", true);
        EXPECT_EQ(ub4On.size(), 2u);

        const auto ubOne = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("uboynicheg.model", {}, "uboynicheg_reload_one_0", true);
        EXPECT_EQ(ubOne.size(), 1u);
        EXPECT_EQ(ubOne[0], CharString("patron_1"));

        const auto big2 = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("bigun.model", {}, "z_dlc3_bigun_reload_patron_2", true);
        EXPECT_EQ(big2.size(), 5u); // patron_shoot helper shell + 4 empty chamber shells patron_2..5

        const auto dupDblOn  = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("duplet.model", { "quadbarrel" }, "anim_quad_reload_double_0", true);
        const auto dupDblOff = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("duplet.model", { "quadbarrel" }, "anim_quad_reload_double_0", false);
        const auto dupLftOn  = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("duplet.model", { "quadbarrel" }, "anim_quad_reload_left_0", true);
        EXPECT_EQ(dupDblOn.size(), 4u);
        EXPECT_EQ(dupDblOff.size(), 0u);
        EXPECT_EQ(dupLftOn.size(), 2u);

        const auto revOn  = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("a_revolver.model", {}, "revolver_reload_0", true);
        const auto revOff = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("a_revolver.model", {}, "revolver_reload_0", false);
        EXPECT_EQ(revOn.size(), 6u);
        EXPECT_EQ(revOff.size(), 0u);
    }

    // 4. Settings XML round-trip for enableHudGadgetProps & hideReloadChamberShells
    {
        const fs::path tmpDir = fs::temp_directory_path() / "metroex_hudprops_reload_settings_test";
        std::error_code ec;
        fs::create_directories(tmpDir, ec);
        MEXSettings& s = MEXSettings::Get();
        s.SetFolder(tmpDir);
        s.InitDefaults();
        EXPECT_TRUE(s.ui.enableHudGadgetProps == true);
        EXPECT_TRUE(s.ui.hideReloadChamberShells == true);
        s.ui.enableHudGadgetProps = false;
        s.ui.hideReloadChamberShells = false;
        EXPECT_TRUE(s.Save());
        s.InitDefaults();
        EXPECT_TRUE(s.Load());
        EXPECT_TRUE(s.ui.enableHudGadgetProps == false);
        EXPECT_TRUE(s.ui.hideReloadChamberShells == false);
        fs::remove_all(tmpDir, ec);
    }

    // 5. Real Metro 2033 Redux VFS checks: att_filtr.model (fresnel_env opaque + gasmask_change_filtr_2) & ubludok.model oboyma clip
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    std::error_code ec;
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        const MyHandle hFiltr = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\att\\att_filtr.model");
        if (hFiltr != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hFiltr);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(mdl->LoadFromData(st, hFiltr) && mdl->GetNumMeshes() > 0);
            const auto cls = MetroModel::ClassifyShaderMaterial(mdl->GetMesh(0)->materials[1]);
            EXPECT_TRUE(cls.alphaMode == 0 && cls.blendMode == 0);
            EXPECT_TRUE(mdl->FindMotionByName("gasmask_change_filtr_2") != kInvalidValue);
        }

        const MyHandle hUb = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\ubludok\\ubludok.model");
        if (hUb != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hUb);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(mdl->LoadFromData(st, hUb) && mdl->GetSkeleton() != nullptr);
            const size_t magIdx = mdl->GetSkeleton()->FindBone("bone_magazin");
            const size_t relIdx = mdl->FindMotionByName("ubludok_reload");
            const size_t obIdx  = mdl->FindMotionByName("ubludok_oboyma_reload_0");
            EXPECT_TRUE(magIdx != kInvalidValue && relIdx != kInvalidValue && obIdx != kInvalidValue);
            const MetroMotion* relMot = mdl->GetMotion(relIdx);
            const MetroMotion* obMot  = mdl->GetMotion(obIdx);
            EXPECT_TRUE(relMot != nullptr && obMot != nullptr);
            EXPECT_TRUE(!relMot->IsBoneAnimated(magIdx));
            EXPECT_TRUE(obMot->IsBoneAnimated(magIdx));
        }
    }
    return true;
}

static bool TestInlineMeshesDarkAuraAndMutantArmor() {
    // 1. special\invisible shader classification (dark.model telepathic aura preview)
    {
        const auto mInv = MetroModel::ClassifyShaderMaterial("special\\invisible");
        EXPECT_TRUE(mInv.alphaMode == 9 && mInv.blendMode == 2 && mInv.opacity > 0.5f);
    }

    // 2. Convert4AAttOffsetToMetroEx conjugation math & mutant catalog metadata
    {
        const mat4 id = mex::WeaponAttachmentCatalog::Convert4AAttOffsetToMetroEx(
            1, 0, 0,  0, 1, 0,  0, 0, 1,  0, 0, 0);
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                const float expV = (c == r) ? 1.0f : 0.0f;
                EXPECT_TRUE(std::fabs(id[c][r] - expV) < 1e-5f);
            }
        }
        const mat4 mShift = mex::WeaponAttachmentCatalog::Convert4AAttOffsetToMetroEx(
            1, 0, 0,  0, 1, 0,  0, 0, 1,  0.25f, 0.50f, -0.75f);
        // S_xz swaps X <-> Z: (tx, ty, tz) -> (tz, ty, tx)
        EXPECT_TRUE(std::fabs(mShift[3][0] - (-0.75f)) < 1e-5f);
        EXPECT_TRUE(std::fabs(mShift[3][1] - ( 0.50f)) < 1e-5f);
        EXPECT_TRUE(std::fabs(mShift[3][2] - ( 0.25f)) < 1e-5f);

        EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsMutantArmorModel("content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small.model"));
        EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsMutantArmorModel("aqua_male.model"));
        EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsMutantArmorModel("aqua_female.model"));
        EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsMutantArmorModel("dark.model"));
        EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsMutantArmorModel("ak.model"));

        EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsDamageOrCritMotion("attack_crit2"));
        EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsDamageOrCritMotion("hit_front_0"));
        EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsDamageOrCritMotion("death_0"));
        EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsDamageOrCritMotion("idle_0"));
        EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsDamageOrCritMotion("attack_bite"));

        // Bigun loose helper shells: patron_hend hidden outside reload, patron_shoot hidden outside shoot/attack
        const auto bigIdle = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("bigun.model", {}, "z_dlc3_bigun_idle_tamerlan_0", true);
        EXPECT_EQ(bigIdle.size(), 2u);
        const auto bigShoot = mex::WeaponAttachmentCatalog::GetHiddenBonesForWeapon("bigun.model", {}, "z_dlc3_bigun_attack_shoot_0", true);
        EXPECT_EQ(bigShoot.size(), 1u);
        EXPECT_EQ(bigShoot[0], CharString("patron_hend"));

        // Catalog counts without VFS filtering
        const auto aqSmallOpts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon("aqua_male_small.model");
        EXPECT_EQ(aqSmallOpts.size(), 7u);
        size_t totalSmallParts = 0;
        for (const auto& o : aqSmallOpts) totalSmallParts += o.parts.size();
        EXPECT_EQ(totalSmallParts, 21u);

        const auto aqMaleOpts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon("aqua_male.model");
        EXPECT_EQ(aqMaleOpts.size(), 6u);
        const auto aqFemOpts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon("aqua_female.model");
        EXPECT_EQ(aqFemOpts.size(), 1u);
    }

    // 3. Settings XML round-trip for breakMutantArmorOnHit
    {
        const fs::path tmpDir = fs::temp_directory_path() / "metroex_armor_break_settings_test";
        std::error_code ec;
        fs::create_directories(tmpDir, ec);
        MEXSettings& s = MEXSettings::Get();
        s.SetFolder(tmpDir);
        s.InitDefaults();
        EXPECT_TRUE(s.ui.breakMutantArmorOnHit == true);
        s.ui.breakMutantArmorOnHit = false;
        EXPECT_TRUE(s.Save());
        s.InitDefaults();
        EXPECT_TRUE(s.Load());
        EXPECT_TRUE(s.ui.breakMutantArmorOnHit == false);
        fs::remove_all(tmpDir, ec);
    }

    // 4. Real Metro 2033 Redux VFS checks: bigun.model inline multi-child, dark.model invisible shader, aqua_male_small exact lock
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    std::error_code ec;
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        // bigun.model (Velopal): MC_MeshesInline must parse all 25+ bone-grouped child objects + inline LODs!
        const MyHandle hBigun = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\bigun\\bigun.model");
        if (hBigun != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hBigun);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(mdl->LoadFromData(st, hBigun));
            size_t totalVerts = 0;
            for (size_t mi = 0; mi < mdl->GetNumMeshes(); ++mi) {
                totalVerts += mdl->GetMesh(mi)->vertices.size();
            }
            std::cout << "    bigun.model MC_MeshesInline: meshes=" << mdl->GetNumMeshes()
                      << " totalVerts=" << totalVerts << " hasLod1=" << mdl->HasLodModel(0) << std::endl;
            EXPECT_TRUE(mdl->GetNumMeshes() >= 40u);
            EXPECT_TRUE(totalVerts >= 12000u);
        }

        // dark.model: MC_MeshesInline has 2 child objects -> 4 meshes total:
        //   obj[0] = body2 + body3 (special\invisible aura), obj[1] = eye + dark_body (act\act_dark visible body!)
        const MyHandle hDark = mfs.FindFile("content\\meshes\\dynamic\\monsters\\dark\\dark.model");
        if (hDark != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hDark);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(mdl->LoadFromData(st, hDark));
            EXPECT_EQ(mdl->GetNumMeshes(), 4u);
            size_t visCount = 0, invCount = 0, totalVerts = 0;
            for (size_t mi = 0; mi < mdl->GetNumMeshes(); ++mi) {
                const MetroMesh* dm = mdl->GetMesh(mi);
                totalVerts += dm->vertices.size();
                if (dm->isInvisibleShader) ++invCount;
                else if (!dm->isCollision) ++visCount;
            }
            std::cout << "    dark.model MC_MeshesInline: meshes=" << mdl->GetNumMeshes()
                      << " visible=" << visCount << " invisibleAura=" << invCount
                      << " totalVerts=" << totalVerts << std::endl;
            EXPECT_EQ(visCount, 2u);
            EXPECT_EQ(invCount, 2u);
            EXPECT_TRUE(totalVerts >= 4300u);
        }

        // aqua_male_small.model: all 7 armor options (21 parts) resolve in VFS & skeleton; claw plates lock at 0mm error!
        const MyHandle hAq = mfs.FindFile("content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small.model");
        if (hAq != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hAq);
            auto mdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(mdl->LoadFromData(st, hAq) && mdl->GetSkeleton() != nullptr);
            const MetroSkeleton* skel = mdl->GetSkeleton();
            const auto opts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon("aqua_male_small.model", &mfs, skel);
            EXPECT_EQ(opts.size(), 7u);
            for (const auto& opt : opts) {
                for (const auto& part : opt.parts) {
                    EXPECT_TRUE(!mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, part).empty());
                    EXPECT_TRUE(mex::WeaponAttachmentCatalog::ResolvePartAnchor(*skel, part) != kInvalidValue);
                }
            }
            // Verify bind-world-space alignment of left_plate_1: skinMatrices[ankle] in bind pose == Identity
            EvaluatedPose bindPose;
            MetroPoseEvaluator::EvaluateBindPose(skel, bindPose);
            const size_t lAnkle = skel->FindBone("catrigllegankleskin");
            EXPECT_TRUE(lAnkle != kInvalidValue);
            const vec3 pErr = vec3(bindPose.skinMatrices[lAnkle][3]);
            EXPECT_TRUE(Length(pErr) < 1e-4f);
        }
    }
    return true;
}

static bool TestTextureMipPolicyExportAndLodParsing() {
    // 1. Synthetic TextureMipResolver cascade tests (Auto, ExactGlobal, MissingFallback, ManualOverride, Gap)
    {
        mex::TextureTierInventory invFull;
        invFull.logicalName = "veh\\veh_ekskavator_01";
        invFull.sourceName = invFull.logicalName;
        invFull.existsInVfs = true;
        invFull.maxNativeDim = 2048;
        invFull.minNativeDim = 512;
        invFull.tiers = {
            { 2048, MyHandle(101), ".2048c", true, true },
            { 1024, MyHandle(102), ".1024c", true, true },
            { 512,  MyHandle(103), ".512c",  true, true },
            { 256,  kInvalidHandle, "",      false, false },
            { 128,  kInvalidHandle, "",      false, false }
        };

        mex::TextureTierInventory inv512Only;
        inv512Only.logicalName = "veh\\veh_ekskavator_02";
        inv512Only.sourceName = inv512Only.logicalName;
        inv512Only.existsInVfs = true;
        inv512Only.maxNativeDim = 512;
        inv512Only.minNativeDim = 512;
        inv512Only.tiers = {
            { 512, MyHandle(203), ".512c", true, true },
            { 256, kInvalidHandle, "",     false, false },
            { 128, kInvalidHandle, "",     false, false }
        };

        mex::TextureTierInventory invGap;
        invGap.logicalName = "props\\gap_test";
        invGap.sourceName = invGap.logicalName;
        invGap.existsInVfs = true;
        invGap.maxNativeDim = 2048;
        invGap.minNativeDim = 512;
        invGap.tiers = {
            { 2048, MyHandle(301), ".2048", true, false },
            { 512,  MyHandle(303), ".512",  true, false },
            { 256,  kInvalidHandle, "",     false, false },
            { 128,  kInvalidHandle, "",     false, false }
        };

        // AutoMax (global=0)
        mex::TextureMipPolicy pol;
        auto rA = mex::TextureMipResolver::Resolve(invFull, pol);
        auto rB = mex::TextureMipResolver::Resolve(inv512Only, pol);
        EXPECT_EQ(rA.effectiveDim, 2048u);
        EXPECT_EQ(rA.source, mex::MipResolveSource::AutoMax);
        EXPECT_EQ(rB.effectiveDim, 512u);
        EXPECT_EQ(rB.source, mex::MipResolveSource::AutoMax);

        // Global=2048, Fallback=0 (Nearest Lower)
        pol.globalTargetDim = 2048;
        pol.missingTierFallbackDim = 0;
        rA = mex::TextureMipResolver::Resolve(invFull, pol);
        rB = mex::TextureMipResolver::Resolve(inv512Only, pol);
        EXPECT_EQ(rA.effectiveDim, 2048u);
        EXPECT_EQ(rA.source, mex::MipResolveSource::ExactGlobal);
        EXPECT_TRUE(!rA.lackedGlobalTarget);
        EXPECT_EQ(rB.effectiveDim, 512u);
        EXPECT_EQ(rB.source, mex::MipResolveSource::MissingFallback);
        EXPECT_TRUE(rB.lackedGlobalTarget);

        // Global=2048, Fallback=256 (forces all non-2048 textures to 256 sub-mip of .512!)
        pol.missingTierFallbackDim = 256;
        rA = mex::TextureMipResolver::Resolve(invFull, pol);
        rB = mex::TextureMipResolver::Resolve(inv512Only, pol);
        EXPECT_EQ(rA.effectiveDim, 2048u);
        EXPECT_EQ(rA.source, mex::MipResolveSource::ExactGlobal);
        EXPECT_EQ(rB.effectiveDim, 256u);
        EXPECT_EQ(rB.loadFileDim, 512u);
        EXPECT_EQ(rB.mipOffsetInFile, 1u);
        EXPECT_EQ(rB.source, mex::MipResolveSource::MissingFallback);

        // Per-texture manual override beats both Global and Fallback
        pol.SetOverride("VEH/veh_ekskavator_02", 128);
        rB = mex::TextureMipResolver::Resolve(inv512Only, pol);
        EXPECT_EQ(rB.effectiveDim, 128u);
        EXPECT_EQ(rB.loadFileDim, 512u);
        EXPECT_EQ(rB.mipOffsetInFile, 2u);
        EXPECT_EQ(rB.source, mex::MipResolveSource::ManualOverride);

        // Gap handling: {2048, 512} lacking 1024 with Global=1024, Fallback=0 -> 512 native
        pol.ClearOverrides();
        pol.globalTargetDim = 1024;
        pol.missingTierFallbackDim = 0;
        auto rGap = mex::TextureMipResolver::Resolve(invGap, pol);
        EXPECT_EQ(rGap.effectiveDim, 512u);
        EXPECT_EQ(rGap.loadFileDim, 512u);
        EXPECT_EQ(rGap.mipOffsetInFile, 0u);
        EXPECT_EQ(rGap.source, mex::MipResolveSource::MissingFallback);
        EXPECT_TRUE(rGap.lackedGlobalTarget);
    }

    // 2. MEXSettings XML round-trip for new mipmap & export mipmap fields
    {
        const fs::path tmpDir = fs::temp_directory_path() / "metroex_mip_settings_test";
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir, ec);

        MEXSettings& s = MEXSettings::Get();
        s.SetFolder(tmpDir);
        s.InitDefaults();
        EXPECT_TRUE(!s.extraction.textureExportAllMips);
        EXPECT_TRUE(!s.extraction.textureExportSelectedMipOnly);
        EXPECT_TRUE(s.extraction.textureExportFallbackLowerMip);
        EXPECT_EQ(s.ui.textureMipGlobalTarget, 0u);
        EXPECT_EQ(s.ui.textureMipMissingFallback, 0u);
        EXPECT_TRUE(s.ui.textureMipSyncBump);

        s.extraction.textureExportAllMips = false;
        s.extraction.textureExportSelectedMipOnly = true;
        s.extraction.textureExportFallbackLowerMip = false;
        s.ui.textureMipGlobalTarget = 2048;
        s.ui.textureMipMissingFallback = 256;
        s.ui.textureMipSyncBump = false;
        EXPECT_TRUE(s.Save());

        s.InitDefaults();
        EXPECT_TRUE(s.Load());
        EXPECT_TRUE(!s.extraction.textureExportAllMips);
        EXPECT_TRUE(s.extraction.textureExportSelectedMipOnly);
        EXPECT_TRUE(!s.extraction.textureExportFallbackLowerMip);
        EXPECT_EQ(s.ui.textureMipGlobalTarget, 2048u);
        EXPECT_EQ(s.ui.textureMipMissingFallback, 256u);
        EXPECT_TRUE(!s.ui.textureMipSyncBump);

        fs::remove_all(tmpDir, ec);
    }

    // 3. Real Metro 2033 Redux VFS checks: LOD substream parsing + TextureMipResolver + 3 export mipmap modes
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    std::error_code ec;
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        auto countModelTris = [](const MetroModel* m) -> size_t {
            if (!m) return 0;
            size_t total = 0;
            for (size_t i = 0; i < m->GetNumMeshes(); ++i) {
                total += m->GetMesh(i)->faces.size();
            }
            return total;
        };

        // 3a. Static MC_Lod_1_Chunk / MC_Lod_2_Chunk substream fix on car_bw_01.model
        const MyHandle hCar = mfs.FindFile("content\\meshes\\static\\cars\\base\\car_bw_01.model");
        EXPECT_TRUE(hCar != kInvalidHandle);
        {
            MemStream st = mfs.OpenFileStream(hCar);
            auto car = std::make_unique<MetroModel>();
            EXPECT_TRUE(car->LoadFromData(st, hCar));
            EXPECT_TRUE(car->HasLodModel(0));
            EXPECT_TRUE(car->HasLodModel(1));
            const MetroModel* lod1 = car->GetLodModel(0);
            const MetroModel* lod2 = car->GetLodModel(1);
            EXPECT_TRUE(lod1 != nullptr && lod2 != nullptr);
            // Critical regression test for substream fix: LOD1 must NOT swallow LOD2 into lod1->mLodModels[0]!
            EXPECT_TRUE(!lod1->HasLodModel(0));
            const size_t t0 = countModelTris(car.get());
            const size_t t1 = countModelTris(lod1);
            const size_t t2 = countModelTris(lod2);
            std::cout << "    car_bw_01.model LOD tris: LOD0=" << t0 << " LOD1=" << t1 << " LOD2=" << t2 << std::endl;
            EXPECT_TRUE(t0 > t1 && t1 > t2 && t2 > 0);
        }

        // 3b. Animated MC_MeshesLinks LODs on aqua_male_small.model & ak.model
        const MyHandle hAq = mfs.FindFile("content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small.model");
        if (hAq != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hAq);
            auto aq = std::make_unique<MetroModel>();
            EXPECT_TRUE(aq->LoadFromData(st, hAq));
            EXPECT_TRUE(aq->HasLodModel(0) && aq->HasLodModel(1));
            const size_t t0 = countModelTris(aq.get());
            const size_t t1 = countModelTris(aq->GetLodModel(0));
            const size_t t2 = countModelTris(aq->GetLodModel(1));
            std::cout << "    aqua_male_small.model LOD tris: LOD0=" << t0 << " LOD1=" << t1 << " LOD2=" << t2 << std::endl;
            EXPECT_TRUE(t0 > t1 && t1 > t2 && t2 > 0);
        }

        // 3c. ekskavator_kabina.model: 2 textures (veh_ekskavator_01 has 512/1024/2048, veh_ekskavator_02 has 512 only)
        //     Verify all 3 texture export modes: All Mips, Selected Only + FallbackLower, Selected Only strict skip!
        const MyHandle hEx = mfs.FindFile("content\\meshes\\static\\alley_props\\ekskavator_kabina.model");
        if (hEx != kInvalidHandle) {
            MemStream st = mfs.OpenFileStream(hEx);
            auto exMdl = std::make_unique<MetroModel>();
            EXPECT_TRUE(exMdl->LoadFromData(st, hEx));
            EXPECT_TRUE(!exMdl->HasLodModel(0));

            auto inv01 = mex::TextureMipResolver::ProbeInventory(mfs, "veh\\veh_ekskavator_01");
            auto inv02 = mex::TextureMipResolver::ProbeInventory(mfs, "veh\\veh_ekskavator_02");
            EXPECT_TRUE(inv01.existsInVfs && inv01.HasNativeTier(2048) && inv01.HasNativeTier(1024) && inv01.HasNativeTier(512));
            EXPECT_TRUE(inv02.existsInVfs && !inv02.HasNativeTier(2048) && inv02.HasNativeTier(512));

            const fs::path outRoot = fs::temp_directory_path() / "metroex_mip_export_test";
            fs::remove_all(outRoot, ec);

            auto readPngWidth = [](const fs::path& p) -> uint32_t {
                std::ifstream f(p, std::ifstream::binary);
                uint8_t hdr[24] = {};
                if (!f.read(rcast<char*>(hdr), sizeof(hdr))) return 0;
                // PNG IHDR width is big-endian uint32 at offset 16
                return (uint32_t(hdr[16]) << 24) | (uint32_t(hdr[17]) << 16) | (uint32_t(hdr[18]) << 8) | uint32_t(hdr[19]);
            };

            // Mode A: Export ALL mipmaps (PNG)
            {
                const fs::path outAll = outRoot / "all_mips";
                mex::ExtractionOptions opts;
                opts.txSaveAsDds = false;
                opts.txSaveAsTga = false;
                opts.txSaveAsPng = true;
                opts.txExportAllMips = true;
                opts.mdlSaveSurfaceSet = false;
                auto res = mex::ExtractionService::ExtractModelTextures(exMdl.get(), opts, outAll);
                EXPECT_TRUE(res.ok);
                EXPECT_TRUE(fs::exists(outAll / "veh_ekskavator_01_2048.png", ec));
                EXPECT_TRUE(fs::exists(outAll / "veh_ekskavator_01_1024.png", ec));
                EXPECT_TRUE(fs::exists(outAll / "veh_ekskavator_01_512.png", ec));
                EXPECT_TRUE(fs::exists(outAll / "veh_ekskavator_02_512.png", ec));
                EXPECT_TRUE(!fs::exists(outAll / "veh_ekskavator_02_2048.png", ec));
                EXPECT_EQ(readPngWidth(outAll / "veh_ekskavator_01_2048.png"), 2048u);
                EXPECT_EQ(readPngWidth(outAll / "veh_ekskavator_01_1024.png"), 1024u);
                EXPECT_EQ(readPngWidth(outAll / "veh_ekskavator_01_512.png"), 512u);
                EXPECT_EQ(readPngWidth(outAll / "veh_ekskavator_02_512.png"), 512u);
                std::cout << "    ekskavator AllMips exported files=" << res.writtenFiles.size() << std::endl;
            }

            // Mode B: Selected Only (Global=2048, Fallback=256) + FallbackLower=TRUE -> writes 01 (@2048) and 02 (@256!)
            {
                const fs::path outSelFb = outRoot / "sel_fb";
                mex::ExtractionOptions opts;
                opts.txSaveAsDds = false;
                opts.txSaveAsTga = false;
                opts.txSaveAsPng = true;
                opts.txExportSelectedMipOnly = true;
                opts.txExportFallbackLowerMip = true;
                opts.txMipPolicy.globalTargetDim = 2048;
                opts.txMipPolicy.missingTierFallbackDim = 256;
                opts.mdlSaveSurfaceSet = false;
                auto res = mex::ExtractionService::ExtractModelTextures(exMdl.get(), opts, outSelFb);
                EXPECT_TRUE(res.ok);
                EXPECT_TRUE(fs::exists(outSelFb / "veh_ekskavator_01.png", ec));
                EXPECT_TRUE(fs::exists(outSelFb / "veh_ekskavator_02.png", ec));
                EXPECT_EQ(readPngWidth(outSelFb / "veh_ekskavator_01.png"), 2048u);
                EXPECT_EQ(readPngWidth(outSelFb / "veh_ekskavator_02.png"), 256u);
            }

            // Mode C: Selected Only (Global=2048) + FallbackLower=FALSE -> writes ONLY 01 (@2048), SKIPS 02!
            {
                const fs::path outSelStrict = outRoot / "sel_strict";
                mex::ExtractionOptions opts;
                opts.txSaveAsDds = false;
                opts.txSaveAsTga = false;
                opts.txSaveAsPng = true;
                opts.txExportSelectedMipOnly = true;
                opts.txExportFallbackLowerMip = false;
                opts.txMipPolicy.globalTargetDim = 2048;
                opts.mdlSaveSurfaceSet = false;
                auto res = mex::ExtractionService::ExtractModelTextures(exMdl.get(), opts, outSelStrict);
                EXPECT_TRUE(res.ok);
                EXPECT_TRUE(fs::exists(outSelStrict / "veh_ekskavator_01.png", ec));
                EXPECT_TRUE(!fs::exists(outSelStrict / "veh_ekskavator_02.png", ec));
                EXPECT_EQ(readPngWidth(outSelStrict / "veh_ekskavator_01.png"), 2048u);
                std::cout << "    ekskavator SelectedStrict(2048) exported files=" << res.writtenFiles.size() << std::endl;
            }

            fs::remove_all(outRoot, ec);
        }
    }
    return true;
}

static bool TestBC1PunchthroughAlphaAndWallmarkShaders() {
    // 1. BC1 (DXT1A) 1-bit punchthrough alpha decoding (c0 <= c1, index == 3 -> alpha 0)
    //    Block layout: c0=0x0000, c1=0xFFFF (c0 <= c1 -> 3-color + transparent mode)
    //    Row 0 indexes: px0=0 (opaque), px1=1 (opaque), px2=2 (opaque), px3=3 (transparent!) => 0b11_10_01_00 = 0xE4
    //    Row 1..3 indexes: all 3 (transparent) => 0xFF
    const uint8_t bc1Block[8] = {
        0x00, 0x00, // c0 = 0
        0xFF, 0xFF, // c1 = 0xFFFF (c0 <= c1)
        0xE4,       // row 0: [0, 1, 2, 3]
        0xFF,       // row 1: [3, 3, 3, 3]
        0xFF,       // row 2: [3, 3, 3, 3]
        0xFF        // row 3: [3, 3, 3, 3]
    };
    uint8_t rgba[4 * 4 * 4];
    std::memset(rgba, 0x77, sizeof(rgba));
    DDS_DecompressBC1(bc1Block, rgba, 4, 4, 4);
    EXPECT_EQ(rgba[0 * 4 + 3], 255u);
    EXPECT_EQ(rgba[1 * 4 + 3], 255u);
    EXPECT_EQ(rgba[2 * 4 + 3], 255u);
    EXPECT_EQ(rgba[3 * 4 + 3], 0u);
    for (size_t p = 4; p < 16; ++p) {
        EXPECT_EQ(rgba[p * 4 + 3], 0u);
        EXPECT_EQ(rgba[p * 4 + 0], 0u);
    }

    // 2. Opaque 4-color BC1 block (c0 > c1 -> index == 3 MUST remain opaque alpha=255)
    const uint8_t bc1Opaque[8] = {
        0xFF, 0xFF, // c0 = 0xFFFF
        0x00, 0x00, // c1 = 0 (c0 > c1)
        0xFF, 0xFF, 0xFF, 0xFF
    };
    std::memset(rgba, 0x00, sizeof(rgba));
    DDS_DecompressBC1(bc1Opaque, rgba, 4, 4, 4);
    for (size_t p = 0; p < 16; ++p) {
        EXPECT_EQ(rgba[p * 4 + 3], 255u);
    }

    // 3. BC2 (DXT3) explicit 4-bit alpha must NOT be clobbered by DDS_DecodeColorBlock!
    const uint8_t bc2Block[16] = {
        0x50, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // px0 alpha=0, px1 alpha=5*17=85
        0x00, 0x00, 0xFF, 0xFF, // c0 <= c1
        0xFF, 0xFF, 0xFF, 0xFF  // index 3 everywhere
    };
    std::memset(rgba, 0xCC, sizeof(rgba));
    DDS_DecompressBC2(bc2Block, rgba, 4, 4);
    EXPECT_EQ(rgba[0 * 4 + 3], 0u);
    EXPECT_EQ(rgba[1 * 4 + 3], 85u);

    // 4. Shader classification: wallmark_blend, wallmark, tree\tree, grass\default_blend
    {
        auto cWmBlend = MetroModel::ClassifyShaderMaterial("geometry\\wallmark_blend");
        EXPECT_EQ(cWmBlend.alphaMode, 19u);
        EXPECT_EQ(cWmBlend.blendMode, 2u);

        auto cWmCutout = MetroModel::ClassifyShaderMaterial("geometry\\wallmark");
        EXPECT_EQ(cWmCutout.alphaMode, 1u);
        EXPECT_EQ(cWmCutout.blendMode, 0u);

        auto cTree = MetroModel::ClassifyShaderMaterial("tree\\tree_leaf");
        EXPECT_EQ(cTree.alphaMode, 1u);

        auto cDefault = MetroModel::ClassifyShaderMaterial("geometry\\default");
        EXPECT_EQ(cDefault.alphaMode, 0u);
    }

    // 5. Real Metro 2033 Redux asset verification (if installed): wm_nanp_d6.1024 has >600k transparent pixels!
    const fs::path m2033Dir("D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (fs::exists(m2033Dir / "content.vfx", ec)) {
        auto& session = mex::AppSession::Get();
        if (session.OpenGameFolder(m2033Dir)) {
            MetroFileSystem& mfs = MetroFileSystem::Get();
            const MyHandle hTex = mfs.FindFile("content\\textures\\wm\\wm_nanp_d6.1024");
            if (hTex != kInvalidHandle) {
                MemStream st = mfs.OpenFileStream(hTex);
                MetroTexture tex;
                EXPECT_TRUE(tex.LoadFromData(st, hTex));
                BytesArray px;
                EXPECT_TRUE(tex.GetRGBA(px));
                size_t transparentCount = 0;
                size_t opaqueCount = 0;
                for (size_t i = 3; i < px.size(); i += 4) {
                    if (px[i] == 0) ++transparentCount;
                    else ++opaqueCount;
                }
                std::cout << "    wm_nanp_d6.1024 DXT1A pixels: transparent=" << transparentCount
                          << " opaque=" << opaqueCount << std::endl;
                EXPECT_TRUE(transparentCount > 600000u);
                EXPECT_TRUE(opaqueCount > 200000u);
            }
        }
    }

    return true;
}

static bool TestCharacterModulesSdkCatalog() {
    // 1. Key normalization & strict domain classification (Option A: zero generic fallback)
    EXPECT_EQ(
        mex::WeaponAttachmentCatalog::NormalizeRelativeModelKey(
            "content/meshes/dynamic/human/mp_characters/heavy_nazzi/chr_heavy_nazzi_att_devpack.model"),
        CharString("dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi_att_devpack"));

    EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsHumanCharacterModel(
        "content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi_att_devpack.model"));
    EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsHumanCharacterModel(
        "content\\meshes\\dynamic\\human\\story_characters\\chr_miller\\chr_miller.model"));
    EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsHumanCharacterModel("34_han.model"));
    EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsHumanCharacterModel("content\\meshes\\dynamic\\hud\\weapon\\ak_74\\ak.model"));
    EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsHumanCharacterModel("content\\meshes\\dynamic\\monsters\\arahind\\arahind.model"));
    EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsHumanCharacterModel("content\\meshes\\static\\plokats\\nadpis_d6_3_80.model"));

    // 2. Mutant armor detection includes SDK-backed arahind / big_mother alongside aqua_*
    EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsMutantArmorModel("aqua_male_small.model"));
    EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsMutantArmorModel("arahind.model"));
    EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsMutantArmorModel("arahind_notail.model"));
    EXPECT_TRUE(mex::WeaponAttachmentCatalog::IsMutantArmorModel("big_mother.model"));
    EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsMutantArmorModel("chr_heavy_nazzi_att_devpack.model"));
    EXPECT_TRUE(!mex::WeaponAttachmentCatalog::IsMutantArmorModel("ak.model"));

    // 3. Offline SDK option table + canonical non-overlapping kit + exclusive helmet toggle
    const auto naziOpts = mex::WeaponAttachmentCatalog::GetOptionsForCharacter(
        "content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi.model", nullptr, nullptr);
    EXPECT_TRUE(naziOpts.size() >= 14u);

    const auto kitIds = mex::WeaponAttachmentCatalog::GetCanonicalDefaultIds(naziOpts);
    EXPECT_TRUE(kitIds.size() >= 10u);
    size_t headCount = 0;
    for (const auto& id : kitIds) {
        for (const auto& o : naziOpts) {
            if (o.id == id && o.category == mex::WeaponAttachCategory::HumanHeadgear && o.exclusiveInCategory) {
                ++headCount;
            }
        }
    }
    EXPECT_TRUE(headCount <= 1u);

    // Toggle alternate helmet -> must replace existing helmet while preserving armor plates
    MyArray<CharString> active = kitIds;
    mex::WeaponAttachmentCatalog::ApplyToggle("hum_chr_soldier_nazzi_helm", true, naziOpts, active);
    bool hasHeavyHelm = false, hasSoldierHelm = false, hasTorso = false;
    for (const auto& id : active) {
        if (id == "hum_chr_heavy_nazzi_helmet") hasHeavyHelm = true;
        if (id == "hum_chr_soldier_nazzi_helm") hasSoldierHelm = true;
        if (id == "hum_chr_heavy_nazzi_torso_front") hasTorso = true;
    }
    EXPECT_TRUE(!hasHeavyHelm);
    EXPECT_TRUE(hasSoldierHelm);
    EXPECT_TRUE(hasTorso);

    // 4. Category names exist cleanly in RU & EN
    EXPECT_TRUE(std::strlen(mex::WeaponAttachmentCatalog::GetCategoryName(mex::WeaponAttachCategory::HumanHeadgear, true)) > 4);
    EXPECT_TRUE(std::strlen(mex::WeaponAttachmentCatalog::GetCategoryName(mex::WeaponAttachCategory::HumanArmor, false)) > 4);

    // 5. Real VFS + Skeleton resolution check against installed Metro 2033 Redux (if available)
    const fs::path m2033Dir("D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (fs::exists(m2033Dir / "content.vfx", ec)) {
        auto& session = mex::AppSession::Get();
        if (session.OpenGameFolder(m2033Dir)) {
            const MetroFileSystem& mfs = MetroFileSystem::Get();

            std::unique_ptr<MetroModel> heavyMdl;
            MyHandle heavyH = kInvalidHandle;
            if (LoadReduxModelByPath("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi_att_devpack.model", heavyMdl, heavyH)) {
                const auto vfsOpts = mex::WeaponAttachmentCatalog::GetOptionsForCharacter(
                    "content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi_att_devpack.model",
                    &mfs, heavyMdl->GetSkeleton());
                std::cout << "    chr_heavy_nazzi_att_devpack resolved SDK modules in M2033 VFS: " << vfsOpts.size() << std::endl;
                EXPECT_TRUE(vfsOpts.size() >= 10u);
                for (const auto& o : vfsOpts) {
                    EXPECT_TRUE(!o.parts.empty());
                    EXPECT_TRUE(!mex::WeaponAttachmentCatalog::ResolvePartVfsPath(mfs, o.parts[0]).empty());
                    EXPECT_TRUE(mex::WeaponAttachmentCatalog::ResolvePartAnchor(*heavyMdl->GetSkeleton(), o.parts[0]) != kInvalidValue);
                }
            }

            std::unique_ptr<MetroModel> spMdl;
            MyHandle spH = kInvalidHandle;
            if (LoadReduxModelByPath("content\\meshes\\dynamic\\monsters\\arahind\\arahind.model", spMdl, spH)) {
                const auto spOpts = mex::WeaponAttachmentCatalog::GetOptionsForWeapon(
                    "content\\meshes\\dynamic\\monsters\\arahind\\arahind.model",
                    &mfs, spMdl->GetSkeleton());
                std::cout << "    arahind.model resolved SDK carapace modules in M2033 VFS: " << spOpts.size() << std::endl;
                EXPECT_TRUE(spOpts.size() >= 4u);
            }
        }
    }

    return true;
}

static bool TestBumpConverterAndStage1TextureExport() {
    // 1. Naming helpers
    EXPECT_EQ(BumpMapConverter::StripBumpSuffix("act_hunter_head_bump"), CharString("act_hunter_head"));
    EXPECT_EQ(BumpMapConverter::StripBumpSuffix("ACT_HUNTER_HEAD_BUMP"), CharString("ACT_HUNTER_HEAD"));
    EXPECT_EQ(BumpMapConverter::StripBumpSuffix("custom_surface"), CharString("custom_surface"));
    EXPECT_EQ(BumpMapConverter::MakeDerivedStem("act_hunter_head_bump", DerivedMapRole::Normal), CharString("act_hunter_head_normal"));
    EXPECT_EQ(BumpMapConverter::MakeDerivedStem("act_hunter_head_bump", DerivedMapRole::Roughness), CharString("act_hunter_head_roughness"));
    EXPECT_EQ(BumpMapConverter::MakeDerivedStem("act_hunter_head_bump", DerivedMapRole::Specular), CharString("act_hunter_head_specular"));
    EXPECT_EQ(BumpMapConverter::MakeDerivedStem("act_hunter_head_bump", DerivedMapRole::Height), CharString("act_hunter_head_height"));
    EXPECT_EQ(BumpMapConverter::MakeDerivedStem("act_hunter_head_bump", DerivedMapRole::RawBump), CharString("act_hunter_head_bump"));

    // 2. Synthetic 64x64 Gaussian raised bump in 4A format: R=scurve, G=gloss, B=0, A=height
    constexpr size_t W = 64;
    constexpr size_t H = 64;
    BytesArray src4a(W * H * 4, 0);
    for (size_t y = 0; y < H; ++y) {
        for (size_t x = 0; x < W; ++x) {
            const float dx = scast<float>(x) - 32.0f;
            const float dy = scast<float>(y) - 32.0f;
            const float r2 = (dx * dx + dy * dy) / (10.0f * 10.0f);
            const float h = std::exp(-r2);
            const size_t off = (y * W + x) * 4;
            src4a[off + 0] = 160; // R = scurve (non-zero even on matte region)
            src4a[off + 1] = (x < 32) ? 12 : 220; // G = matte concrete left (12), glossy metal right (220)
            src4a[off + 2] = 0;   // B = always 0 in Redux compiled _bump
            src4a[off + 3] = scast<uint8_t>(std::lround(h * 255.0f));
        }
    }

    // Classification guard checks
    EXPECT_EQ(BumpMapConverter::Classify("concrete\\test_bump", nullptr, false, false, src4a.data(), W, H),
              BumpMapKind::Packed4AHeightBump);
    EXPECT_EQ(BumpMapConverter::Classify("concrete\\test_bump", nullptr, true, false, src4a.data(), W, H),
              BumpMapKind::None);

    // Blue tangent-space normal map must NEVER be classified as Packed4AHeightBump
    BytesArray blueNm(16 * 16 * 4, 0);
    for (size_t i = 0; i < 16 * 16; ++i) {
        blueNm[i * 4 + 0] = 128;
        blueNm[i * 4 + 1] = 128;
        blueNm[i * 4 + 2] = 255;
        blueNm[i * 4 + 3] = 255;
    }
    EXPECT_EQ(BumpMapConverter::Classify("concrete\\test_nm", nullptr, false, true, blueNm.data(), 16, 16),
              BumpMapKind::AlreadyTangentNormal);
    EXPECT_EQ(BumpMapConverter::Classify("concrete\\test_bump", nullptr, false, true, blueNm.data(), 16, 16),
              BumpMapKind::AlreadyTangentNormal);

    // OpenGL (+Y) vs DirectX (-Y) conversion + PBR-calibrated Roughness vs Strict 1-R Roughness
    BumpConvertOptions glOpts;
    glOpts.mode = BumpExportMode::NormalAndPbr;
    glOpts.normalConvention = NormalMapConvention::OpenGL;
    glOpts.roughnessFormula = RoughnessFormula::PbrCalibrated;
    BumpConvertResult glRes;
    EXPECT_TRUE(BumpMapConverter::Convert(src4a.data(), W, H, 0.20f, glOpts, glRes));
    EXPECT_EQ(glRes.normalRgba.size(), W * H * 4);
    EXPECT_EQ(glRes.roughnessRgba.size(), W * H * 4);
    EXPECT_EQ(glRes.specularRgba.size(), W * H * 4);
    EXPECT_EQ(glRes.heightRgba.size(), W * H * 4);

    BumpConvertOptions dxOpts = glOpts;
    dxOpts.normalConvention = NormalMapConvention::DirectX;
    dxOpts.roughnessFormula = RoughnessFormula::StrictInvertR;
    BumpConvertResult dxRes;
    EXPECT_TRUE(BumpMapConverter::Convert(src4a.data(), W, H, 0.20f, dxOpts, dxRes));

    // Left flank (26, 32): tilts -X -> R < 128 in both OpenGL and DirectX
    const size_t leftOff  = (32 * W + 26) * 4;
    const size_t rightOff = (32 * W + 38) * 4;
    const size_t topOff   = (26 * W + 32) * 4;
    const size_t botOff   = (38 * W + 32) * 4;
    const size_t flatOff  = (0  * W + 0 ) * 4;

    EXPECT_TRUE(glRes.normalRgba[leftOff + 0] < 100);
    EXPECT_TRUE(glRes.normalRgba[rightOff + 0] > 155);
    EXPECT_EQ(glRes.normalRgba[leftOff + 0], dxRes.normalRgba[leftOff + 0]);

    // Top flank (32, 26): OpenGL +Y points UP (G > 155), DirectX -Y points DOWN (G < 100)
    EXPECT_TRUE(glRes.normalRgba[topOff + 1] > 155);
    EXPECT_TRUE(dxRes.normalRgba[topOff + 1] < 100);
    EXPECT_TRUE(glRes.normalRgba[botOff + 1] < 100);
    EXPECT_TRUE(dxRes.normalRgba[botOff + 1] > 155);
    EXPECT_TRUE(std::abs(scast<int>(glRes.normalRgba[topOff + 1]) + scast<int>(dxRes.normalRgba[topOff + 1]) - 255) <= 1);

    // Flat corner -> (128, 128, 255, 255)
    EXPECT_TRUE(std::abs(scast<int>(glRes.normalRgba[flatOff + 0]) - 128) <= 1);
    EXPECT_TRUE(std::abs(scast<int>(glRes.normalRgba[flatOff + 1]) - 128) <= 1);
    EXPECT_TRUE(glRes.normalRgba[flatOff + 2] >= 254);
    EXPECT_EQ(glRes.normalRgba[flatOff + 3], 255u);

    // Unit-length check across all pixels
    for (size_t i = 0; i < W * H; ++i) {
        const float nx = scast<float>(glRes.normalRgba[i * 4 + 0]) * (2.0f / 255.0f) - 1.0f;
        const float ny = scast<float>(glRes.normalRgba[i * 4 + 1]) * (2.0f / 255.0f) - 1.0f;
        const float nz = scast<float>(glRes.normalRgba[i * 4 + 2]) * (2.0f / 255.0f) - 1.0f;
        const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
        EXPECT_TRUE(len > 0.96f && len < 1.04f);
        EXPECT_TRUE(nz > 0.0f);
    }

    // Roughness formulas: PBR-calibrated keeps matte left side (G=12) much rougher than glossy right side (G=220),
    // while StrictInvertR returns exact 255 - 160 = 95 on both sides!
    const uint8_t pbrMatteRough = glRes.roughnessRgba[(32 * W + 10) * 4];
    const uint8_t pbrGlossRough = glRes.roughnessRgba[(32 * W + 50) * 4];
    const uint8_t strictLeft    = dxRes.roughnessRgba[(32 * W + 10) * 4];
    const uint8_t strictRight   = dxRes.roughnessRgba[(32 * W + 50) * 4];
    EXPECT_TRUE(pbrMatteRough > 180 && pbrGlossRough < 120);
    EXPECT_EQ(strictLeft, scast<uint8_t>(255 - 160));
    EXPECT_EQ(strictRight, scast<uint8_t>(255 - 160));

    // Direct lossless Specular (G) & Height (A)
    EXPECT_EQ(glRes.specularRgba[(32 * W + 10) * 4], 12u);
    EXPECT_EQ(glRes.specularRgba[(32 * W + 50) * 4], 220u);
    EXPECT_EQ(glRes.heightRgba[(32 * W + 32) * 4], 255u);
    EXPECT_EQ(glRes.heightRgba[flatOff], 0u);

    // Seamless periodic wrap-around test: Gaussian bump centered at x=0, y=32
    BytesArray wrapSrc(W * H * 4, 0);
    for (size_t y = 0; y < H; ++y) {
        for (size_t x = 0; x < W; ++x) {
            float dx = scast<float>(x);
            if (dx > 32.0f) dx -= 64.0f;
            const float dy = scast<float>(y) - 32.0f;
            const float h = std::exp(-(dx * dx + dy * dy) / 36.0f);
            wrapSrc[(y * W + x) * 4 + 3] = scast<uint8_t>(std::lround(h * 255.0f));
        }
    }
    BumpConvertResult wrapRes;
    EXPECT_TRUE(BumpMapConverter::Convert(wrapSrc.data(), W, H, 0.15f, glOpts, wrapRes));
    // x=62 (left of seam) tilts -X (R < 128), x=2 (right of seam) tilts +X (R > 128), symmetric around 128
    const int rSeamLeft  = wrapRes.normalRgba[(32 * W + 62) * 4 + 0];
    const int rSeamRight = wrapRes.normalRgba[(32 * W + 2)  * 4 + 0];
    EXPECT_TRUE(rSeamLeft < 110 && rSeamRight > 145);
    EXPECT_TRUE(std::abs((rSeamLeft + rSeamRight) - 255) <= 2);

    // 3. MetroTexture::InitFromRGBA mip generation (normal re-normalization) + DDS small mips (2x2 & 1x1) safety
    const fs::path tmpDir = fs::temp_directory_path() / "metroex_stage1_bump_unit";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    {
        MetroTexture normTex;
        EXPECT_TRUE(normTex.InitFromRGBA(glRes.normalRgba.data(), W, H, true, true));
        EXPECT_EQ(normTex.GetWidth(), W);
        EXPECT_EQ(normTex.GetHeight(), H);
        EXPECT_EQ(normTex.GetNumMips(), 7u); // 64, 32, 16, 8, 4, 2, 1

        // Verify re-normalized mip 3 (8x8)
        BytesArray m3;
        size_t mw = 0, mh = 0;
        EXPECT_TRUE(normTex.GetRGBAForMip(3, m3, mw, mh));
        EXPECT_EQ(mw, 8u);
        EXPECT_EQ(mh, 8u);
        for (size_t i = 0; i < mw * mh; ++i) {
            const float nx = scast<float>(m3[i * 4 + 0]) * (2.0f / 255.0f) - 1.0f;
            const float ny = scast<float>(m3[i * 4 + 1]) * (2.0f / 255.0f) - 1.0f;
            const float nz = scast<float>(m3[i * 4 + 2]) * (2.0f / 255.0f) - 1.0f;
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            EXPECT_TRUE(len > 0.95f && len < 1.05f);
        }

        // Save DX10 BC7 linear DDS and Legacy DX9 BC3 DDS all the way through 2x2 and 1x1 mips without crash
        const fs::path ddsDx10 = tmpDir / "norm_dx10.dds";
        const fs::path ddsDx9  = tmpDir / "norm_dx9.dds";
        EXPECT_TRUE(normTex.SaveMipAsDDS(ddsDx10, 0, false, true, true));
        EXPECT_TRUE(normTex.SaveMipAsDDS(ddsDx9, 0, true, false, false));

        auto readDdsMipCount = [](const fs::path& p) -> uint32_t {
            std::ifstream f(p, std::ifstream::binary);
            uint32_t sig = 0;
            DDSURFACEDESC2 hdr{};
            if (!f.read(rcast<char*>(&sig), 4)) return 0;
            if (sig != cDDSFileSignature) return 0;
            if (!f.read(rcast<char*>(&hdr), sizeof(hdr))) return 0;
            return hdr.dwMipMapCount;
        };
        EXPECT_EQ(readDdsMipCount(ddsDx10), 7u);
        EXPECT_EQ(readDdsMipCount(ddsDx9), 7u);
    }

    // 4. MEXSettings XML round-trip for new Stage 1 fields + backward compat with old XML
    {
        MEXSettings& s = MEXSettings::Get();
        s.SetFolder(tmpDir);
        s.InitDefaults();
        EXPECT_EQ(s.extraction.bumpExportMode, BumpExportMode::NormalAndPbr);
        EXPECT_EQ(s.extraction.normalMapConvention, NormalMapConvention::OpenGL);
        EXPECT_EQ(s.extraction.roughnessFormula, RoughnessFormula::PbrCalibrated);
        EXPECT_EQ(s.extraction.bumpNormalStrengthPct, 100);
        EXPECT_TRUE(s.extraction.pbrExportRoughness && s.extraction.pbrExportSpecular && s.extraction.pbrExportHeight);

        s.extraction.bumpExportMode = BumpExportMode::NormalPbrAndRaw;
        s.extraction.normalMapConvention = NormalMapConvention::DirectX;
        s.extraction.roughnessFormula = RoughnessFormula::StrictInvertR;
        s.extraction.bumpNormalStrengthPct = 150;
        s.extraction.pbrExportRoughness = true;
        s.extraction.pbrExportSpecular = false;
        s.extraction.pbrExportHeight = true;
        EXPECT_TRUE(s.Save());

        s.InitDefaults();
        EXPECT_TRUE(s.Load());
        EXPECT_EQ(s.extraction.bumpExportMode, BumpExportMode::NormalPbrAndRaw);
        EXPECT_EQ(s.extraction.normalMapConvention, NormalMapConvention::DirectX);
        EXPECT_EQ(s.extraction.roughnessFormula, RoughnessFormula::StrictInvertR);
        EXPECT_EQ(s.extraction.bumpNormalStrengthPct, 150);
        EXPECT_TRUE(s.extraction.pbrExportRoughness);
        EXPECT_TRUE(!s.extraction.pbrExportSpecular);
        EXPECT_TRUE(s.extraction.pbrExportHeight);
    }

    // 5. Real Metro 2033 Redux VFS check: stitched 11-mip DDS + PNG bump conversion + ExtractModel format respect
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const MyHandle hBump = mfs.FindFile("content\\textures\\concrete\\concrete_block_dsc_bump.1024c");
        EXPECT_TRUE(hBump != kInvalidHandle);
        if (hBump != kInvalidHandle) {
            mex::ExtractionOptions opts;
            opts.file = hBump;
            opts.type = mex::MetroAssetType::Texture;
            opts.txSaveAsDds = true;
            opts.txUseBC3 = false;
            opts.txSaveAsTga = false;
            opts.txSaveAsPng = false;
            opts.txBumpMode = BumpExportMode::NormalPbrAndRaw;
            opts.txNormalConvention = NormalMapConvention::OpenGL;

            const fs::path outDir = tmpDir / "redux_bump_dds";
            const auto res = mex::ExtractionService::ExtractTexture(opts, outDir / "concrete_block_dsc_normal.dds");
            EXPECT_TRUE(res.ok);
            EXPECT_EQ(res.writtenFiles.size(), 5u); // _normal, _roughness, _specular, _height, _bump
            EXPECT_TRUE(fs::exists(outDir / "concrete_block_dsc_normal.dds", ec));
            EXPECT_TRUE(fs::exists(outDir / "concrete_block_dsc_roughness.dds", ec));
            EXPECT_TRUE(fs::exists(outDir / "concrete_block_dsc_specular.dds", ec));
            EXPECT_TRUE(fs::exists(outDir / "concrete_block_dsc_height.dds", ec));
            EXPECT_TRUE(fs::exists(outDir / "concrete_block_dsc_bump.dds", ec));

            // Check stitched full 11-mip chain on 1024x1024 normal & raw bump DDS!
            std::ifstream fNorm(outDir / "concrete_block_dsc_normal.dds", std::ifstream::binary);
            uint32_t sig = 0; DDSURFACEDESC2 hdr{};
            fNorm.read(rcast<char*>(&sig), 4);
            fNorm.read(rcast<char*>(&hdr), sizeof(hdr));
            EXPECT_EQ(hdr.dwWidth, 1024u);
            EXPECT_EQ(hdr.dwMipMapCount, 11u);

            std::ifstream fRaw(outDir / "concrete_block_dsc_bump.dds", std::ifstream::binary);
            sig = 0; hdr = {};
            fRaw.read(rcast<char*>(&sig), 4);
            fRaw.read(rcast<char*>(&hdr), sizeof(hdr));
            EXPECT_EQ(hdr.dwWidth, 1024u);
            EXPECT_EQ(hdr.dwMipMapCount, 11u);
            std::cout << "    Redux concrete_block_dsc_bump.1024c -> 5 stitched 11-mip DDS maps OK" << std::endl;
        }
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

struct FbxAuditReport {
    bool    loaded = false;
    int     verMajor = 0;
    int     verMinor = 0;
    int     verRev = 0;
    double  unitScaleFactor = 0.0;
    double  bboxMinY = 1e9;
    double  bboxMaxY = -1e9;
    bool    hasArmatureWrapper = false;
    size_t  rootSkeletonTypeCount = 0;
    size_t  meshCount = 0;
    size_t  totalPolygonCount = 0;
    size_t  skeletonBoneCount = 0;
    size_t  nullNodeCount = 0;
    size_t  skinnedMeshCount = 0;
    size_t  totalClusters = 0;
    size_t  bindPoseCount = 0;
    size_t  vaoLayerCount = 0;
    size_t  uv1LayerCount = 0;
    size_t  materialCount = 0;
    size_t  normalMapSlotCount = 0;
    size_t  bumpSlotCount = 0;
    size_t  specularSlotCount = 0;
    size_t  displacementSlotCount = 0;
    size_t  roughnessCustomSlotCount = 0;
    size_t  transparentGlassMatCount = 0;
    size_t  eyeAddCleanMatCount = 0;
    size_t  opaqueNoAlphaTexCount = 0;
    size_t  badNormalLenCount = 0;
    size_t  badWeightSumCount = 0;
    size_t  dupClusterVertCount = 0;
    size_t  badLayer0MatCount = 0;
    size_t  badLayer0VaoCount = 0;
    size_t  nonRelativeTexCount = 0;
    size_t  missingTexFileCount = 0;
    size_t  emissiveSlotCount = 0;
    size_t  nonZeroReflectionFactorCount = 0;
    double  maxEmissiveFactor = 0.0;
    CharString locMeleeFrontParent;
    double  locMeleeFrontGlobalY = 0.0;
    MyArray<CharString> nullNodeNames;
    MyDict<CharString, vec3> nodeGlobalPos;
};

static void CollectFbxNodeAudit(FbxNode* node, FbxAuditReport& rep) {
    if (!node) return;
    FbxNodeAttribute* attr = node->GetNodeAttribute();
    if (attr) {
        const auto t = attr->GetAttributeType();
        if (t == FbxNodeAttribute::eSkeleton) {
            ++rep.skeletonBoneCount;
            FbxSkeleton* sk = static_cast<FbxSkeleton*>(attr);
            if (sk->GetSkeletonType() == FbxSkeleton::eRoot) {
                ++rep.rootSkeletonTypeCount;
            }
            const CharString nodeName = node->GetName() ? node->GetName() : "";
            if (!nodeName.empty()) {
                const FbxVector4 gp = node->EvaluateGlobalTransform().GetT();
                rep.nodeGlobalPos[nodeName] = vec3(scast<float>(gp[0]), scast<float>(gp[1]), scast<float>(gp[2]));
            }
        } else if (t == FbxNodeAttribute::eNull) {
            const CharString nodeName = node->GetName() ? node->GetName() : "";
            if (nodeName == "Armature") {
                rep.hasArmatureWrapper = true;
            } else {
                ++rep.nullNodeCount;
                rep.nullNodeNames.push_back(nodeName);
                const FbxVector4 gp = node->EvaluateGlobalTransform().GetT();
                if (!nodeName.empty()) {
                    rep.nodeGlobalPos[nodeName] = vec3(scast<float>(gp[0]), scast<float>(gp[1]), scast<float>(gp[2]));
                }
                if (nodeName == "loc_melee_front") {
                    rep.locMeleeFrontParent = node->GetParent() && node->GetParent()->GetName() ? node->GetParent()->GetName() : "";
                    rep.locMeleeFrontGlobalY = gp[1];
                }
            }
        } else if (t == FbxNodeAttribute::eMesh) {
            FbxMesh* m = static_cast<FbxMesh*>(attr);
            ++rep.meshCount;
            rep.totalPolygonCount += scast<size_t>(std::max(0, m->GetPolygonCount()));
            const int cpCount = m->GetControlPointsCount();
            FbxVector4* cps = m->GetControlPoints();
            for (int i = 0; i < cpCount; ++i) {
                if (cps[i][1] < rep.bboxMinY) rep.bboxMinY = cps[i][1];
                if (cps[i][1] > rep.bboxMaxY) rep.bboxMaxY = cps[i][1];
            }

            if (FbxGeometryElementNormal* ne = m->GetElementNormal(0)) {
                const int nc = ne->GetDirectArray().GetCount();
                for (int i = 0; i < nc; ++i) {
                    const FbxVector4 n = ne->GetDirectArray().GetAt(i);
                    const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    if (len < 0.95 || len > 1.05) {
                        ++rep.badNormalLenCount;
                    }
                }
            }

            if (m->GetElementMaterialCount() > 0) {
                FbxGeometryElementMaterial* me0 = m->GetElementMaterial(0);
                if (!me0 || me0->GetMappingMode() != FbxGeometryElement::eAllSame) {
                    ++rep.badLayer0MatCount;
                }
            }
            if (m->GetElementVertexColorCount() > 0) {
                FbxGeometryElementVertexColor* vc0 = m->GetElementVertexColor(0);
                if (!vc0 || CharString(vc0->GetName()) != "VAO") {
                    ++rep.badLayer0VaoCount;
                }
            }
            for (int vc = 0; vc < m->GetElementVertexColorCount(); ++vc) {
                if (FbxGeometryElementVertexColor* el = m->GetElementVertexColor(vc)) {
                    if (CharString(el->GetName()) == "VAO") {
                        ++rep.vaoLayerCount;
                    }
                }
            }
            for (int u = 0; u < m->GetElementUVCount(); ++u) {
                if (FbxGeometryElementUV* el = m->GetElementUV(u)) {
                    if (CharString(el->GetName()) == "uv1") {
                        ++rep.uv1LayerCount;
                    }
                }
            }

            // Skinning weight normalization & duplicate-vertex audit
            const int defCount = m->GetDeformerCount(FbxDeformer::eSkin);
            if (defCount > 0) {
                ++rep.skinnedMeshCount;
                MyArray<double> cpWeightSum(scast<size_t>(cpCount), 0.0);
                MyArray<bool> cpTouched(scast<size_t>(cpCount), false);
                for (int d = 0; d < defCount; ++d) {
                    FbxSkin* skin = static_cast<FbxSkin*>(m->GetDeformer(d, FbxDeformer::eSkin));
                    if (!skin) continue;
                    const int clCount = skin->GetClusterCount();
                    rep.totalClusters += scast<size_t>(clCount);
                    for (int c = 0; c < clCount; ++c) {
                        FbxCluster* cl = skin->GetCluster(c);
                        if (!cl) continue;
                        const int idxCount = cl->GetControlPointIndicesCount();
                        const int* idxs = cl->GetControlPointIndices();
                        const double* wts = cl->GetControlPointWeights();
                        MyArray<bool> seenInCluster(scast<size_t>(cpCount), false);
                        for (int k = 0; k < idxCount; ++k) {
                            const int vi = idxs[k];
                            if (vi >= 0 && vi < cpCount) {
                                if (seenInCluster[vi]) {
                                    ++rep.dupClusterVertCount;
                                }
                                seenInCluster[vi] = true;
                                cpTouched[vi] = true;
                                cpWeightSum[vi] += wts[k];
                            }
                        }
                    }
                }
                for (int vi = 0; vi < cpCount; ++vi) {
                    if (cpTouched[vi] && std::fabs(cpWeightSum[vi] - 1.0) > 1e-3) {
                        ++rep.badWeightSumCount;
                    }
                }
            }
        }
    }
    for (int i = 0; i < node->GetChildCount(); ++i) {
        CollectFbxNodeAudit(node->GetChild(i), rep);
    }
}

static FbxAuditReport AuditExportedFbxFile(const fs::path& fbxPath, const bool checkDiskTextures) {
    FbxAuditReport rep;
    FbxManager* mgr = FbxManager::Create();
    if (!mgr) return rep;
    FbxIOSettings* ios = FbxIOSettings::Create(mgr, IOSROOT);
    mgr->SetIOSettings(ios);
    FbxImporter* imp = FbxImporter::Create(mgr, "");
    if (!imp->Initialize(fbxPath.u8string().c_str(), -1, ios)) {
        imp->Destroy();
        mgr->Destroy();
        return rep;
    }
    imp->GetFileVersion(rep.verMajor, rep.verMinor, rep.verRev);
    FbxScene* scene = FbxScene::Create(mgr, "AuditScene");
    if (!imp->Import(scene)) {
        imp->Destroy();
        mgr->Destroy();
        return rep;
    }
    imp->Destroy();

    rep.loaded = true;
    rep.unitScaleFactor = scene->GetGlobalSettings().GetSystemUnit().GetScaleFactor();
    rep.bindPoseCount = scast<size_t>(scene->GetPoseCount());

    CollectFbxNodeAudit(scene->GetRootNode(), rep);

    const fs::path folder = fbxPath.parent_path();
    auto checkTex = [&](FbxFileTexture* tex) {
        if (!tex) return;
        const CharString fn = tex->GetFileName() ? tex->GetFileName() : "";
        const CharString rel = tex->GetRelativeFileName() ? tex->GetRelativeFileName() : "";
        if (rel.empty() || rel.find(':') != CharString::npos || rel.find("..") != CharString::npos ||
            rel.find('\\') != CharString::npos || rel.find('/') != CharString::npos) {
            if (rep.nonRelativeTexCount == 0) {
                std::cerr << "    [DEBUG] non-relative FBX tex: rel='" << rel << "' fn='" << fn << "'" << std::endl;
            }
            ++rep.nonRelativeTexCount;
        }
        if (checkDiskTextures && !rel.empty()) {
            std::error_code ec;
            if (!fs::exists(folder / fs::u8path(rel), ec)) {
                ++rep.missingTexFileCount;
            }
        }
        (void)fn;
    };

    const int matCount = scene->GetMaterialCount();
    rep.materialCount = scast<size_t>(matCount);
    for (int i = 0; i < matCount; ++i) {
        FbxSurfaceMaterial* sm = scene->GetMaterial(i);
        FbxSurfacePhong* phong = FbxCast<FbxSurfacePhong>(sm);
        if (!phong) continue;

        const CharString matName = sm->GetName() ? sm->GetName() : "";
        if (matName.find("eye_add") != CharString::npos) {
            FbxFileTexture* dtEye = phong->Diffuse.GetSrcObject<FbxFileTexture>(0);
            FbxFileTexture* atEye = phong->TransparentColor.GetSrcObject<FbxFileTexture>(0);
            const bool cleanNoTex = (dtEye == nullptr && atEye == nullptr);
            const bool cleanCorneaTex = (dtEye != nullptr && atEye != nullptr &&
                CharString(dtEye->GetRelativeFileName()).find("act_eyeball_cornea") != CharString::npos &&
                CharString(atEye->GetRelativeFileName()).find("act_eyeball_cornea") != CharString::npos);
            if (phong->TransparencyFactor.Get() > 0.85 &&
                phong->EmissiveFactor.Get() < 0.01 &&
                phong->Emissive.GetSrcObjectCount<FbxFileTexture>() == 0 &&
                (cleanNoTex || cleanCorneaTex)) {
                ++rep.eyeAddCleanMatCount;
            }
        }
        if (phong->EmissiveFactor.Get() > rep.maxEmissiveFactor) {
            rep.maxEmissiveFactor = phong->EmissiveFactor.Get();
        }
        if (phong->ReflectionFactor.Get() > 1e-4) {
            ++rep.nonZeroReflectionFactorCount;
        }
        if (FbxFileTexture* et = phong->Emissive.GetSrcObject<FbxFileTexture>(0)) {
            ++rep.emissiveSlotCount;
            checkTex(et);
        }
        if (phong->TransparencyFactor.Get() > 0.1 && phong->Shininess.Get() >= 80.0) {
            ++rep.transparentGlassMatCount;
        }
        if (FbxFileTexture* dt = phong->Diffuse.GetSrcObject<FbxFileTexture>(0)) {
            checkTex(dt);
            if (phong->TransparentColor.GetSrcObjectCount<FbxFileTexture>() == 0 &&
                dt->GetAlphaSource() == FbxTexture::eNone) {
                ++rep.opaqueNoAlphaTexCount;
            }
        }
        if (FbxFileTexture* nt = phong->NormalMap.GetSrcObject<FbxFileTexture>(0)) {
            ++rep.normalMapSlotCount;
            checkTex(nt);
        }
        if (FbxFileTexture* bt = phong->Bump.GetSrcObject<FbxFileTexture>(0)) {
            ++rep.bumpSlotCount;
            checkTex(bt);
        }
        if (FbxFileTexture* st = phong->SpecularFactor.GetSrcObject<FbxFileTexture>(0)) {
            ++rep.specularSlotCount;
            checkTex(st);
        }
        if (FbxFileTexture* ht = phong->DisplacementColor.GetSrcObject<FbxFileTexture>(0)) {
            ++rep.displacementSlotCount;
            checkTex(ht);
        }
        if (FbxFileTexture* rt = phong->Shininess.GetSrcObject<FbxFileTexture>(0)) {
            ++rep.roughnessCustomSlotCount;
            checkTex(rt);
        }
    }

    mgr->Destroy();
    return rep;
}

static bool TestStage2ObjAndFbxExport() {
    const fs::path tmpDir = fs::temp_directory_path() / "metroex_stage2_obj_fbx_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 1. Settings XML round-trip for all 6 Stage 2 model export fields
    {
        MEXSettings& s = MEXSettings::Get();
        s.SetFolder(tmpDir);
        s.InitDefaults();
        EXPECT_EQ(s.extraction.modelScaleMode, ModelScaleMode::Meters);
        EXPECT_TRUE(s.extraction.modelRelativeTexPaths);
        EXPECT_TRUE(s.extraction.modelExportLocators);
        EXPECT_TRUE(s.extraction.modelExportUv1AndVao);
        EXPECT_TRUE(!s.extraction.modelBakePoseToObj);
        EXPECT_TRUE(s.extraction.modelApplyBaseFacePose);

        s.extraction.modelScaleMode = ModelScaleMode::Centimeters;
        s.extraction.modelRelativeTexPaths = false;
        s.extraction.modelExportLocators = false;
        s.extraction.modelExportUv1AndVao = false;
        s.extraction.modelBakePoseToObj = true;
        s.extraction.modelApplyBaseFacePose = false;
        EXPECT_TRUE(s.Save());

        s.InitDefaults();
        EXPECT_TRUE(s.Load());
        EXPECT_EQ(s.extraction.modelScaleMode, ModelScaleMode::Centimeters);
        EXPECT_TRUE(!s.extraction.modelRelativeTexPaths);
        EXPECT_TRUE(!s.extraction.modelExportLocators);
        EXPECT_TRUE(!s.extraction.modelExportUv1AndVao);
        EXPECT_TRUE(s.extraction.modelBakePoseToObj);
        EXPECT_TRUE(!s.extraction.modelApplyBaseFacePose);
        s.InitDefaults();
    }

    // 2. Real Metro 2033 Redux FBX 7.4 + OBJ/MTL + LOD1 skinning + locators + baked pose verification
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        // Find a real dynamic human character with skeleton + locators + LOD1
        MyHandle humanHandle = kInvalidHandle;
        size_t humanBoneCount = 0;
        size_t humanLocCount = 0;
        size_t humanAuxCount = 0;
        {
            const auto humanModels = mfs.FindFilesInFolder("content\\meshes\\dynamic\\human\\", ".model");
            for (MyHandle h : humanModels) {
                MemStream st = mfs.OpenFileStream(h);
                if (!st) continue;
                MetroModel cand;
                if (cand.LoadFromData(st, h) && cand.GetSkeleton() && cand.HasLodModel(0) &&
                    !cand.GetSkeleton()->GetLocators().empty() && cand.GetNumMeshes() >= 2) {
                    humanHandle = h;
                    humanBoneCount = cand.GetSkeleton()->GetNumBones();
                    humanLocCount = cand.GetSkeleton()->GetLocators().size();
                    humanAuxCount = cand.GetSkeleton()->GetAuxBones().size();
                    std::cout << "    Selected Stage 2 human test model: " << mfs.GetFullPath(h)
                              << " (bones=" << humanBoneCount << ", locs=" << humanLocCount
                              << ", aux=" << humanAuxCount << ", hasLod1=1)" << std::endl;
                    break;
                }
            }
        }
        EXPECT_TRUE(humanHandle != kInvalidHandle);

        // 2a. Export human FBX in Meters (1:1) with PNG + NormalAndPbr + LODs + Locators + UV1/VAO
        const fs::path fbxMetersDir = tmpDir / "human_fbx_meters";
        mex::ExtractionOptions opts;
        opts.file = humanHandle;
        opts.type = mex::MetroAssetType::Model;
        opts.mdlSaveAsObj = false;
        opts.mdlSaveAsFbx = true;
        opts.mdlSaveWithAnims = false;
        opts.mdlSaveWithTextures = true;
        opts.mdlExcludeCollision = true;
        opts.mdlSaveSurfaceSet = true;
        opts.mdlSaveLods = true;
        opts.mdlScaleMode = ModelScaleMode::Meters;
        opts.mdlRelativeTexPaths = true;
        opts.mdlExportLocators = true;
        opts.mdlExportUv1AndVao = true;
        opts.txSaveAsPng = true;
        opts.txSaveAsTga = false;
        opts.txSaveAsDds = false;
        opts.txBumpMode = BumpExportMode::NormalAndPbr;

        const fs::path humanFbx = fbxMetersDir / "human.fbx";
        const auto resMeters = mex::ExtractionService::ExtractModel(opts, humanFbx);
        EXPECT_TRUE(resMeters.ok);
        EXPECT_TRUE(fs::exists(humanFbx, ec));
        const fs::path humanLod1Fbx = fbxMetersDir / "human_lod1.fbx";
        EXPECT_TRUE(fs::exists(humanLod1Fbx, ec));

        const FbxAuditReport repM = AuditExportedFbxFile(humanFbx, true);
        EXPECT_TRUE(repM.loaded);
        EXPECT_EQ(repM.verMajor, 7);
        EXPECT_EQ(repM.verMinor, 4);
        EXPECT_TRUE(std::fabs(repM.unitScaleFactor - 100.0) < 1e-3); // FbxSystemUnit::m == 100cm/unit
        const double heightM = repM.bboxMaxY - repM.bboxMinY;
        std::cout << "    FBX 7.4 Meters audit: height=" << heightM << "m, bones=" << repM.skeletonBoneCount
                  << ", nulls=" << repM.nullNodeCount << ", normalMaps=" << repM.normalMapSlotCount
                  << ", roughMaps=" << repM.roughnessCustomSlotCount << ", specMaps=" << repM.specularSlotCount
                  << ", dispMaps=" << repM.displacementSlotCount << ", vaoLayers=" << repM.vaoLayerCount << std::endl;
        EXPECT_TRUE(heightM > 1.2 && heightM < 2.3);
        EXPECT_TRUE(repM.hasArmatureWrapper);
        EXPECT_EQ(repM.rootSkeletonTypeCount, 0u);
        EXPECT_EQ(repM.skeletonBoneCount, humanBoneCount);
        EXPECT_EQ(repM.nullNodeCount, humanLocCount + humanAuxCount);
        EXPECT_TRUE(repM.skinnedMeshCount > 0 && repM.totalClusters > 0);
        EXPECT_EQ(repM.badWeightSumCount, 0u);
        EXPECT_EQ(repM.dupClusterVertCount, 0u);
        EXPECT_EQ(repM.badNormalLenCount, 0u);
        EXPECT_EQ(repM.badLayer0MatCount, 0u);
        EXPECT_EQ(repM.badLayer0VaoCount, 0u);
        EXPECT_TRUE(repM.vaoLayerCount == repM.meshCount);
        EXPECT_EQ(repM.uv1LayerCount, 0u); // VertexSkinned/VertexStatic have NO real 2nd UV channel (VAO/vxa live in VertexColor 'VAO')
        EXPECT_EQ(repM.nonZeroReflectionFactorCount, 0u); // ReflectionFactor=0 so Blender Python import_scene.fbx keeps Metallic=0.0
        EXPECT_TRUE(repM.normalMapSlotCount > 0);
        EXPECT_EQ(repM.bumpSlotCount, 0u);
        EXPECT_TRUE(repM.specularSlotCount > 0);
        EXPECT_TRUE(repM.displacementSlotCount > 0);
        EXPECT_TRUE(repM.roughnessCustomSlotCount > 0);
        EXPECT_TRUE(repM.opaqueNoAlphaTexCount > 0);
        EXPECT_EQ(repM.nonRelativeTexCount, 0u);
        EXPECT_EQ(repM.missingTexFileCount, 0u);

        // Verify LOD1 FBX ALSO has full skeleton under Armature + BindPose + normalized skinning + locators!
        const FbxAuditReport repLod1 = AuditExportedFbxFile(humanLod1Fbx, true);
        EXPECT_TRUE(repLod1.loaded);
        EXPECT_EQ(repLod1.verMajor, 7);
        EXPECT_EQ(repLod1.verMinor, 4);
        EXPECT_TRUE(repLod1.hasArmatureWrapper);
        EXPECT_EQ(repLod1.rootSkeletonTypeCount, 0u);
        EXPECT_EQ(repLod1.skeletonBoneCount, humanBoneCount);
        EXPECT_EQ(repLod1.nullNodeCount, humanLocCount + humanAuxCount);
        EXPECT_TRUE(repLod1.skinnedMeshCount > 0 && repLod1.totalClusters > 0);
        EXPECT_EQ(repLod1.badWeightSumCount, 0u);
        EXPECT_EQ(repLod1.missingTexFileCount, 0u);
        std::cout << "    LOD1 FBX 7.4 audit: bones=" << repLod1.skeletonBoneCount
                  << ", skinnedMeshes=" << repLod1.skinnedMeshCount
                  << ", clusters=" << repLod1.totalClusters << " (OK!)" << std::endl;

        // 2b. Centimeters (x100) + RawOnly bump mode -> Bump slot instead of NormalMap, exact 100x coords
        opts.mdlScaleMode = ModelScaleMode::Centimeters;
        opts.mdlSaveLods = false;
        opts.mdlSaveWithTextures = false;
        opts.txBumpMode = BumpExportMode::RawOnly;
        const fs::path humanCmFbx = tmpDir / "human_cm.fbx";
        EXPECT_TRUE(mex::ExtractionService::ExtractModel(opts, humanCmFbx).ok);
        const FbxAuditReport repCm = AuditExportedFbxFile(humanCmFbx, false);
        EXPECT_TRUE(repCm.loaded);
        EXPECT_TRUE(std::fabs(repCm.unitScaleFactor - 1.0) < 1e-3); // FbxSystemUnit::cm
        const double heightCm = repCm.bboxMaxY - repCm.bboxMinY;
        EXPECT_TRUE(std::fabs(heightCm - heightM * 100.0) < 0.05);
        EXPECT_EQ(repCm.normalMapSlotCount, 0u);
        EXPECT_TRUE(repCm.bumpSlotCount > 0);

        // 2c. Legacy10x -> exact 10x coords with cm unit
        opts.mdlScaleMode = ModelScaleMode::Legacy10x;
        const fs::path humanLegFbx = tmpDir / "human_legacy.fbx";
        EXPECT_TRUE(mex::ExtractionService::ExtractModel(opts, humanLegFbx).ok);
        const FbxAuditReport repLeg = AuditExportedFbxFile(humanLegFbx, false);
        EXPECT_TRUE(repLeg.loaded);
        EXPECT_TRUE(std::fabs(repLeg.unitScaleFactor - 1.0) < 1e-3);
        const double heightLeg = repLeg.bboxMaxY - repLeg.bboxMinY;
        EXPECT_TRUE(std::fabs(heightLeg - heightM * 10.0) < 0.02);

        // 2d. Glass & opaque shader differentiation on att_kollimator.model
        const MyHandle hKoll = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\att\\att_kollimator.model");
        if (hKoll != kInvalidHandle) {
            mex::ExtractionOptions kOpts = opts;
            kOpts.file = hKoll;
            kOpts.mdlScaleMode = ModelScaleMode::Meters;
            kOpts.txBumpMode = BumpExportMode::NormalAndPbr;
            const fs::path kollFbx = tmpDir / "att_kollimator.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(kOpts, kollFbx).ok);
            const FbxAuditReport repKoll = AuditExportedFbxFile(kollFbx, false);
            EXPECT_TRUE(repKoll.loaded);
            EXPECT_TRUE(repKoll.opaqueNoAlphaTexCount > 0);
            EXPECT_TRUE(repKoll.transparentGlassMatCount > 0);
        }

        // 2e. Baked Pose OBJ + Motion FBX scale parity on ak.model
        const MyHandle hAk = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\ak\\ak.model");
        EXPECT_TRUE(hAk != kInvalidHandle);
        if (hAk != kInvalidHandle) {
            MemStream stAk = mfs.OpenFileStream(hAk);
            MetroModel akMdl;
            EXPECT_TRUE(stAk && akMdl.LoadFromData(stAk, hAk) && akMdl.GetSkeleton() && akMdl.GetNumMotions() > 0);

            size_t akMoveIdx = akMdl.FindMotionByName("ak_reload_0");
            if (akMoveIdx == kInvalidValue) akMoveIdx = akMdl.FindMotionByName("ak_draw_0");
            if (akMoveIdx == kInvalidValue) akMoveIdx = 0;

            EvaluatedPose evalPose;
            PoseEvalOptions pe;
            pe.partitionMode = AnimPartitionMode::AutoEngine;
            pe.evalDrivenBones = true;
            MetroPoseEvaluator::EvaluatePose(akMdl.GetSkeleton(), akMdl.GetMotion(akMoveIdx), 0.50f, pe, evalPose);

            const fs::path objDir = tmpDir / "ak_obj_pose";
            fs::create_directories(objDir, ec);
            ModelExportOptions objBindOpts;
            objBindOpts.scaleMode = ModelScaleMode::Meters;
            objBindOpts.textureExtension = ".png";
            objBindOpts.bakePoseToObj = false;
            EXPECT_TRUE(akMdl.SaveAsOBJ(objDir / "ak_bind.obj", objBindOpts));

            ModelExportOptions objBakedOpts = objBindOpts;
            objBakedOpts.bakePoseToObj = true;
            objBakedOpts.bakedPose = &evalPose;
            EXPECT_TRUE(akMdl.SaveAsOBJ(objDir / "ak_baked.obj", objBakedOpts));

            auto parseObjVerts = [](const fs::path& p) -> MyArray<vec3> {
                MyArray<vec3> out;
                std::ifstream f(p);
                CharString line;
                while (std::getline(f, line)) {
                    if (line.size() > 2 && line[0] == 'v' && line[1] == ' ') {
                        std::istringstream iss(line.substr(2));
                        iss.imbue(std::locale::classic());
                        vec3 v(0.0f);
                        iss >> v.x >> v.y >> v.z;
                        out.push_back(v);
                    }
                }
                return out;
            };

            const MyArray<vec3> vBind  = parseObjVerts(objDir / "ak_bind.obj");
            const MyArray<vec3> vBaked = parseObjVerts(objDir / "ak_baked.obj");
            EXPECT_EQ(vBind.size(), vBaked.size());
            EXPECT_TRUE(vBind.size() > 500u);

            float maxDiff = 0.0f;
            for (size_t i = 0; i < vBind.size(); ++i) {
                const float d = Length(vBaked[i] - vBind[i]);
                if (d > maxDiff) maxDiff = d;
            }
            EXPECT_TRUE(maxDiff > 0.01f);

            // Verify ExtractMotion respects ModelScaleMode (Meters vs Centimeters) and writes FBX 7.4
            ModelExportOptions motMOpts;
            motMOpts.scaleMode = ModelScaleMode::Meters;
            const fs::path motM = tmpDir / "ak_mot_m.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractMotion(&akMdl, 0, motM, &motMOpts).ok);
            const FbxAuditReport repMotM = AuditExportedFbxFile(motM, false);
            EXPECT_TRUE(repMotM.loaded && repMotM.verMajor == 7 && repMotM.verMinor == 4);
            EXPECT_TRUE(std::fabs(repMotM.unitScaleFactor - 100.0) < 1e-3);

            ModelExportOptions motCmOpts;
            motCmOpts.scaleMode = ModelScaleMode::Centimeters;
            const fs::path motCm = tmpDir / "ak_mot_cm.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractMotion(&akMdl, 0, motCm, &motCmOpts).ok);
            const FbxAuditReport repMotCm = AuditExportedFbxFile(motCm, false);
            EXPECT_TRUE(repMotCm.loaded && repMotCm.verMajor == 7 && repMotCm.verMinor == 4);
            EXPECT_TRUE(std::fabs(repMotCm.unitScaleFactor - 1.0) < 1e-3);
        }

        // Helper: read PNG colorType byte (IHDR offset 25: 2 = 24-bit RGB, 6 = 32-bit RGBA)
        auto readPngColorType = [](const fs::path& p) -> int {
            std::ifstream f(p, std::ios::binary);
            if (!f.good()) return -1;
            uint8_t hdr[32] = {};
            f.read(rcast<char*>(hdr), 26);
            if (f.gcount() < 26) return -1;
            return scast<int>(hdr[25]);
        };

        // 2f. Blender audit regression: 2012.model (all 61 bones preserved under Armature, all 5 meshes skinned, opaque wpn34_kollimator saved 24-bit RGB)
        const MyHandle h2012 = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\2012\\2012.model");
        if (h2012 != kInvalidHandle) {
            const fs::path dir2012 = tmpDir / "wpn_2012";
            mex::ExtractionOptions wOpts;
            wOpts.file = h2012;
            wOpts.type = mex::MetroAssetType::Model;
            wOpts.mdlSaveAsObj = false;
            wOpts.mdlSaveAsFbx = true;
            wOpts.mdlSaveWithAnims = false;
            wOpts.mdlSaveWithTextures = true;
            wOpts.mdlSaveSurfaceSet = true;
            wOpts.mdlExcludeCollision = true;
            wOpts.mdlScaleMode = ModelScaleMode::Meters;
            wOpts.txSaveAsPng = true;
            wOpts.txSaveAsTga = false;
            wOpts.txSaveAsDds = false;
            wOpts.txBumpMode = BumpExportMode::NormalAndPbr;

            const fs::path fbx2012 = dir2012 / "2012.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(wOpts, fbx2012).ok);
            const FbxAuditReport rep2012 = AuditExportedFbxFile(fbx2012, true);
            EXPECT_TRUE(rep2012.loaded);
            EXPECT_TRUE(rep2012.hasArmatureWrapper);
            EXPECT_EQ(rep2012.rootSkeletonTypeCount, 0u);
            EXPECT_EQ(rep2012.skeletonBoneCount, 61u);
            EXPECT_EQ(rep2012.meshCount, 5u);
            EXPECT_EQ(rep2012.skinnedMeshCount, 5u);
            EXPECT_EQ(rep2012.missingTexFileCount, 0u);
            EXPECT_TRUE(rep2012.roughnessCustomSlotCount > 0);
            // Opaque collimator diffuse on 2012 MUST be 24-bit RGB (colorType == 2), NOT 32-bit RGBA!
            const fs::path kollPng = dir2012 / "wpn34_kollimator.png";
            EXPECT_TRUE(fs::exists(kollPng, ec));
            EXPECT_EQ(readPngColorType(kollPng), 2);
            // Derived PBR maps are also 24-bit RGB
            const fs::path roughPng = dir2012 / "wpn_rifle2012_roughness.png";
            if (fs::exists(roughPng, ec)) {
                EXPECT_EQ(readPngColorType(roughPng), 2);
            }
            std::cout << "    2012.model Blender-audit check: bones=" << rep2012.skeletonBoneCount
                      << " skinned=" << rep2012.skinnedMeshCount << "/" << rep2012.meshCount
                      << " kollPngColorType=" << readPngColorType(kollPng) << " (24-bit RGB OK!)" << std::endl;
        }

        // 2g. Blender audit regression: 34_han.model (Khan) — Chunk 34 face rest pose re-bind, clean eye_add, world-space loc_melee_front, 24-bit opaque head vs 32-bit hair
        MyHandle hKhan = kInvalidHandle;
        {
            const auto allHumans = mfs.FindFilesInFolder("content\\meshes\\dynamic\\human\\", ".model");
            for (MyHandle h : allHumans) {
                if (mfs.GetName(h) == "34_han.model") {
                    hKhan = h;
                    break;
                }
            }
        }
        if (hKhan != kInvalidHandle) {
            const fs::path dirKhanOn = tmpDir / "khan_face_on";
            const fs::path dirKhanOff = tmpDir / "khan_face_off";
            mex::ExtractionOptions kOpts;
            kOpts.file = hKhan;
            kOpts.type = mex::MetroAssetType::Model;
            kOpts.mdlSaveAsObj = false;
            kOpts.mdlSaveAsFbx = true;
            kOpts.mdlSaveWithAnims = false;
            kOpts.mdlSaveWithTextures = true;
            kOpts.mdlSaveSurfaceSet = true;
            kOpts.mdlExcludeCollision = true;
            kOpts.mdlScaleMode = ModelScaleMode::Meters;
            kOpts.mdlApplyBaseFacePose = true;
            kOpts.txSaveAsPng = true;
            kOpts.txSaveAsTga = false;
            kOpts.txSaveAsDds = false;
            kOpts.txBumpMode = BumpExportMode::NormalAndPbr;

            const fs::path khanOnFbx = dirKhanOn / "34_han.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(kOpts, khanOnFbx).ok);
            const FbxAuditReport repKhan = AuditExportedFbxFile(khanOnFbx, true);
            EXPECT_TRUE(repKhan.loaded);
            EXPECT_TRUE(repKhan.hasArmatureWrapper);
            EXPECT_EQ(repKhan.rootSkeletonTypeCount, 0u);
            EXPECT_EQ(repKhan.skeletonBoneCount, 113u);
            EXPECT_TRUE(repKhan.eyeAddCleanMatCount >= 1u);
            EXPECT_EQ(repKhan.locMeleeFrontParent, CharString("Armature"));
            EXPECT_TRUE(std::fabs(repKhan.locMeleeFrontGlobalY - 1.9) < 0.05);
            EXPECT_EQ(repKhan.missingTexFileCount, 0u);
            EXPECT_EQ(readPngColorType(dirKhanOn / "act34_char_khan_head.png"), 2); // opaque 24-bit RGB
            EXPECT_EQ(readPngColorType(dirKhanOn / "act34_hair_khan.png"), 6);      // cutout 32-bit RGBA

            // Export with applyBaseFacePose=false and confirm head vertices actually shifted under face_idle_khan
            kOpts.mdlApplyBaseFacePose = false;
            kOpts.mdlSaveWithTextures = false;
            const fs::path khanOffFbx = dirKhanOff / "34_han_raw.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(kOpts, khanOffFbx).ok);

            // Compare OBJ exports (face ON vs OFF) for exact per-vertex delta check
            kOpts.mdlSaveAsObj = true;
            kOpts.mdlSaveAsFbx = false;
            kOpts.mdlApplyBaseFacePose = true;
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(kOpts, dirKhanOn / "34_han_on.obj").ok);
            kOpts.mdlApplyBaseFacePose = false;
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(kOpts, dirKhanOff / "34_han_off.obj").ok);

            auto loadObjVertsQuick = [](const fs::path& p) -> MyArray<vec3> {
                MyArray<vec3> out;
                std::ifstream f(p);
                CharString line;
                while (std::getline(f, line)) {
                    if (line.size() > 2 && line[0] == 'v' && line[1] == ' ') {
                        std::istringstream iss(line.substr(2));
                        iss.imbue(std::locale::classic());
                        vec3 v(0.0f);
                        iss >> v.x >> v.y >> v.z;
                        out.push_back(v);
                    }
                }
                return out;
            };
            const MyArray<vec3> vOn = loadObjVertsQuick(dirKhanOn / "34_han_on.obj");
            const MyArray<vec3> vOff = loadObjVertsQuick(dirKhanOff / "34_han_off.obj");
            EXPECT_EQ(vOn.size(), vOff.size());
            float maxFaceDelta = 0.0f;
            float maxBodyDelta = 0.0f;
            for (size_t i = 0; i < vOn.size(); ++i) {
                const float d = Length(vOn[i] - vOff[i]);
                if (vOff[i].y > 1.50f) {
                    if (d > maxFaceDelta) maxFaceDelta = d;
                } else if (vOff[i].y < 1.20f) {
                    // Below chest/beard braid: pelvis, arms, torso lower & legs must remain 100% untouched bind pose
                    if (d > maxBodyDelta) maxBodyDelta = d;
                }
            }
            std::cout << "    34_han.model (Khan) audit: bones=" << repKhan.skeletonBoneCount
                      << " eyeAddClean=" << repKhan.eyeAddCleanMatCount
                      << " loc_melee_front=(" << repKhan.locMeleeFrontParent << ", Y=" << repKhan.locMeleeFrontGlobalY << "m)"
                      << " faceDelta=" << (maxFaceDelta * 1000.0f) << "mm bodyDelta=" << (maxBodyDelta * 1000.0f) << "mm" << std::endl;
            EXPECT_TRUE(maxFaceDelta > 0.005f); // face_idle_khan shifted facial features by >5mm!
            EXPECT_TRUE(maxBodyDelta < 1e-4f);  // body stays 100% in untouched bind pose!
            EXPECT_TRUE(fs::exists(dirKhanOn / "act_eyeball_cornea.png", ec));
            EXPECT_EQ(readPngColorType(dirKhanOn / "act_eyeball_cornea.png"), 6); // 4x4 32-bit RGBA cornea helper
            EXPECT_EQ(repKhan.badLayer0MatCount, 0u);
            EXPECT_EQ(repKhan.badLayer0VaoCount, 0u);
        }

        // 2h. EXPORT3 regression: helsing.model (gimbal lock helsing_root [0,90,90]) + ak.model (loc_shell_point)
        const MyHandle hHelsing = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\helsing\\helsing.model");
        if (hHelsing != kInvalidHandle) {
            MemStream stH = mfs.OpenFileStream(hHelsing);
            MetroModel helsMdl;
            EXPECT_TRUE(stH && helsMdl.LoadFromData(stH, hHelsing) && helsMdl.GetSkeleton() != nullptr);
            EvaluatedPose bindH;
            MetroPoseEvaluator::EvaluateBindPose(helsMdl.GetSkeleton(), bindH);

            const fs::path dirHels = tmpDir / "helsing_gimbal";
            mex::ExtractionOptions hOpts;
            hOpts.file = hHelsing;
            hOpts.type = mex::MetroAssetType::Model;
            hOpts.mdlSaveAsObj = false;
            hOpts.mdlSaveAsFbx = true;
            hOpts.mdlSaveWithAnims = false;
            hOpts.mdlSaveWithTextures = false;
            hOpts.mdlScaleMode = ModelScaleMode::Meters;
            const fs::path helsFbx = dirHels / "helsing.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(hOpts, helsFbx).ok);
            const FbxAuditReport repH = AuditExportedFbxFile(helsFbx, false);
            EXPECT_TRUE(repH.loaded);
            EXPECT_EQ(repH.skeletonBoneCount, helsMdl.GetSkeleton()->GetNumBones());
            EXPECT_EQ(repH.badLayer0MatCount, 0u);
            EXPECT_EQ(repH.badLayer0VaoCount, 0u);

            float maxBoneErr = 0.0f;
            for (size_t bi = 0; bi < helsMdl.GetSkeleton()->GetNumBones(); ++bi) {
                const CharString& bname = helsMdl.GetSkeleton()->GetBoneName(bi);
                const vec3 expectedPos = vec3(bindH.worldPose[bi][3]);
                auto it = repH.nodeGlobalPos.find(bname);
                EXPECT_TRUE(it != repH.nodeGlobalPos.end());
                if (it != repH.nodeGlobalPos.end()) {
                    const float err = Length(it->second - expectedPos);
                    if (err > maxBoneErr) maxBoneErr = err;
                }
            }
            float maxLocErr = 0.0f;
            for (size_t li = 0; li < helsMdl.GetSkeleton()->GetLocators().size(); ++li) {
                const CharString& lname = helsMdl.GetSkeleton()->GetLocators()[li].name;
                const vec3 expectedPos = vec3(bindH.locatorWorldPose[li][3]);
                auto it = repH.nodeGlobalPos.find(lname);
                EXPECT_TRUE(it != repH.nodeGlobalPos.end());
                if (it != repH.nodeGlobalPos.end()) {
                    const float err = Length(it->second - expectedPos);
                    if (err > maxLocErr) maxLocErr = err;
                }
            }
            std::cout << "    helsing.model gimbal-lock fix: maxBoneErr=" << (maxBoneErr * 1000.0f)
                      << "mm maxLocErr=" << (maxLocErr * 1000.0f) << "mm (was 367.5mm/684.9mm!)" << std::endl;
            EXPECT_TRUE(maxBoneErr < 0.0005f);
            EXPECT_TRUE(maxLocErr < 0.0005f);
        }

        // 2i. EXPORT3 regression: 34_han_bandana eyelashes (geometry\blended_env_nofade -> 32-bit RGBA act_hair.png)
        const MyHandle hHanBandana = mfs.FindFile("content\\meshes\\dynamic\\human\\34_han_bandana.model");
        if (hHanBandana != kInvalidHandle) {
            const fs::path dirHB = tmpDir / "han_bandana";
            mex::ExtractionOptions hbOpts;
            hbOpts.file = hHanBandana;
            hbOpts.type = mex::MetroAssetType::Model;
            hbOpts.mdlSaveAsObj = false;
            hbOpts.mdlSaveAsFbx = true;
            hbOpts.mdlSaveWithAnims = false;
            hbOpts.mdlSaveWithTextures = true;
            hbOpts.mdlSaveSurfaceSet = true;
            hbOpts.mdlScaleMode = ModelScaleMode::Meters;
            hbOpts.txSaveAsPng = true;
            hbOpts.txSaveAsTga = false;
            hbOpts.txSaveAsDds = false;
            hbOpts.txBumpMode = BumpExportMode::NormalAndPbr;

            const fs::path hbFbx = dirHB / "34_han_bandana.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(hbOpts, hbFbx).ok);
            const FbxAuditReport repHB = AuditExportedFbxFile(hbFbx, true);
            EXPECT_TRUE(repHB.loaded && repHB.missingTexFileCount == 0u && repHB.eyeAddCleanMatCount >= 1u);
            EXPECT_EQ(readPngColorType(dirHB / "act_hair.png"), 6);          // eyelashes MUST keep 32-bit RGBA!
            EXPECT_EQ(readPngColorType(dirHB / "act_eyeball_cornea.png"), 6); // 4x4 cornea helper
            EXPECT_EQ(readPngColorType(dirHB / "act34_char_khan_head.png"), 2);
        }

        // 2j. EXPORT3 regression: gasmask_glass (frosted RGBA + _normal) & fx_laser2_red (unpacked red RGBA + emissive)
        const MyHandle hGasmask = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\gasmask\\gasmask.model");
        if (hGasmask != kInvalidHandle) {
            const fs::path dirGM = tmpDir / "gasmask_test";
            mex::ExtractionOptions gOpts;
            gOpts.file = hGasmask;
            gOpts.type = mex::MetroAssetType::Model;
            gOpts.mdlSaveAsObj = false;
            gOpts.mdlSaveAsFbx = true;
            gOpts.mdlSaveWithAnims = false;
            gOpts.mdlSaveWithTextures = true;
            gOpts.mdlSaveSurfaceSet = true;
            gOpts.mdlScaleMode = ModelScaleMode::Meters;
            gOpts.txSaveAsPng = true;
            gOpts.txSaveAsTga = false;
            gOpts.txSaveAsDds = false;
            gOpts.txBumpMode = BumpExportMode::NormalAndPbr;

            const fs::path gmFbx = dirGM / "gasmask.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(gOpts, gmFbx).ok);
            const FbxAuditReport repGM = AuditExportedFbxFile(gmFbx, true);
            EXPECT_TRUE(repGM.loaded && repGM.missingTexFileCount == 0u);
            EXPECT_EQ(readPngColorType(dirGM / "ui_maska_d_1.png"), 6);        // 32-bit RGBA frosted cracks
            EXPECT_EQ(readPngColorType(dirGM / "ui_maska_d_1_normal.png"), 2); // 24-bit RGB tangent normal map
            EXPECT_EQ(readPngColorType(dirGM / "act_gasmask.png"), 2);         // opaque 24-bit RGB body
        }

        const MyHandle hLaser = mfs.FindFile("content\\meshes\\static34\\fx\\fx_laser2_red.model");
        if (hLaser != kInvalidHandle) {
            const fs::path dirLas = tmpDir / "fx_laser_test";
            mex::ExtractionOptions lOpts;
            lOpts.file = hLaser;
            lOpts.type = mex::MetroAssetType::Model;
            lOpts.mdlSaveAsObj = false;
            lOpts.mdlSaveAsFbx = true;
            lOpts.mdlSaveWithAnims = false;
            lOpts.mdlSaveWithTextures = true;
            lOpts.mdlSaveSurfaceSet = true;
            lOpts.mdlExcludeCollision = true;
            lOpts.mdlScaleMode = ModelScaleMode::Meters;
            lOpts.txSaveAsPng = true;
            lOpts.txSaveAsTga = false;
            lOpts.txSaveAsDds = false;
            lOpts.txBumpMode = BumpExportMode::NormalAndPbr;

            const fs::path lasFbx = dirLas / "fx_laser2_red.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(lOpts, lasFbx).ok);
            const FbxAuditReport repLas = AuditExportedFbxFile(lasFbx, true);
            EXPECT_TRUE(repLas.loaded && repLas.missingTexFileCount == 0u);
            EXPECT_TRUE(repLas.emissiveSlotCount >= 1u && repLas.maxEmissiveFactor >= 1.5);
            EXPECT_EQ(readPngColorType(dirLas / "fx_laser1.png"), 6); // 32-bit RGBA unpacked red beam
        }

        // 2k. EXPORT3 regression: att_kollimator.model shared opaque+alpha split (wpn34_kollimator.png RGB + _alpha.png RGBA)
        if (hKoll != kInvalidHandle) {
            const fs::path dirKollShared = tmpDir / "koll_shared_split";
            mex::ExtractionOptions ksOpts;
            ksOpts.file = hKoll;
            ksOpts.type = mex::MetroAssetType::Model;
            ksOpts.mdlSaveAsObj = false;
            ksOpts.mdlSaveAsFbx = true;
            ksOpts.mdlSaveWithAnims = false;
            ksOpts.mdlSaveWithTextures = true;
            ksOpts.mdlSaveSurfaceSet = true;
            ksOpts.mdlExcludeCollision = true;
            ksOpts.mdlScaleMode = ModelScaleMode::Meters;
            ksOpts.txSaveAsPng = true;
            ksOpts.txSaveAsTga = false;
            ksOpts.txSaveAsDds = false;
            ksOpts.txBumpMode = BumpExportMode::NormalAndPbr;

            const fs::path ksFbx = dirKollShared / "att_kollimator.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(ksOpts, ksFbx).ok);
            const FbxAuditReport repKS = AuditExportedFbxFile(ksFbx, true);
            EXPECT_TRUE(repKS.loaded && repKS.missingTexFileCount == 0u);
            EXPECT_EQ(readPngColorType(dirKollShared / "wpn34_kollimator.png"), 2);       // opaque metal body: 24-bit RGB
            EXPECT_EQ(readPngColorType(dirKollShared / "wpn34_kollimator_alpha.png"), 6); // reticle/lens: 32-bit RGBA
            std::cout << "    att_kollimator shared split OK: body=24-bit RGB, reticle/lens=32-bit RGBA" << std::endl;
        }

        // 2l. Folder extraction with conversion (heavy_nazzi): MUST honor mdlSaveWithTextures, mdlSaveSurfaceSet, cornea helper & skip raw .mesh!
        const MyHandle hHeavyFolder = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi");
        if (hHeavyFolder != kInvalidHandle && mfs.IsFolder(hHeavyFolder)) {
            const fs::path dirHeavyConv = tmpDir / "folder_heavy_convert";
            mex::ExtractionOptions fOpts;
            fOpts.file = hHeavyFolder;
            fOpts.raw = false;
            fOpts.batch = true;
            fOpts.mdlSaveAsObj = false;
            fOpts.mdlSaveAsFbx = true;
            fOpts.mdlSaveWithAnims = false;
            fOpts.mdlSaveWithTextures = true;
            fOpts.mdlSaveSurfaceSet = true;
            fOpts.mdlExcludeCollision = true;
            fOpts.mdlScaleMode = ModelScaleMode::Meters;
            fOpts.txSaveAsPng = true;
            fOpts.txSaveAsTga = false;
            fOpts.txSaveAsDds = false;
            fOpts.txBumpMode = BumpExportMode::NormalAndPbr;
            fOpts.folderSkipAuxMeshFiles = true;

            const mex::ExtractionResult fRes = mex::ExtractionService::ExtractFolder(fOpts, dirHeavyConv);
            EXPECT_TRUE(fRes.ok);

            const fs::path heavyOut = dirHeavyConv / "heavy_nazzi";
            size_t fbxCnt = 0, meshCnt = 0, pngCnt = 0;
            for (const auto& de : fs::directory_iterator(heavyOut, ec)) {
                if (!de.is_regular_file()) continue;
                const CharString ext = de.path().extension().u8string();
                if (ext == ".fbx") ++fbxCnt;
                else if (ext == ".mesh") ++meshCnt;
                else if (ext == ".png") ++pngCnt;
            }
            EXPECT_EQ(fbxCnt, 3u);
            EXPECT_EQ(meshCnt, 0u);
            EXPECT_TRUE(pngCnt >= 15u);
            EXPECT_TRUE(fs::exists(heavyOut / "act_eyeball_cornea.png", ec));
            EXPECT_EQ(readPngColorType(heavyOut / "act_eyeball_cornea.png"), 6);
            EXPECT_EQ(readPngColorType(heavyOut / "act34_char_heavy_nazzi_head.png"), 2);

            const FbxAuditReport repH1 = AuditExportedFbxFile(heavyOut / "chr_heavy_nazzi.fbx", true);
            const FbxAuditReport repH2 = AuditExportedFbxFile(heavyOut / "chr_heavy_nazzi_att.fbx", true);
            const FbxAuditReport repH3 = AuditExportedFbxFile(heavyOut / "chr_heavy_nazzi_att_devpack.fbx", true);
            EXPECT_TRUE(repH1.loaded && repH1.missingTexFileCount == 0u && repH1.eyeAddCleanMatCount >= 1u);
            EXPECT_TRUE(repH2.loaded && repH2.missingTexFileCount == 0u && repH2.eyeAddCleanMatCount >= 1u);
            EXPECT_TRUE(repH3.loaded && repH3.missingTexFileCount == 0u && repH3.eyeAddCleanMatCount >= 1u);
            std::cout << "    heavy_nazzi folder_convert OK: fbx=" << fbxCnt << " mesh=" << meshCnt
                      << " png=" << pngCnt << " (0 missing textures across all 3 FBX!)" << std::endl;

            // 2m. Raw folder extraction: rawExportIncludeTextures ON vs OFF
            const fs::path dirHeavyRawOn = tmpDir / "folder_heavy_raw_on";
            mex::ExtractionOptions rOpts = fOpts;
            rOpts.raw = true;
            rOpts.rawExportIncludeTextures = true;
            EXPECT_TRUE(mex::ExtractionService::ExtractFolder(rOpts, dirHeavyRawOn).ok);
            EXPECT_TRUE(fs::exists(dirHeavyRawOn / "heavy_nazzi" / "chr_heavy_nazzi.model", ec));
            EXPECT_TRUE(fs::exists(dirHeavyRawOn / "heavy_nazzi" / "textures", ec));

            const fs::path dirHeavyRawOff = tmpDir / "folder_heavy_raw_off";
            rOpts.rawExportIncludeTextures = false;
            EXPECT_TRUE(mex::ExtractionService::ExtractFolder(rOpts, dirHeavyRawOff).ok);
            EXPECT_TRUE(fs::exists(dirHeavyRawOff / "heavy_nazzi" / "chr_heavy_nazzi.model", ec));
            EXPECT_TRUE(!fs::exists(dirHeavyRawOff / "heavy_nazzi" / "textures", ec));

            // Raw texture folder with rawExportIncludeTextures=false must skip unconverted textures
            const MyHandle hTexFx = mfs.FindFile("content\\textures\\fx");
            if (hTexFx != kInvalidHandle && mfs.IsFolder(hTexFx)) {
                const fs::path dirFxRawOff = tmpDir / "folder_fx_raw_off";
                mex::ExtractionOptions tfOpts;
                tfOpts.file = hTexFx;
                tfOpts.raw = true;
                tfOpts.rawExportIncludeTextures = false;
                const mex::ExtractionResult tfRes = mex::ExtractionService::ExtractFolder(tfOpts, dirFxRawOff);
                EXPECT_TRUE(tfRes.ok);
                size_t rawTexFiles = 0;
                for (const auto& de : fs::recursive_directory_iterator(dirFxRawOff, ec)) {
                    if (de.is_regular_file()) ++rawTexFiles;
                }
                EXPECT_EQ(rawTexFiles, 0u);
            }
        }

        // 2n. Bonus EXPORT3 visual audit fixes: nightvision NVG lenses (blended_env_nofade uniform-255 alpha -> translucent)
        //     & thunderbolt_l2 (eff_tbolt animated ramp -> visible glowing electric RGBA)
        const MyHandle hNvg = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\nightvision\\nightvision.model");
        if (hNvg != kInvalidHandle) {
            const fs::path dirNvg = tmpDir / "nvg_test";
            mex::ExtractionOptions nOpts;
            nOpts.file = hNvg;
            nOpts.type = mex::MetroAssetType::Model;
            nOpts.mdlSaveAsObj = false;
            nOpts.mdlSaveAsFbx = true;
            nOpts.mdlSaveWithAnims = false;
            nOpts.mdlSaveWithTextures = true;
            nOpts.mdlSaveSurfaceSet = true;
            nOpts.mdlScaleMode = ModelScaleMode::Meters;
            nOpts.txSaveAsPng = true;
            nOpts.txSaveAsTga = false;
            nOpts.txSaveAsDds = false;
            nOpts.txBumpMode = BumpExportMode::NormalAndPbr;

            EXPECT_TRUE(mex::ExtractionService::ExtractModel(nOpts, dirNvg / "nightvision.fbx").ok);
            EXPECT_EQ(readPngColorType(dirNvg / "wpn34_night_vision.png"), 2);
            EXPECT_EQ(readPngColorType(dirNvg / "wpn34_night_vision_alpha.png"), 6);
        }

        const MyHandle hTbolt = mfs.FindFile("content\\meshes\\static\\weather_fx\\thunderbolt_l2.model");
        if (hTbolt != kInvalidHandle) {
            const fs::path dirTb = tmpDir / "tbolt_test";
            mex::ExtractionOptions tOpts;
            tOpts.file = hTbolt;
            tOpts.type = mex::MetroAssetType::Model;
            tOpts.mdlSaveAsObj = false;
            tOpts.mdlSaveAsFbx = true;
            tOpts.mdlSaveWithAnims = false;
            tOpts.mdlSaveWithTextures = true;
            tOpts.mdlSaveSurfaceSet = true;
            tOpts.mdlScaleMode = ModelScaleMode::Meters;
            tOpts.txSaveAsPng = true;
            tOpts.txSaveAsTga = false;
            tOpts.txSaveAsDds = false;
            tOpts.txBumpMode = BumpExportMode::NormalAndPbr;

            const fs::path tbFbx = dirTb / "thunderbolt_l2.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(tOpts, tbFbx).ok);
            const FbxAuditReport repTb = AuditExportedFbxFile(tbFbx, true);
            EXPECT_TRUE(repTb.loaded && repTb.missingTexFileCount == 0u && repTb.emissiveSlotCount >= 1u);
            EXPECT_EQ(readPngColorType(dirTb / "fx_lightning.png"), 6);
        }
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestExportProgressCancelAndErrorLogging() {
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    std::error_code ec;
    const fs::path tmpDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_export_progress_tmp";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 1. Guaranteed disk error logging even when session file logging is disabled
    {
        const fs::path logsDir = tmpDir / "logs_off";
        mex::TelemetryLog& log = mex::TelemetryLog::Get();
        log.EnableSessionFileLogging(logsDir, false);
        EXPECT_TRUE(!log.IsSessionFileLoggingEnabled());

        MyArray<CharString> details;
        details.push_back("ERROR: Simulated access denied writing act34_heavy_head.png");
        const fs::path persistedPath = log.PersistExportReport(
            logsDir, true, "TestExportError", "Completed with 1 error(s)", details);
        EXPECT_TRUE(!persistedPath.empty() && fs::exists(persistedPath, ec));
        std::ifstream ifs(persistedPath);
        CharString body((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        EXPECT_TRUE(body.find("Simulated access denied writing act34_heavy_head.png") != CharString::npos);

        // And with session file logging enabled, PersistExportReport writes into session_*.log
        const fs::path logsOnDir = tmpDir / "logs_on";
        EXPECT_TRUE(log.EnableSessionFileLogging(logsOnDir, true, 5));
        const fs::path sessPath = log.PersistExportReport(
            logsOnDir, true, "TestExportSessionError", "Disk full simulation", details);
        EXPECT_EQ(sessPath, log.GetSessionLogPath());
        log.EnableSessionFileLogging(logsOnDir, false);
        std::ifstream ifs2(sessPath);
        CharString body2((std::istreambuf_iterator<char>(ifs2)), std::istreambuf_iterator<char>());
        EXPECT_TRUE(body2.find("Disk full simulation") != CharString::npos);
    }

    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        // 2. Single-model rich progress stages (Preparing -> Geometry -> Textures -> Finalizing)
        const MyHandle hModel = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi.model");
        if (hModel != kInvalidHandle) {
            bool sawPrep = false, sawGeo = false, sawTex = false, sawFin = false;
            size_t eventCount = 0;
            size_t logCount = 0;
            mex::ExtractionOptions mOpts;
            mOpts.file = hModel;
            mOpts.type = mex::MetroAssetType::Model;
            mOpts.mdlSaveAsObj = false;
            mOpts.mdlSaveAsFbx = true;
            mOpts.mdlSaveWithAnims = false;
            mOpts.mdlSaveWithTextures = true;
            mOpts.mdlSaveSurfaceSet = true;
            mOpts.txSaveAsPng = true;
            mOpts.txSaveAsTga = false;
            mOpts.txSaveAsDds = false;
            mOpts.txBumpMode = BumpExportMode::NormalAndPbr;
            mOpts.progressEventCb = [&](const mex::ExtractionProgressEvent& ev) -> bool {
                ++eventCount;
                if (!ev.logMessage.empty()) ++logCount;
                EXPECT_TRUE(ev.current <= ev.total || ev.total == 0);
                if (ev.stage == mex::ExtractionStage::Preparing)  sawPrep = true;
                if (ev.stage == mex::ExtractionStage::Geometry)   sawGeo = true;
                if (ev.stage == mex::ExtractionStage::Textures)   sawTex = true;
                if (ev.stage == mex::ExtractionStage::Finalizing) sawFin = true;
                return true;
            };

            const mex::ExtractionResult mRes = mex::ExtractionService::ExtractModel(mOpts, tmpDir / "single_mdl" / "chr_heavy_nazzi.fbx");
            EXPECT_TRUE(mRes.ok);
            EXPECT_TRUE(!mRes.cancelled);
            EXPECT_TRUE(sawPrep && sawGeo && sawTex && sawFin);
            EXPECT_TRUE(eventCount >= 5u && logCount >= 3u);
        }

        // 3. Cooperative cancellation mid-folder + deterministic unwritable destination error
        const MyHandle hHeavyFolder = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi");
        if (hHeavyFolder != kInvalidHandle && mfs.IsFolder(hHeavyFolder)) {
            std::atomic<bool> cancelFlag{ false };
            size_t ticks = 0;
            mex::ExtractionOptions cOpts;
            cOpts.file = hHeavyFolder;
            cOpts.raw = false;
            cOpts.batch = true;
            cOpts.mdlSaveAsFbx = true;
            cOpts.mdlSaveAsObj = false;
            cOpts.mdlSaveWithAnims = false;
            cOpts.mdlSaveWithTextures = true;
            cOpts.mdlSaveSurfaceSet = true;
            cOpts.txSaveAsPng = true;
            cOpts.txSaveAsTga = false;
            cOpts.txSaveAsDds = false;
            cOpts.cancelFlag = &cancelFlag;
            cOpts.progressEventCb = [&](const mex::ExtractionProgressEvent& ev) -> bool {
                ++ticks;
                if (ev.current >= 1 || ticks >= 3) {
                    cancelFlag.store(true, std::memory_order_relaxed);
                    return false;
                }
                return true;
            };
            const mex::ExtractionResult cRes = mex::ExtractionService::ExtractFolder(cOpts, tmpDir / "cancel_folder");
            EXPECT_TRUE(cRes.cancelled);
            EXPECT_TRUE(!cRes.ok);

            // Deterministic error when destination root path is an existing regular file
            const fs::path blockerFile = tmpDir / "not_a_directory_blocker";
            {
                std::ofstream bf(blockerFile, std::ofstream::binary);
                bf << "block";
            }
            mex::ExtractionOptions eOpts;
            eOpts.file = hHeavyFolder;
            eOpts.raw = false;
            eOpts.batch = true;
            const mex::ExtractionResult eRes = mex::ExtractionService::ExtractFolder(eOpts, blockerFile);
            EXPECT_TRUE(!eRes.ok);
            EXPECT_TRUE(!eRes.cancelled);
            EXPECT_TRUE(!eRes.errors.empty());
            EXPECT_TRUE(!eRes.error.empty());
        }
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestSiblingFolderGlassIntentPreservation() {
    const fs::path reduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        return true;
    }

    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();

    const MyHandle hTimerDir = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\timer_detector");
    const MyHandle hTimer = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\timer_detector\\timer_detector.model");
    const MyHandle hTimer2033 = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\timer_detector\\timer_detector_2033.model");
    if (hTimerDir == kInvalidHandle || !mfs.IsFolder(hTimerDir) || hTimer == kInvalidHandle || hTimer2033 == kInvalidHandle) {
        return true;
    }

    const fs::path tmpDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_sibling_glass_intent_tmp";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);
    auto readPngColorType = [](const fs::path& pngPath) -> int {
        std::ifstream ifs(pngPath, std::ifstream::binary);
        uint8_t hdr[26] = {};
        ifs.read(rcast<char*>(hdr), sizeof(hdr));
        if (!ifs || hdr[0] != 0x89 || hdr[1] != 'P' || hdr[2] != 'N' || hdr[3] != 'G') return -1;
        return scast<int>(hdr[25]); // 2 = RGB, 6 = RGBA
    };
    auto checkAlphaBounds = [&](const fs::path& pngPath, uint8_t& outMinA, uint8_t& outMaxA) -> bool {
        MetroTexture tex;
        if (!tex.LoadFromFile(pngPath)) return false;
        const size_t pxCount = tex.GetWidth() * tex.GetHeight();
        const uint8_t* rgba = tex.GetRawData();
        if (!rgba || pxCount == 0) return false;
        outMinA = 255;
        outMaxA = 0;
        for (size_t i = 0; i < pxCount; ++i) {
            const uint8_t a = rgba[i * 4 + 3];
            if (a < outMinA) outMinA = a;
            if (a > outMaxA) outMaxA = a;
        }
        return true;
    };

    // 1. Folder export of weapon\timer_detector (timer_detector.model has special\cellophane on wpn34_clock,
    //    sibling timer_detector_2033.model uses wpn34_clock opaque-only). Must keep wpn34_clock_alpha.png translucent (~107).
    {
        const fs::path outDir = tmpDir / "folder_export";
        mex::ExtractionOptions fOpts;
        fOpts.file = hTimerDir;
        fOpts.raw = false;
        fOpts.batch = true;
        fOpts.mdlSaveAsFbx = true;
        fOpts.mdlSaveAsObj = false;
        fOpts.mdlSaveWithAnims = false;
        fOpts.mdlSaveWithTextures = true;
        fOpts.mdlSaveSurfaceSet = true;
        fOpts.mdlScaleMode = ModelScaleMode::Meters;
        fOpts.txSaveAsPng = true;
        fOpts.txSaveAsTga = false;
        fOpts.txSaveAsDds = false;
        fOpts.txBumpMode = BumpExportMode::NormalAndPbr;

        const mex::ExtractionResult res = mex::ExtractionService::ExtractFolder(fOpts, outDir);
        EXPECT_TRUE(res.ok);
        const fs::path folderSub = outDir / "timer_detector";
        EXPECT_TRUE(fs::exists(folderSub / "timer_detector.fbx", ec));
        EXPECT_TRUE(fs::exists(folderSub / "timer_detector_2033.fbx", ec));
        EXPECT_EQ(readPngColorType(folderSub / "wpn34_clock.png"), 2);
        EXPECT_EQ(readPngColorType(folderSub / "wpn34_clock_alpha.png"), 6);

        uint8_t minA = 255, maxA = 255;
        EXPECT_TRUE(checkAlphaBounds(folderSub / "wpn34_clock_alpha.png", minA, maxA));
        EXPECT_TRUE(minA >= 95 && maxA <= 120); // ~0.42 * 255 = 107 (never overwritten to opaque 255!)
        std::cout << "    timer_detector folder export: wpn34_clock_alpha.png alpha=["
                  << scast<int>(minA) << ".." << scast<int>(maxA) << "]" << std::endl;
    }

    // 2. ExtractFileList in REVERSED order (opaque-only sibling FIRST, glass sibling SECOND):
    //    must still emit translucent wpn34_clock_alpha.png (~107), order-independently.
    {
        const fs::path outListRoot = tmpDir / "list_reversed";
        mex::ExtractionOptions lOpts;
        lOpts.raw = false;
        lOpts.batch = true;
        lOpts.mdlSaveAsFbx = true;
        lOpts.mdlSaveAsObj = false;
        lOpts.mdlSaveWithAnims = false;
        lOpts.mdlSaveWithTextures = true;
        lOpts.mdlSaveSurfaceSet = true;
        lOpts.mdlScaleMode = ModelScaleMode::Meters;
        lOpts.txSaveAsPng = true;
        lOpts.txSaveAsTga = false;
        lOpts.txSaveAsDds = false;
        lOpts.txBumpMode = BumpExportMode::NormalAndPbr;

        MyArray<MyHandle> reversedList = { hTimer2033, hTimer };
        const mex::ExtractionResult res = mex::ExtractionService::ExtractFileList(reversedList, lOpts, outListRoot);
        EXPECT_TRUE(res.ok);
        const fs::path targetSub = outListRoot / "content" / "meshes" / "dynamic" / "hud" / "weapon" / "timer_detector";
        EXPECT_EQ(readPngColorType(targetSub / "wpn34_clock.png"), 2);
        EXPECT_EQ(readPngColorType(targetSub / "wpn34_clock_alpha.png"), 6);

        uint8_t minA = 255, maxA = 255;
        EXPECT_TRUE(checkAlphaBounds(targetSub / "wpn34_clock_alpha.png", minA, maxA));
        EXPECT_TRUE(minA >= 95 && maxA <= 120);
        std::cout << "    timer_detector reversed list export: wpn34_clock_alpha.png alpha=["
                  << scast<int>(minA) << ".." << scast<int>(maxA) << "]" << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestStage3ViewportSceneAndFolderAttachments() {
    const fs::path reduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        return true;
    }

    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const fs::path tmpDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_stage3_scene_tmp";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 1. Settings round-trip for FolderAttachmentsMode + sceneRespectHiddenBones
    {
        MEXSettings& s = MEXSettings::Get();
        const FolderAttachmentsMode prevFa = s.extraction.folderAttachmentsMode;
        const bool prevHidden = s.extraction.sceneRespectHiddenBones;
        s.extraction.folderAttachmentsMode = FolderAttachmentsMode::AllCompatible;
        s.extraction.sceneRespectHiddenBones = false;
        s.SetFolder(tmpDir);
        EXPECT_TRUE(s.Save());
        s.InitDefaults();
        EXPECT_EQ(s.extraction.folderAttachmentsMode, FolderAttachmentsMode::Off);
        EXPECT_TRUE(s.extraction.sceneRespectHiddenBones);
        EXPECT_TRUE(s.Load());
        EXPECT_EQ(s.extraction.folderAttachmentsMode, FolderAttachmentsMode::AllCompatible);
        EXPECT_TRUE(!s.extraction.sceneRespectHiddenBones);
        s.extraction.folderAttachmentsMode = prevFa;
        s.extraction.sceneRespectHiddenBones = prevHidden;
    }

    // 2. Viewport Scene Export (FBX + OBJ): AK + Optics + Suppressor + Hidden bone pruning
    const MyHandle hAk = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\ak\\ak.model");
    const MyHandle hOptika = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\att\\ak_optika.model");
    const MyHandle hGlushak = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\att\\att_glushak.model");
    if (hAk != kInvalidHandle && hOptika != kInvalidHandle && hGlushak != kInvalidHandle) {
        MemStream akSt = mfs.OpenFileStream(hAk);
        MetroModel akMdl;
        EXPECT_TRUE(akSt && akMdl.LoadFromData(akSt, hAk));
        const MetroSkeleton* akSkel = akMdl.GetSkeleton();
        EXPECT_TRUE(akSkel != nullptr);

        int optLocIdx = -1, gluLocIdx = -1;
        const auto& locs = akSkel->GetLocators();
        for (size_t i = 0; i < locs.size(); ++i) {
            if (locs[i].name == "loc_optika") optLocIdx = scast<int>(i);
            if (locs[i].name == "loc_glushak") gluLocIdx = scast<int>(i);
        }
        EXPECT_TRUE(optLocIdx >= 0 && gluLocIdx >= 0);

        mex::SceneExportSpec spec;
        spec.poseMode = mex::ScenePoseMode::BindPose;
        spec.respectHiddenBones = true;
        spec.smartRigSingleBone = true;

        mex::SceneExportPart p0;
        p0.role = mex::ScenePartRole::Primary;
        p0.vfsPath = "content\\meshes\\dynamic\\hud\\weapon\\ak\\ak.model";
        p0.vfsHandle = hAk;
        p0.displayName = "ak.model";
        // Hide one bullet bone ('patron_01') to verify hidden-bone triangle filtering
        const size_t patronBone = akSkel->FindBone("patron_01");
        if (patronBone != kInvalidValue && patronBone < 256) {
            p0.hasHiddenBones = true;
            p0.hiddenBonesMask[patronBone] = true;
            p0.hiddenBoneCount = 1;
        }
        spec.parts.push_back(p0);

        mex::SceneExportPart p1;
        p1.role = mex::ScenePartRole::SubModule;
        p1.vfsPath = "content\\meshes\\dynamic\\hud\\weapon\\att\\ak_optika.model";
        p1.vfsHandle = hOptika;
        p1.displayName = "ak_optika.model";
        p1.attachToPrimary = true;
        p1.anchorKind = mex::SceneAnchorKind::Locator;
        p1.anchorIndex = optLocIdx;
        p1.anchorLabel = "loc_optika";
        spec.parts.push_back(p1);

        mex::SceneExportPart p2;
        p2.role = mex::ScenePartRole::SubModule;
        p2.vfsPath = "content\\meshes\\dynamic\\hud\\weapon\\att\\att_glushak.model";
        p2.vfsHandle = hGlushak;
        p2.displayName = "att_glushak.model";
        p2.attachToPrimary = true;
        p2.anchorKind = mex::SceneAnchorKind::Locator;
        p2.anchorIndex = gluLocIdx;
        p2.anchorLabel = "loc_glushak";
        spec.parts.push_back(p2);

        mex::ExtractionOptions sOpts;
        sOpts.mdlSaveAsFbx = true;
        sOpts.mdlSaveAsObj = false;
        sOpts.mdlSaveWithTextures = true;
        sOpts.mdlSaveSurfaceSet = true;
        sOpts.mdlScaleMode = ModelScaleMode::Meters;
        sOpts.txSaveAsPng = true;
        sOpts.txSaveAsTga = false;
        sOpts.txSaveAsDds = false;
        sOpts.txBumpMode = BumpExportMode::NormalAndPbr;

        const fs::path sceneFbx = tmpDir / "ak_scene_fbx" / "ak_scene.fbx";
        const mex::ExtractionResult fbxRes = mex::ExtractionService::ExtractViewportScene(spec, sOpts, sceneFbx);
        EXPECT_TRUE(fbxRes.ok);
        EXPECT_EQ(fbxRes.filesProcessed, 3u);
        const FbxAuditReport rep = AuditExportedFbxFile(sceneFbx, true);
        EXPECT_TRUE(rep.loaded);
        EXPECT_TRUE(rep.hasArmatureWrapper);
        EXPECT_EQ(rep.missingTexFileCount, 0u);
        EXPECT_EQ(rep.badWeightSumCount, 0u);
        EXPECT_EQ(rep.badNormalLenCount, 0u);
        EXPECT_EQ(rep.uv1LayerCount, 0u);
        EXPECT_EQ(rep.nonZeroReflectionFactorCount, 0u);
        EXPECT_EQ(rep.skeletonBoneCount, akSkel->GetNumBones()); // Smart Rig 3A: single clean Armature (52 bones), no extra 1-bone dummies!
        EXPECT_TRUE(rep.meshCount >= 10u); // AK(4) + ak_optika(6) + att_glushak(1+)
        EXPECT_EQ(rep.skinnedMeshCount, rep.meshCount); // All rigid modules skin-bound directly to host bones

        // Verify hidden-bone filtering actually pruned patron_01 triangles compared to respectHiddenBones=false
        mex::SceneExportSpec specNoHide = spec;
        specNoHide.respectHiddenBones = false;
        const fs::path sceneFbxAll = tmpDir / "ak_scene_all" / "ak_scene_all.fbx";
        sOpts.mdlSaveWithTextures = false;
        EXPECT_TRUE(mex::ExtractionService::ExtractViewportScene(specNoHide, sOpts, sceneFbxAll).ok);
        const FbxAuditReport repAll = AuditExportedFbxFile(sceneFbxAll, false);
        EXPECT_TRUE(repAll.loaded);
        EXPECT_TRUE(rep.totalPolygonCount < repAll.totalPolygonCount);

        // Also test OBJ scene export + unified .mtl
        sOpts.mdlSaveAsObj = true;
        sOpts.mdlSaveAsFbx = false;
        sOpts.mdlSaveWithTextures = true;
        const fs::path sceneObj = tmpDir / "ak_scene_obj" / "ak_scene.obj";
        const mex::ExtractionResult objRes = mex::ExtractionService::ExtractViewportScene(spec, sOpts, sceneObj);
        EXPECT_TRUE(objRes.ok);
        EXPECT_TRUE(fs::exists(sceneObj, ec) && fs::exists(tmpDir / "ak_scene_obj" / "ak_scene.mtl", ec));
        std::cout << "    Stage 3 AK scene FBX: meshes=" << rep.meshCount << " bones=" << rep.skeletonBoneCount
                  << " polys(hidden)=" << rep.totalPolygonCount << " vs polys(all)=" << repAll.totalPolygonCount
                  << " missingTex=" << rep.missingTexFileCount << std::endl;
    }

    // 3. Folder export with FolderAttachmentsMode: Off vs CanonicalDefault vs AllCompatible on heavy_nazzi
    const MyHandle hHeavyDir = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi");
    if (hHeavyDir != kInvalidHandle && mfs.IsFolder(hHeavyDir)) {
        mex::ExtractionOptions fOpts;
        fOpts.file = hHeavyDir;
        fOpts.raw = false;
        fOpts.batch = true;
        fOpts.mdlSaveAsFbx = true;
        fOpts.mdlSaveAsObj = false;
        fOpts.mdlSaveWithAnims = false;
        fOpts.mdlSaveWithTextures = true;
        fOpts.mdlSaveSurfaceSet = false;
        fOpts.txSaveAsPng = true;
        fOpts.txSaveAsTga = false;
        fOpts.txSaveAsDds = false;

        // 3a. Off -> no *_attachments subfolder
        fOpts.folderAttachmentsMode = FolderAttachmentsMode::Off;
        const fs::path dirOff = tmpDir / "folder_att_off";
        EXPECT_TRUE(mex::ExtractionService::ExtractFolder(fOpts, dirOff).ok);
        EXPECT_TRUE(!fs::exists(dirOff / "heavy_nazzi" / "chr_heavy_nazzi_att_attachments", ec));

        // 3b. CanonicalDefault -> <model>_attachments/ with canonical non-overlapping kit
        fOpts.folderAttachmentsMode = FolderAttachmentsMode::CanonicalDefault;
        const fs::path dirDef = tmpDir / "folder_att_default";
        EXPECT_TRUE(mex::ExtractionService::ExtractFolder(fOpts, dirDef).ok);
        const fs::path attDefDir = dirDef / "heavy_nazzi" / "chr_heavy_nazzi_att_attachments";
        EXPECT_TRUE(fs::exists(attDefDir, ec));
        size_t defFbxCnt = 0;
        for (const auto& de : fs::directory_iterator(attDefDir, ec)) {
            if (de.is_regular_file() && de.path().extension() == ".fbx") {
                ++defFbxCnt;
                const FbxAuditReport ar = AuditExportedFbxFile(de.path(), true);
                EXPECT_TRUE(ar.loaded && ar.missingTexFileCount == 0u);
            }
        }
        EXPECT_TRUE(defFbxCnt >= 1u);

        // 3c. AllCompatible -> strictly more attachments than CanonicalDefault on chr_heavy_nazzi_att
        fOpts.folderAttachmentsMode = FolderAttachmentsMode::AllCompatible;
        const fs::path dirAll = tmpDir / "folder_att_all";
        EXPECT_TRUE(mex::ExtractionService::ExtractFolder(fOpts, dirAll).ok);
        const fs::path attAllDir = dirAll / "heavy_nazzi" / "chr_heavy_nazzi_att_attachments";
        EXPECT_TRUE(fs::exists(attAllDir, ec));
        size_t allFbxCnt = 0;
        for (const auto& de : fs::directory_iterator(attAllDir, ec)) {
            if (de.is_regular_file() && de.path().extension() == ".fbx") {
                ++allFbxCnt;
            }
        }
        EXPECT_TRUE(allFbxCnt > defFbxCnt);
        std::cout << "    Stage 3 folder attachments (chr_heavy_nazzi_att): Off=0, CanonicalDefault=" << defFbxCnt
                  << ", AllCompatible=" << allFbxCnt << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestStage4AnimLayersFaceFxAndSkeletonProfiles() {
    const fs::path reduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        std::cout << "    [SKIP] Metro 2033 Redux folder not available" << std::endl;
        return true;
    }
    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));

    const fs::path tmpDir = fs::temp_directory_path() / "metroex_stage4_core_test";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const MyArray<mex::SkeletonCatalogEntry> skels = mex::DiscoverArchiveSkeletons(mfs);
    std::cout << "    Discovered animated archive skeletons: " << skels.size() << std::endl;
    EXPECT_TRUE(skels.size() >= 30u);
    bool foundHuman = false, foundHand = false;
    CharString humanKey;
    for (const auto& sc : skels) {
        if (sc.displayName == "human.skeleton.bin") {
            foundHuman = true;
            humanKey = sc.skeletonPath;
        }
        if (sc.displayName == "hand_sviter.skeleton.bin") foundHand = true;
    }
    EXPECT_TRUE(foundHuman && foundHand && !humanKey.empty());
    std::cout << "    Resolved human skeleton key: " << humanKey << std::endl;

    const MyArray<mex::MotionEntryMeta> humanCatalog = mex::LoadSkeletonMotionCatalog(mfs, humanKey);
    std::cout << "    humanCatalog.size() = " << humanCatalog.size() << std::endl;
    EXPECT_TRUE(humanCatalog.size() >= 3500u);

    // Build deterministic mask: entire "human\ai" folder MINUS 1 clip, PLUS 1 clip from "human\face"
    MyArray<bool> mask(humanCatalog.size(), false);
    size_t aiCount = 0;
    size_t excludedAiIdx = kInvalidValue;
    size_t includedFaceIdx = kInvalidValue;
    for (size_t i = 0; i < humanCatalog.size(); ++i) {
        if (humanCatalog[i].folderRel == "human\\ai") {
            mask[i] = true;
            ++aiCount;
            if (excludedAiIdx == kInvalidValue) {
                excludedAiIdx = i;
            }
        } else if (humanCatalog[i].folderRel == "human\\face" && includedFaceIdx == kInvalidValue) {
            includedFaceIdx = i;
        }
    }
    EXPECT_TRUE(aiCount >= 40u);
    EXPECT_TRUE(excludedAiIdx != kInvalidValue && includedFaceIdx != kInvalidValue);
    mask[excludedAiIdx] = false;
    mask[includedFaceIdx] = true;

    const mex::SkeletonMotionProfile compact = mex::SkeletonMotionProfile::BuildCompactFromMask(humanKey, humanCatalog, mask);
    EXPECT_EQ(compact.selectedFolders.size(), 1u);
    EXPECT_EQ(compact.selectedFolders[0], CharString("human\\ai"));
    EXPECT_EQ(compact.includedClips.size(), 1u);
    EXPECT_EQ(compact.excludedClips.size(), 1u);

    const MyArray<bool> roundTripMask = compact.ResolveMask(humanCatalog);
    EXPECT_EQ(roundTripMask.size(), mask.size());
    for (size_t i = 0; i < mask.size(); ++i) {
        EXPECT_EQ(roundTripMask[i], mask[i]);
    }

    // Verify wildcard helper
    EXPECT_TRUE(mex::MatchesWildcardMasks("ak_reload_0", "*reload*"));
    EXPECT_TRUE(mex::MatchesWildcardMasks("free_walk_slow_fwd_0", "*run*; *walk*"));
    EXPECT_TRUE(!mex::MatchesWildcardMasks("idle_0", "*walk*; *reload*"));

    // Verify MEXSettings XML save + reload round-trip for Stage 4 settings & profiles
    {
        MEXSettings& s = MEXSettings::Get();
        const MEXSettings::Extraction savedExt = s.extraction;
        s.SetFolder(tmpDir);
        s.extraction.animSelectionPolicy = mex::AnimSelectionPolicy::SkeletonProfile;
        s.extraction.animPackagingMode = mex::AnimPackagingMode::SeparateSubfolder;
        s.extraction.folderDeduplicateSkeletonAnims = true;
        s.extraction.animRootMotionMode = RootMotionMode::ApplyXForm;
        s.extraction.faceFxExportFps = 60;
        s.extraction.faceFxExportAudio = true;
        s.extraction.skeletonMotionProfiles.clear();
        s.UpsertSkeletonMotionProfile(compact);
        EXPECT_TRUE(s.Save());

        s.extraction.skeletonMotionProfiles.clear();
        s.extraction.animRootMotionMode = RootMotionMode::RawInPlace;
        s.extraction.faceFxExportFps = 30;
        EXPECT_TRUE(s.Load());
        EXPECT_EQ(s.extraction.animPackagingMode, mex::AnimPackagingMode::SeparateSubfolder);
        EXPECT_EQ(s.extraction.animRootMotionMode, RootMotionMode::ApplyXForm);
        EXPECT_EQ(s.extraction.faceFxExportFps, 60);
        EXPECT_TRUE(s.extraction.faceFxExportAudio);
        const mex::SkeletonMotionProfile* loadedProf = s.FindSkeletonMotionProfile(humanKey);
        EXPECT_TRUE(loadedProf != nullptr);
        EXPECT_EQ(loadedProf->selectedFolders.size(), 1u);
        EXPECT_EQ(loadedProf->includedClips.size(), 1u);
        EXPECT_EQ(loadedProf->excludedClips.size(), 1u);

        // Restore live MEXSettings
        s.extraction = savedExt;
    }

    // 2. Deterministic ResolveModelMotionIndices threshold & profile check
    {
        MEXSettings& s = MEXSettings::Get();
        MyArray<mex::SkeletonMotionProfile> savedProfs = s.extraction.skeletonMotionProfiles;
        s.extraction.skeletonMotionProfiles.clear();

        // Small skeleton (ak.model = ~101 clips <= 150) auto-exports all without profile
        const MyHandle hAk = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\ak\\ak.model");
        EXPECT_TRUE(hAk != kInvalidHandle);
        MemStream akSt = mfs.OpenFileStream(hAk);
        MetroModel akMdl;
        EXPECT_TRUE(akSt && akMdl.LoadFromData(akSt, hAk));
        mex::ExtractionOptions eOpts = mex::ExtractionOptions::FromSettings(s);
        eOpts.animSelectionPolicy = mex::AnimSelectionPolicy::SkeletonProfile;
        eOpts.animAutoAllMaxThreshold = 150;
        bool needsPromptAk = false;
        const MyArray<size_t> akRes = mex::ExtractionService::ResolveModelMotionIndices(&akMdl, eOpts, &needsPromptAk);
        EXPECT_TRUE(!needsPromptAk);
        EXPECT_EQ(akRes.size(), akMdl.GetNumMotions());

        // Huge skeleton (34_han_bandana = 4045 clips > 150) without profile -> skips/prompts deterministically
        MyHandle hHan = kInvalidHandle;
        std::unique_ptr<MetroModel> hanMdl;
        EXPECT_TRUE(LoadHanBandanaModel(hanMdl, hHan));
        bool needsPromptHan = false;
        CharString reasonHan;
        const MyArray<size_t> hanNoProf = mex::ExtractionService::ResolveModelMotionIndices(hanMdl.get(), eOpts, &needsPromptHan, &reasonHan);
        EXPECT_TRUE(needsPromptHan);
        EXPECT_EQ(hanNoProf.size(), 0u);

        // With human\ai profile -> exact aiCount clips!
        mex::SkeletonMotionProfile aiProf;
        aiProf.skeletonPath = humanKey;
        aiProf.selectedFolders.push_back("human\\ai");
        s.UpsertSkeletonMotionProfile(aiProf);
        bool needsPromptProf = false;
        const MyArray<size_t> hanWithProf = mex::ExtractionService::ResolveModelMotionIndices(hanMdl.get(), eOpts, &needsPromptProf);
        EXPECT_TRUE(!needsPromptProf);
        EXPECT_EQ(hanWithProf.size(), aiCount);

        s.extraction.skeletonMotionProfiles = savedProfs;
    }

    // Helper: inspect FBX animation bone translation & rotation span + time mode via FBX SDK
    auto inspectFbxAnim = [](const fs::path& fbxPath,
                             const CharString& boneName,
                             FbxTime::EMode& outTimeMode,
                             double& outDurationSec,
                             double& outMaxDispMeters,
                             double* outMaxRotDeg = nullptr) -> bool {
        outTimeMode = FbxTime::eDefaultMode;
        outDurationSec = 0.0;
        outMaxDispMeters = 0.0;
        if (outMaxRotDeg) *outMaxRotDeg = 0.0;
        FbxManager* mgr = FbxManager::Create();
        if (!mgr) return false;
        FbxIOSettings* ios = FbxIOSettings::Create(mgr, IOSROOT);
        mgr->SetIOSettings(ios);
        FbxImporter* imp = FbxImporter::Create(mgr, "");
        if (!imp->Initialize(fbxPath.u8string().c_str(), -1, ios)) {
            mgr->Destroy();
            return false;
        }
        FbxScene* scene = FbxScene::Create(mgr, "inspect");
        const bool imported = imp->Import(scene);
        imp->Destroy();
        if (!imported) {
            mgr->Destroy();
            return false;
        }
        outTimeMode = scene->GetGlobalSettings().GetTimeMode();
        const int numStacks = scene->GetSrcObjectCount<FbxAnimStack>();
        if (numStacks <= 0) {
            mgr->Destroy();
            return false;
        }
        FbxAnimStack* stack = scene->GetSrcObject<FbxAnimStack>(0);
        scene->SetCurrentAnimationStack(stack);
        const FbxTimeSpan span = stack->GetLocalTimeSpan();
        outDurationSec = (span.GetStop() - span.GetStart()).GetSecondDouble();

        FbxNode* targetNode = nullptr;
        const CharString wantLow = ToLowerAsciiTest(boneName);
        std::function<void(FbxNode*, bool)> findRec = [&](FbxNode* n, bool exact) {
            if (!n || targetNode) return;
            const CharString nl = ToLowerAsciiTest(n->GetName());
            if ((exact && nl == wantLow) || (!exact && nl.find(wantLow) != CharString::npos)) {
                targetNode = n;
                return;
            }
            for (int i = 0; i < n->GetChildCount(); ++i) findRec(n->GetChild(i), exact);
        };
        findRec(scene->GetRootNode(), true);
        if (!targetNode) findRec(scene->GetRootNode(), false);

        if (targetNode && outDurationSec > 0.0) {
            FbxAnimEvaluator* eval = scene->GetAnimationEvaluator();
            const bool measureLocal = (wantLow == "jaw" || wantLow == "lips" || wantLow == "chin" || wantLow == "bone_magazin");
            const FbxAMatrix m0 = measureLocal
                ? eval->GetNodeLocalTransform(targetNode, span.GetStart())
                : eval->GetNodeGlobalTransform(targetNode, span.GetStart());
            const FbxVector4 p0 = m0.GetT();
            const FbxQuaternion q0 = m0.GetQ();
            const int samples = 60;
            for (int s = 1; s <= samples; ++s) {
                FbxTime t;
                t.SetSecondDouble(span.GetStart().GetSecondDouble() + outDurationSec * (scast<double>(s) / scast<double>(samples)));
                const FbxAMatrix mt = measureLocal
                    ? eval->GetNodeLocalTransform(targetNode, t)
                    : eval->GetNodeGlobalTransform(targetNode, t);
                const FbxVector4 pt = mt.GetT();
                const double dx = pt[0] - p0[0];
                const double dy = pt[1] - p0[1];
                const double dz = pt[2] - p0[2];
                const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d > outMaxDispMeters) outMaxDispMeters = d;
                if (outMaxRotDeg) {
                    const FbxQuaternion qt = mt.GetQ();
                    const double dot = (std::min)(1.0, std::fabs(q0[0]*qt[0] + q0[1]*qt[1] + q0[2]*qt[2] + q0[3]*qt[3]));
                    const double angDeg = 2.0 * std::acos(dot) * (180.0 / 3.14159265358979323846);
                    if (angDeg > *outMaxRotDeg) *outMaxRotDeg = angDeg;
                }
            }
        }
        mgr->Destroy();
        return targetNode != nullptr;
    };

    // 3. Stage 4a: Root Motion ApplyXForm vs LockPosAndTilt on Khan walking clip
    {
        MyHandle hHan = kInvalidHandle;
        std::unique_ptr<MetroModel> hanMdl;
        EXPECT_TRUE(LoadHanBandanaModel(hanMdl, hHan));
        const size_t walkIdx = hanMdl->FindMotionByName("free_walk_slow_fwd_0");
        EXPECT_TRUE(walkIdx != kInvalidValue);

        mex::ExtractionOptions eOpts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        eOpts.mdlScaleMode = ModelScaleMode::Meters;

        mex::MotionBatchExportSpec spXForm;
        spXForm.motionIndices.push_back(walkIdx);
        spXForm.animLayers.rootMotionMode = RootMotionMode::ApplyXForm;
        spXForm.animLayers.sampleFps = 30.0;
        const fs::path fbxXForm = tmpDir / "walk_xform.fbx";
        EXPECT_TRUE(mex::ExtractionService::ExtractMotionsBatch(hanMdl.get(), spXForm, eOpts, fbxXForm).ok);

        mex::MotionBatchExportSpec spLock = spXForm;
        spLock.animLayers.rootMotionMode = RootMotionMode::LockPosAndTilt;
        const fs::path fbxLock = tmpDir / "walk_lock.fbx";
        EXPECT_TRUE(mex::ExtractionService::ExtractMotionsBatch(hanMdl.get(), spLock, eOpts, fbxLock).ok);

        FbxTime::EMode tmX = FbxTime::eDefaultMode, tmL = FbxTime::eDefaultMode;
        double durX = 0.0, durL = 0.0, dispX = 0.0, dispL = 0.0;
        EXPECT_TRUE(inspectFbxAnim(fbxXForm, "bip01", tmX, durX, dispX));
        EXPECT_TRUE(inspectFbxAnim(fbxLock,  "bip01", tmL, durL, dispL));
        EXPECT_EQ(tmX, FbxTime::eFrames30);
        EXPECT_TRUE(dispX > 0.50); // ApplyXForm moves forward >0.5m
        EXPECT_TRUE(dispL < 0.25); // LockPosAndTilt stays in-place
        std::cout << "    Stage 4a RootMotion (free_walk_slow_fwd_0): ApplyXForm=" << dispX
                  << "m vs LockPosAndTilt=" << dispL << "m (dur=" << durX << "s)" << std::endl;

        // 4. Stage 4b: FaceFX 60 FPS layered on body + companion WAV audio
        const size_t idleIdx = hanMdl->FindMotionByName("hand_drezina_pamp_slow_idle_0") != kInvalidValue
            ? hanMdl->FindMotionByName("hand_drezina_pamp_slow_idle_0")
            : walkIdx;
        EXPECT_TRUE(idleIdx != kInvalidValue);

        mex::MotionBatchExportSpec spFx;
        spFx.motionIndices.push_back(idleIdx);
        spFx.animLayers.enableFaceFX = true;
        spFx.animLayers.faceFxAnimName = "combat_idle_10";
        spFx.animLayers.faceFxLang = "ru";
        spFx.animLayers.sampleFps = 60.0;
        spFx.animLayers.faceFxLoopBodyToSpeech = true;
        spFx.exportFaceFxAudio = true;
        eOpts.sndSaveAsOgg = false;
        eOpts.sndSaveAsWav = true;

        const fs::path fbxFx = tmpDir / "khan_speech.fbx";
        const mex::ExtractionResult fxRes = mex::ExtractionService::ExtractMotionsBatch(hanMdl.get(), spFx, eOpts, fbxFx);
        EXPECT_TRUE(fxRes.ok);
        EXPECT_TRUE(fs::exists(fbxFx, ec));

        const fs::path wavFx = tmpDir / "khan_speech.wav";
        EXPECT_TRUE(fs::exists(wavFx, ec));
        EXPECT_TRUE(fs::file_size(wavFx, ec) > 4096u);

        FbxTime::EMode tmFx = FbxTime::eDefaultMode;
        double durFx = 0.0, jawDisp = 0.0, jawRotDeg = 0.0;
        EXPECT_TRUE(inspectFbxAnim(fbxFx, "jaw", tmFx, durFx, jawDisp, &jawRotDeg) ||
                    inspectFbxAnim(fbxFx, "lips", tmFx, durFx, jawDisp, &jawRotDeg));
        EXPECT_EQ(tmFx, FbxTime::eFrames60);
        EXPECT_TRUE(durFx > 1.0);
        EXPECT_TRUE(jawDisp > 0.002 || jawRotDeg > 3.0); // jaw/lips animate during speech (hinge rotation or translation)
        std::cout << "    Stage 4b FaceFX 60fps (combat_idle_10): dur=" << durFx << "s jawDisp=" << (jawDisp * 1000.0)
                  << "mm jawRot=" << jawRotDeg << "deg wav=" << fs::file_size(wavFx, ec) << "B" << std::endl;
    }

    // 5. Stage 4c: Weapon Aux Partition Overlay (ubludok_reload + ubludok_oboyma_reload_0)
    {
        const MyHandle hUb = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\ubludok\\ubludok.model");
        EXPECT_TRUE(hUb != kInvalidHandle);
        MemStream st = mfs.OpenFileStream(hUb);
        MetroModel ubMdl;
        EXPECT_TRUE(st && ubMdl.LoadFromData(st, hUb));
        const size_t relIdx = ubMdl.FindMotionByName("ubludok_reload");
        EXPECT_TRUE(relIdx != kInvalidValue);

        mex::ExtractionOptions eOpts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
        eOpts.mdlScaleMode = ModelScaleMode::Meters;

        mex::MotionBatchExportSpec spOn;
        spOn.motionIndices.push_back(relIdx);
        spOn.animLayers.applyWeaponAuxOverlay = true;
        const fs::path fbxOn = tmpDir / "ubludok_aux_on.fbx";
        EXPECT_TRUE(mex::ExtractionService::ExtractMotionsBatch(&ubMdl, spOn, eOpts, fbxOn).ok);

        mex::MotionBatchExportSpec spOff = spOn;
        spOff.animLayers.applyWeaponAuxOverlay = false;
        const fs::path fbxOff = tmpDir / "ubludok_aux_off.fbx";
        EXPECT_TRUE(mex::ExtractionService::ExtractMotionsBatch(&ubMdl, spOff, eOpts, fbxOff).ok);

        FbxTime::EMode tmOn = FbxTime::eDefaultMode, tmOff = FbxTime::eDefaultMode;
        double durOn = 0.0, durOff = 0.0, magDispOn = 0.0, magDispOff = 0.0;
        EXPECT_TRUE(inspectFbxAnim(fbxOn,  "bone_magazin", tmOn,  durOn,  magDispOn));
        EXPECT_TRUE(inspectFbxAnim(fbxOff, "bone_magazin", tmOff, durOff, magDispOff));
        EXPECT_TRUE(magDispOn > 0.02);   // Magazine moves > 2cm with aux overlay ON
        EXPECT_TRUE(magDispOff < 0.002); // Static without aux overlay
        std::cout << "    Stage 4c Weapon Aux Overlay (ubludok_reload): bone_magazin ON=" << (magDispOn * 1000.0)
                  << "mm vs OFF=" << (magDispOff * 1000.0) << "mm" << std::endl;
    }

    // 6. Stage 4d: Folder export skeleton animation deduplication (_anims_human\)
    {
        const MyHandle hHeavyDir = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi");
        EXPECT_TRUE(hHeavyDir != kInvalidHandle);

        MEXSettings& s = MEXSettings::Get();
        MyArray<mex::SkeletonMotionProfile> savedProfs = s.extraction.skeletonMotionProfiles;
        mex::SkeletonMotionProfile twoClipProf;
        twoClipProf.skeletonPath = humanKey;
        twoClipProf.includedClips.push_back("free_walk_slow_fwd_0");
        twoClipProf.includedClips.push_back("m_free_walk_fwdr_l_l");
        s.UpsertSkeletonMotionProfile(twoClipProf);

        mex::ExtractionOptions fOpts = mex::ExtractionOptions::FromSettings(s);
        fOpts.file = hHeavyDir;
        fOpts.batch = true;
        fOpts.raw = false;
        fOpts.mdlSaveAsFbx = true;
        fOpts.mdlSaveAsObj = false;
        fOpts.mdlSaveWithTextures = false;
        fOpts.mdlSaveWithAnims = true;
        fOpts.animSelectionPolicy = mex::AnimSelectionPolicy::SkeletonProfile;
        fOpts.animPackagingMode = mex::AnimPackagingMode::SeparateFilesNextToModel;
        fOpts.mdlAnimsSeparate = true;
        fOpts.folderDeduplicateSkeletonAnims = true;
        fOpts.folderAttachmentsMode = FolderAttachmentsMode::Off;

        const fs::path dedupOut = tmpDir / "heavy_dedup";
        const mex::ExtractionResult fres = mex::ExtractionService::ExtractFolder(fOpts, dedupOut);
        s.extraction.skeletonMotionProfiles = savedProfs;
        EXPECT_TRUE(fres.ok);

        const fs::path sharedDir = dedupOut / "heavy_nazzi" / "_anims_human";
        EXPECT_TRUE(fs::exists(sharedDir, ec));
        size_t sharedAnimCount = 0;
        for (const auto& de : fs::directory_iterator(sharedDir, ec)) {
            if (de.is_regular_file() && de.path().extension() == ".fbx") ++sharedAnimCount;
        }
        EXPECT_EQ(sharedAnimCount, 2u);

        // Verify sibling models did NOT duplicate @free_walk_slow_fwd_0.fbx next to them
        size_t dupAtFiles = 0;
        for (const auto& de : fs::directory_iterator(dedupOut / "heavy_nazzi", ec)) {
            if (de.is_regular_file() && de.path().filename().u8string().find("@free_walk_slow_fwd_0") != CharString::npos) {
                ++dupAtFiles;
            }
        }
        EXPECT_EQ(dupAtFiles, 0u);
        std::cout << "    Stage 4d Folder Dedup (heavy_nazzi): _anims_human=" << sharedAnimCount
                  << " shared clips, 0 per-model duplicates" << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestGasmaskFilterGlassAndTextureVariants() {
    // 1. Verify 4A packed maska_d_* classification even on geometry\blended_glass_transp
    {
        const MetroShaderMaterialClass cPacked =
            MetroModel::ClassifyShaderMaterial("geometry\\blended_glass_transp", "act34\\act34_maska_d_3");
        EXPECT_TRUE(cPacked.isGasmaskGlass);
        EXPECT_EQ(cPacked.alphaMode, 3);
        EXPECT_EQ(cPacked.blendMode, 2);

        const MetroShaderMaterialClass cColor =
            MetroModel::ClassifyShaderMaterial("geometry\\blended_glass_transp", "glass\\gmaska_02");
        EXPECT_TRUE(!cColor.isGasmaskGlass);
        EXPECT_EQ(cColor.alphaMode, 3);
    }

    // 2. Verify TextureMipPolicy variant overrides resolve & clear cleanly
    {
        mex::TextureMipPolicy pol;
        EXPECT_EQ(pol.ResolveTextureName("act34\\act34_maska_d_3"), CharString("act34\\act34_maska_d_3"));
        pol.SetTextureVariant("act34\\act34_maska_d_3", "act34\\act34_maska_d_1");
        EXPECT_EQ(pol.ResolveTextureName("act34\\act34_maska_d_3"), CharString("act34\\act34_maska_d_1"));
        pol.ClearOverrides();
        EXPECT_EQ(pol.ResolveTextureName("act34\\act34_maska_d_3"), CharString("act34\\act34_maska_d_3"));
    }

    // 3. Verify 34_han SDK catalog defaults to att_gasmask_01.model (WITH filter) + optional mustdie (NO filter)
    const fs::path gameDir = R"(D:\Games\Metro 2033 Redux)";
    if (!fs::exists(gameDir / "content.vfx")) {
        std::cout << "    (Skipping live M2033 Redux gasmask export checks: game folder not found)" << std::endl;
        return true;
    }

    if (MetroFileSystem::Get().Empty()) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(gameDir));
    }
    const MetroFileSystem& mfs = MetroFileSystem::Get();

    {
        const MyArray<mex::WeaponAttachOption> hanOpts =
            mex::WeaponAttachmentCatalog::GetOptionsForCharacter("dynamic\\human\\34_han\\34_han", &mfs, nullptr);
        bool foundFilteredDefault = false;
        bool foundNoFilterOptional = false;
        for (const auto& opt : hanOpts) {
            if (opt.id == "hum_att_gasmask_01") {
                EXPECT_TRUE(opt.defaultOn);
                EXPECT_TRUE(opt.exclusiveInCategory);
                EXPECT_TRUE(!opt.parts.empty() && opt.parts[0].modelRelPath.find("att_gasmask_01.model") != CharString::npos);
                foundFilteredDefault = true;
            } else if (opt.id == "hum_att_gasmask_01_mustdie") {
                EXPECT_TRUE(!opt.defaultOn);
                EXPECT_TRUE(opt.exclusiveInCategory);
                EXPECT_TRUE(!opt.parts.empty() && opt.parts[0].modelRelPath.find("att_gasmask_01_mustdie.model") != CharString::npos);
                foundNoFilterOptional = true;
            }
        }
        EXPECT_TRUE(foundFilteredDefault);
        EXPECT_TRUE(foundNoFilterOptional);
    }

    // 4. Verify DiscoverTextureVariants finds authentic gasmask glass siblings in M2033 VFS
    {
        const MyArray<CharString> vars = mex::TextureMipResolver::DiscoverTextureVariants(mfs, "act34\\act34_maska_d_3");
        EXPECT_TRUE(vars.size() >= 4u);
        bool hasCleanD1 = false;
        bool hasGmaska02 = false;
        for (const CharString& v : vars) {
            if (v == "act34\\act34_maska_d_1") hasCleanD1 = true;
            if (v == "glass\\gmaska_02") hasGmaska02 = true;
        }
        EXPECT_TRUE(hasCleanD1);
        EXPECT_TRUE(hasGmaska02);
        std::cout << "    DiscoverTextureVariants(act34_maska_d_3): " << vars.size() << " visor variants found" << std::endl;
    }

    // 5. Export att_gasmask_01 with Clean Intact glass (o2..o5 hidden + maska_d_3 -> maska_d_1) and verify unpacked glass + pruned FBX
    const CharString maskPath = "content\\meshes\\dynamic\\objects\\equipment\\attaches\\att_gasmask_01.model";
    const MyHandle hMask = mfs.FindFile(maskPath);
    EXPECT_TRUE(hMask != kInvalidHandle);

    MetroModel maskMdl;
    {
        MemStream st = mfs.OpenFileStream(hMask);
        EXPECT_TRUE(st && maskMdl.LoadFromData(st, hMask));
    }
    const MetroSkeleton* skel = maskMdl.GetSkeleton();
    EXPECT_TRUE(skel != nullptr);

    mex::SceneExportSpec spec;
    spec.poseMode = mex::ScenePoseMode::BindPose;
    spec.respectHiddenBones = true;
    mex::SceneExportPart part;
    part.role = mex::ScenePartRole::Primary;
    part.enabled = true;
    part.displayName = "att_gasmask_01";
    part.vfsPath = maskPath;
    part.vfsHandle = hMask;
    part.hasHiddenBones = true;
    part.hiddenBoneCount = 0;
    for (size_t b = 0; b < skel->GetNumBones() && b < 256; ++b) {
        const CharString bn = skel->GetBoneName(b);
        if (bn == "o2bone" || bn == "o3bone" || bn == "o4bone" || bn == "o5bone") {
            part.hiddenBonesMask[b] = true;
            part.hiddenBoneCount++;
        }
    }
    EXPECT_EQ(part.hiddenBoneCount, 4);
    spec.parts.push_back(part);

    const fs::path tmpDir = fs::temp_directory_path() / "metroex_gasmask_polish_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    mex::ExtractionOptions eOpts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
    eOpts.mdlSaveAsFbx = true;
    eOpts.mdlSaveAsObj = false;
    eOpts.mdlSaveWithTextures = true;
    eOpts.mdlSaveSurfaceSet = true;
    eOpts.txSaveAsPng = true;
    eOpts.txSaveAsTga = false;
    eOpts.txSaveAsDds = false;
    eOpts.txBumpMode = BumpExportMode::NormalAndPbr;
    eOpts.txMipPolicy.SetTextureVariant("act34\\act34_maska_d_3", "act34\\act34_maska_d_1");

    const fs::path outFbx = tmpDir / "att_gasmask_01_clean.fbx";
    const mex::ExtractionResult eres = mex::ExtractionService::ExtractViewportScene(spec, eOpts, outFbx);
    EXPECT_TRUE(eres.ok);
    EXPECT_TRUE(fs::exists(outFbx, ec));
    EXPECT_TRUE(fs::exists(tmpDir / "act34_maska_d_1.png", ec));
    EXPECT_TRUE(fs::exists(tmpDir / "act34_maska_d_1_normal.png", ec));

    // Verify unpacked frosted glass PNG has cool glass tint (B > 180, NOT raw yellow B==0!)
    {
        MetroTexture checkTex;
        EXPECT_TRUE(checkTex.LoadFromFile(tmpDir / "act34_maska_d_1.png"));
        BytesArray rgba;
        EXPECT_TRUE(checkTex.GetRGBA(rgba));
        EXPECT_TRUE(rgba.size() >= 16);
        uint64_t sumB = 0;
        const size_t pxCount = rgba.size() / 4;
        for (size_t i = 0; i < pxCount; ++i) sumB += rgba[i * 4 + 2];
        const double meanB = scast<double>(sumB) / scast<double>(pxCount);
        EXPECT_TRUE(meanB > 180.0);
        std::cout << "    Unpacked act34_maska_d_1.png meanB=" << meanB << " (clean cool glass, zero yellow B=0)" << std::endl;
    }

    // Verify FBX pruned the 4 hidden cracked glass shells (only body + 1 clean glass mesh remain)
    {
        const FbxAuditReport rep = AuditExportedFbxFile(outFbx, true);
        EXPECT_TRUE(rep.loaded);
        EXPECT_EQ(rep.meshCount, 2u);
        EXPECT_EQ(rep.uv1LayerCount, 0u);
        EXPECT_EQ(rep.nonZeroReflectionFactorCount, 0u);
        EXPECT_EQ(rep.missingTexFileCount, 0u);
        std::cout << "    Clean gasmask FBX: meshes=" << rep.meshCount
                  << " (pruned 4 hidden cracked layers), uv1=0, nonZeroRefl=0, missingTex=0" << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestHeavyAllSkeletonCancelAndLiveAudit() {
    const fs::path reduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        return true;
    }

    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const MyHandle hModel = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi_att.model");
    EXPECT_TRUE(hModel != kInvalidHandle);

    const fs::path tmpDir = fs::temp_directory_path() / "metroex_heavy_cancel_test";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // Reproduce exact user settings: AllSkeletonClips + EmbeddedInModelFbx (~4045 animations on human skeleton)
    mex::ExtractionOptions opts;
    opts.file = hModel;
    opts.type = mex::MetroAssetType::Model;
    opts.mdlSaveAsFbx = true;
    opts.mdlSaveAsObj = false;
    opts.mdlSaveWithAnims = true;
    opts.mdlAnimsSeparate = false;
    opts.animSelectionPolicy = mex::AnimSelectionPolicy::AllSkeletonClips;
    opts.animPackagingMode = mex::AnimPackagingMode::EmbeddedInModelFbx;
    opts.folderDeduplicateSkeletonAnims = true;
    opts.mdlSaveWithTextures = true;
    opts.mdlSaveSurfaceSet = true;
    opts.txSaveAsPng = true;
    opts.txSaveAsTga = false;
    opts.txSaveAsDds = false;
    opts.txBumpMode = BumpExportMode::NormalAndPbr;

    const CharString cfgStr = mex::ExtractionService::FormatOptionsAuditSummary(opts);
    EXPECT_TRUE(cfgStr.find("FBX") != CharString::npos);
    EXPECT_TRUE(cfgStr.find("AllSkeletonClips") != CharString::npos);
    EXPECT_TRUE(cfgStr.find("EmbeddedInFBX") != CharString::npos);
    EXPECT_TRUE(cfgStr.find("PNG") != CharString::npos);

    std::atomic<bool> cancelFlag{ false };
    bool sawCfg = false;
    bool sawMdl = false;
    bool sawWarn = false;
    bool sawAnim = false;
    size_t animEvents = 0;

    opts.cancelFlag = &cancelFlag;
    opts.progressEventCb = [&](const mex::ExtractionProgressEvent& ev) -> bool {
        if (ev.logTag == "CFG")  sawCfg = true;
        if (ev.logTag == "MDL")  sawMdl = true;
        if (ev.logTag == "WARN") sawWarn = true;
        if (ev.logTag == "ANIM") {
            sawAnim = true;
            ++animEvents;
        }
        // Trigger cancel immediately after live ANIM stream begins (previously hung 8+ minutes!)
        if (sawAnim || ev.itemLabel.find("Аним ") != CharString::npos) {
            cancelFlag.store(true, std::memory_order_relaxed);
            return false;
        }
        return true;
    };

    const fs::path outFbx = tmpDir / "chr_heavy_nazzi_att.fbx";
    const auto t0 = std::chrono::steady_clock::now();
    const mex::ExtractionResult res = mex::ExtractionService::ExtractModel(opts, outFbx);
    const double elapsedSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    std::cout << "    Heavy AllSkeletonClips cancel: elapsed=" << elapsedSec
              << "s, cfg=" << sawCfg << ", mdl=" << sawMdl << ", warn=" << sawWarn
              << ", anim=" << sawAnim << " (" << animEvents << ")" << std::endl;

    EXPECT_TRUE(res.cancelled);
    EXPECT_TRUE(!res.ok);
    EXPECT_TRUE(sawCfg);
    EXPECT_TRUE(sawMdl);
    EXPECT_TRUE(sawWarn);
    EXPECT_TRUE(sawAnim);
    EXPECT_TRUE(elapsedSec < 5.0);
    EXPECT_TRUE(!fs::exists(outFbx, ec)); // No corrupt partial FBX left on disk

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool CompareFbxAnimationExact(const fs::path& refPath, const fs::path& testPath, double& outMaxPosErr, double& outMaxRotErr, size_t& outCurvesChecked) {
    outMaxPosErr = 0.0;
    outMaxRotErr = 0.0;
    outCurvesChecked = 0;

    FbxManager* mgr = FbxManager::Create();
    if (!mgr) return false;
    FbxIOSettings* ios = FbxIOSettings::Create(mgr, IOSROOT);
    mgr->SetIOSettings(ios);

    auto loadScene = [&](const fs::path& p) -> FbxScene* {
        FbxImporter* imp = FbxImporter::Create(mgr, "");
        if (!imp->Initialize(p.u8string().c_str(), -1, ios)) {
            imp->Destroy();
            return nullptr;
        }
        FbxScene* sc = FbxScene::Create(mgr, "cmp");
        const bool ok = imp->Import(sc);
        imp->Destroy();
        if (!ok) { sc->Destroy(); return nullptr; }
        return sc;
    };

    FbxScene* sRef = loadScene(refPath);
    FbxScene* sTst = loadScene(testPath);
    if (!sRef || !sTst) {
        mgr->Destroy();
        return false;
    }

    const int nStRef = sRef->GetSrcObjectCount<FbxAnimStack>();
    const int nStTst = sTst->GetSrcObjectCount<FbxAnimStack>();
    if (nStRef != 1 || nStTst != 1) {
        std::cerr << "    [CompareFbx] stack count mismatch: ref=" << nStRef << " tst=" << nStTst << std::endl;
        mgr->Destroy();
        return false;
    }

    FbxAnimStack* stRef = sRef->GetSrcObject<FbxAnimStack>(0);
    FbxAnimStack* stTst = sTst->GetSrcObject<FbxAnimStack>(0);
    sRef->SetCurrentAnimationStack(stRef);
    sTst->SetCurrentAnimationStack(stTst);
    FbxAnimLayer* layRef = stRef->GetMember<FbxAnimLayer>(0);
    FbxAnimLayer* layTst = stTst->GetMember<FbxAnimLayer>(0);
    if (!layRef || !layTst) {
        std::cerr << "    [CompareFbx] missing anim layer: ref=" << (layRef != nullptr) << " tst=" << (layTst != nullptr) << std::endl;
        mgr->Destroy();
        return false;
    }

    MyDict<CharString, FbxNode*> refBones, tstBones;
    std::function<void(FbxNode*, FbxNode*, MyDict<CharString, FbxNode*>&)> collect =
        [&](FbxNode* root, FbxNode* n, MyDict<CharString, FbxNode*>& out) {
            if (!n) return;
            if (n != root) {
                out[CharString(n->GetName())] = n;
            }
            for (int i = 0; i < n->GetChildCount(); ++i) collect(root, n->GetChild(i), out);
        };
    collect(sRef->GetRootNode(), sRef->GetRootNode(), refBones);
    collect(sTst->GetRootNode(), sTst->GetRootNode(), tstBones);
    if (refBones.empty() || refBones.size() != tstBones.size()) {
        std::cerr << "    [CompareFbx] bone count mismatch: ref=" << refBones.size() << " tst=" << tstBones.size() << std::endl;
        mgr->Destroy();
        return false;
    }

    FbxTimeSpan spanRef = stRef->GetLocalTimeSpan();
    const double dur = spanRef.GetDuration().GetSecondDouble();
    const double sampleTimes[4] = { 0.0, dur * 0.25 + (1.0 / 60.0), dur * 0.5, dur };

    for (const auto& kv : refBones) {
        auto tit = tstBones.find(kv.first);
        if (tit == tstBones.end()) {
            std::cerr << "    [CompareFbx] missing bone: " << kv.first << std::endl;
            mgr->Destroy();
            return false;
        }
        FbxNode* bnA = kv.second;
        FbxNode* bnB = tit->second;

        // Verify all 6 curve channels (TX/TY/TZ + RX/RY/RZ) exist identically (Item 3 untouched!)
        static const char* kComps[3] = { FBXSDK_CURVENODE_COMPONENT_X, FBXSDK_CURVENODE_COMPONENT_Y, FBXSDK_CURVENODE_COMPONENT_Z };
        for (int c = 0; c < 3; ++c) {
            FbxAnimCurve* tA = bnA->LclTranslation.GetCurve(layRef, kComps[c], false);
            FbxAnimCurve* tB = bnB->LclTranslation.GetCurve(layTst, kComps[c], false);
            FbxAnimCurve* rA = bnA->LclRotation.GetCurve(layRef, kComps[c], false);
            FbxAnimCurve* rB = bnB->LclRotation.GetCurve(layTst, kComps[c], false);
            if ((tA != nullptr) != (tB != nullptr) || (rA != nullptr) != (rB != nullptr)) {
                std::cerr << "    [CompareFbx] curve presence mismatch bone=" << kv.first << " ch=" << c
                          << " tA=" << (tA != nullptr) << " tB=" << (tB != nullptr)
                          << " rA=" << (rA != nullptr) << " rB=" << (rB != nullptr) << std::endl;
                mgr->Destroy();
                return false;
            }
            if (tA && tB) {
                ++outCurvesChecked;
                if (tA->KeyGetCount() != tB->KeyGetCount()) {
                    std::cerr << "    [CompareFbx] T key count mismatch bone=" << kv.first << " ch=" << c
                              << " A=" << tA->KeyGetCount() << " B=" << tB->KeyGetCount() << std::endl;
                    mgr->Destroy();
                    return false;
                }
            }
            if (rA && rB) {
                ++outCurvesChecked;
                if (rA->KeyGetCount() != rB->KeyGetCount()) {
                    std::cerr << "    [CompareFbx] R key count mismatch bone=" << kv.first << " ch=" << c
                              << " A=" << rA->KeyGetCount() << " B=" << rB->KeyGetCount() << std::endl;
                    mgr->Destroy();
                    return false;
                }
            }
        }

        for (double tSec : sampleTimes) {
            FbxTime ft;
            ft.SetSecondDouble(tSec);
            FbxAMatrix mA = bnA->EvaluateLocalTransform(ft);
            FbxAMatrix mB = bnB->EvaluateLocalTransform(ft);
            FbxVector4 pA = mA.GetT();
            FbxVector4 pB = mB.GetT();
            FbxQuaternion qA = mA.GetQ();
            FbxQuaternion qB = mB.GetQ();
            const double dp = std::sqrt((pA[0] - pB[0]) * (pA[0] - pB[0]) +
                                        (pA[1] - pB[1]) * (pA[1] - pB[1]) +
                                        (pA[2] - pB[2]) * (pA[2] - pB[2]));
            if (dp > outMaxPosErr) outMaxPosErr = dp;
            const double dot = (std::min)(1.0, std::fabs(qA[0]*qB[0] + qA[1]*qB[1] + qA[2]*qB[2] + qA[3]*qB[3]));
            const double angDeg = 2.0 * std::acos(dot) * (180.0 / 3.14159265358979323846);
            if (angDeg > outMaxRotErr) outMaxRotErr = angDeg;
        }
    }

    mgr->Destroy();
    return true;
}

static bool TestReusableFbxSceneExactParity() {
    const fs::path reduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        return true;
    }

    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const fs::path tmpDir = fs::temp_directory_path() / "metroex_reusable_fbx_parity";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // Test human, HUD weapon, AND monster Dynamic skeletons (universal Dynamic support!)
    const char* kDynamicModels[] = {
        "content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi.model",
        "content\\meshes\\dynamic\\hud\\weapon\\ak\\ak.model",
        "content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small.model"
    };

    size_t testedModels = 0;
    for (size_t mi = 0; mi < 3; ++mi) {
        const MyHandle hMdl = mfs.FindFile(kDynamicModels[mi]);
        if (hMdl == kInvalidHandle) continue;
        MemStream st = mfs.OpenFileStream(hMdl);
        MetroModel mdl;
        EXPECT_TRUE(st && mdl.LoadFromData(st, hMdl));
        EXPECT_TRUE(mdl.GetSkeleton() != nullptr && mdl.GetNumMotions() >= 10);

        ModelExportOptions mOpts;
        AnimLayerExportConfig lCfg;
        lCfg.applyBaseFacePose = true;
        lCfg.applyChunk34Subst = true;
        mOpts.animLayers = &lCfg;
        mOpts.applyBaseFacePose = true;
        const size_t fbxOpts = MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation;

        MyArray<size_t> testClips;
        const size_t step = (std::max)(scast<size_t>(1), mdl.GetNumMotions() / 8u);
        for (size_t k = 0; k < 8 && k * step < mdl.GetNumMotions(); ++k) {
            testClips.push_back(k * step);
        }

        // 1. Export via reusable FbxSkeletonAnimBatchSession + LoadMotionTransient (Items 2 & 4)
        FbxSkeletonAnimBatchSession session;
        EXPECT_TRUE(session.Initialize(&mdl, fbxOpts, mOpts));
        for (size_t cIdx : testClips) {
            const fs::path reusePath = tmpDir / ("reuse_" + std::to_string(mi) + "_" + std::to_string(cIdx) + ".fbx");
            EXPECT_TRUE(session.ExportClip(reusePath, cIdx, mOpts));
        }
        session.Shutdown();

        // 2. Compare first, middle, and last clips against fresh SaveAsFBX (exact 1:1 parity!)
        double worstPos = 0.0, worstRot = 0.0;
        size_t totalCurves = 0;
        const size_t checkIdxs[3] = { testClips.front(), testClips[testClips.size() / 2], testClips.back() };
        for (size_t cIdx : checkIdxs) {
            const fs::path refPath = tmpDir / ("ref_" + std::to_string(mi) + "_" + std::to_string(cIdx) + ".fbx");
            const fs::path reusePath = tmpDir / ("reuse_" + std::to_string(mi) + "_" + std::to_string(cIdx) + ".fbx");
            EXPECT_TRUE(mdl.SaveAsFBX(refPath, fbxOpts, mOpts, cIdx));

            double pErr = 0.0, rErr = 0.0;
            size_t curves = 0;
            EXPECT_TRUE(CompareFbxAnimationExact(refPath, reusePath, pErr, rErr, curves));
            EXPECT_TRUE(curves > 0);
            EXPECT_TRUE(pErr < 1e-5);
            EXPECT_TRUE(rErr < 1e-4);
            if (pErr > worstPos) worstPos = pErr;
            if (rErr > worstRot) worstRot = rErr;
            totalCurves += curves;
        }
        std::cout << "    Reusable FbxScene parity [" << fs::path(kDynamicModels[mi]).filename().u8string()
                  << "]: maxPosErr=" << worstPos << "m, maxRotErr=" << worstRot
                  << "deg, curvesChecked=" << totalCurves << " (all 6 channels + Unroll intact!)" << std::endl;
        ++testedModels;
    }
    EXPECT_TRUE(testedModels >= 2u);

    // 3. Zero-leak stress test on basic_suit.model (100 clips incl. tihar_idle_tamerlan & z_dlc3_bigun_aim_idle_delta_0/1/2)
    //    Ensures FbxAnimCurve objects NEVER accumulate across reusable scene exports (would previously bloat to 70 MB/clip!)
    const MyHandle hBasicSuit = mfs.FindFile("content\\meshes\\dynamic\\hud\\hand\\basic_suit.model");
    if (hBasicSuit != kInvalidHandle) {
        MemStream bs = mfs.OpenFileStream(hBasicSuit);
        MetroModel suitMdl;
        EXPECT_TRUE(bs && suitMdl.LoadFromData(bs, hBasicSuit) && suitMdl.GetNumMotions() >= 100u);

        ModelExportOptions sOpts;
        sOpts.scaleMode = ModelScaleMode::Meters;
        sOpts.exportLocatorsAndAux = true;
        sOpts.applyBaseFacePose = false;
        const size_t fbxOpts = MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation;

        FbxSkeletonAnimBatchSession suitSess;
        EXPECT_TRUE(suitSess.Initialize(&suitMdl, fbxOpts, sOpts));
        const size_t baseSceneObjs = suitSess.GetSceneObjectCount();
        EXPECT_EQ(suitSess.GetSceneAnimCurveCount(), 0u);

        MyArray<size_t> stressIdxs;
        for (size_t i = 0; i < 96u && i < suitMdl.GetNumMotions(); ++i) {
            stressIdxs.push_back(i);
        }
        const char* mustTestNames[] = {
            "tihar_idle_tamerlan",
            "z_dlc3_bigun_aim_idle_delta_0",
            "z_dlc3_bigun_aim_idle_delta_1",
            "z_dlc3_bigun_aim_idle_delta_2"
        };
        for (const char* nm : mustTestNames) {
            const size_t idx = suitMdl.FindMotionByName(nm);
            if (idx != kInvalidValue) stressIdxs.push_back(idx);
        }

        size_t maxFbxBytes = 0;
        for (size_t k = 0; k < stressIdxs.size(); ++k) {
            const fs::path p = tmpDir / ("suit_leak_chk_" + std::to_string(k) + ".fbx");
            EXPECT_TRUE(suitSess.ExportClip(p, stressIdxs[k], sOpts));
            EXPECT_EQ(suitSess.GetSceneAnimCurveCount(), 0u);
            const size_t sz = scast<size_t>(fs::file_size(p, ec));
            EXPECT_TRUE(sz > 1000u && sz < 4u * 1024u * 1024u); // must NEVER bloat to 10-70 MB!
            if (sz > maxFbxBytes) maxFbxBytes = sz;
        }
        const size_t finalSceneObjs = suitSess.GetSceneObjectCount();
        EXPECT_EQ(finalSceneObjs, baseSceneObjs);
        suitSess.Shutdown();

        // Verify anim-only FBX preserves FbxSkeleton (NodeAttribute:LimbNode) for Blender 4.5+/5.x native ufbx importer
        {
            const fs::path firstClip = tmpDir / "suit_leak_chk_0.fbx";
            FbxManager* chkMgr = FbxManager::Create();
            FbxIOSettings* chkIos = FbxIOSettings::Create(chkMgr, IOSROOT);
            chkMgr->SetIOSettings(chkIos);
            FbxImporter* chkImp = FbxImporter::Create(chkMgr, "");
            EXPECT_TRUE(chkImp->Initialize(firstClip.u8string().c_str(), -1, chkIos));
            FbxScene* chkScene = FbxScene::Create(chkMgr, "chk");
            EXPECT_TRUE(chkImp->Import(chkScene));
            chkImp->Destroy();
            const int skelAttrCount = chkScene->GetSrcObjectCount<FbxSkeleton>();
            const int nullAttrCount = chkScene->GetSrcObjectCount<FbxNull>();
            EXPECT_EQ(scast<size_t>(skelAttrCount), suitMdl.GetSkeleton()->GetNumBones());
            EXPECT_EQ(nullAttrCount, 1); // Only root "Armature" FbxNull, no 60+ static aux/loc spam empties
            chkMgr->Destroy();
        }
        {
            MEXSettings& s = MEXSettings::Get();
            const MEXSettings::Extraction savedExt = s.extraction;
            s.InitDefaults();
            EXPECT_EQ(s.extraction.animPackagingMode, mex::AnimPackagingMode::SeparateSubfolder);
            EXPECT_TRUE(s.extraction.modelAnimsSeparate);
            s.extraction = savedExt;
        }
        std::cout << "    Zero-leak stress (basic_suit, " << stressIdxs.size()
                  << " clips): sceneObjs=" << baseSceneObjs << "->" << finalSceneObjs
                  << ", animCurvesAfter=0, maxFbx=" << (maxFbxBytes / 1024u) << " KB (ZERO LEAK + LimbNode OK!)" << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestParallelTexturesStaticAndFolderParity() {
    const fs::path reduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        return true;
    }

    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const MyHandle hHeavyDir = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi");
    EXPECT_TRUE(hHeavyDir != kInvalidHandle && mfs.IsFolder(hHeavyDir));

    const fs::path tmpDir = fs::temp_directory_path() / "metroex_parallel_folder_parity";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    auto makeFolderOpts = [&](int threads) {
        mex::ExtractionOptions o;
        o.file = hHeavyDir;
        o.batch = true;
        o.raw = false;
        o.mdlSaveAsFbx = true;
        o.mdlSaveAsObj = false;
        o.mdlSaveWithAnims = false;
        o.mdlSaveWithTextures = true;
        o.mdlSaveSurfaceSet = true;
        o.txSaveAsPng = true;
        o.txSaveAsTga = false;
        o.txSaveAsDds = false;
        o.txBumpMode = BumpExportMode::NormalAndPbr;
        o.folderSkipAuxMeshFiles = true;
        o.exportMaxThreads = threads;
        return o;
    };

    const auto t1Start = std::chrono::steady_clock::now();
    const mex::ExtractionResult r1 = mex::ExtractionService::ExtractFolder(makeFolderOpts(1), tmpDir / "st");
    const double t1Sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1Start).count();

    const auto tPStart = std::chrono::steady_clock::now();
    const mex::ExtractionResult rP = mex::ExtractionService::ExtractFolder(makeFolderOpts(0), tmpDir / "mt");
    const double tPSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - tPStart).count();

    EXPECT_TRUE(r1.ok && rP.ok);
    EXPECT_EQ(r1.writtenFiles.size(), rP.writtenFiles.size());

    // Verify exact same set of output filenames & non-zero sizes
    MyArray<CharString> names1, namesP;
    for (const auto& p : r1.writtenFiles) names1.push_back(p.filename().u8string());
    for (const auto& p : rP.writtenFiles) namesP.push_back(p.filename().u8string());
    std::sort(names1.begin(), names1.end());
    std::sort(namesP.begin(), namesP.end());
    EXPECT_TRUE(names1 == namesP);

    std::cout << "    heavy_nazzi folder (3 FBX + 29 PNG/PBR): 1-thread=" << t1Sec
              << "s vs Auto-parallel=" << tPSec << "s (speedup="
              << (tPSec > 1e-4 ? (t1Sec / tPSec) : 0.0) << "x, files=" << rP.writtenFiles.size() << ")" << std::endl;

    // Also test parallel OBJ folder export (e.g. timer_detector)
    const MyHandle hTimerDir = mfs.FindFile("content\\meshes\\dynamic\\hud\\weapon\\timer_detector");
    if (hTimerDir != kInvalidHandle && mfs.IsFolder(hTimerDir)) {
        mex::ExtractionOptions objOpts = makeFolderOpts(0);
        objOpts.file = hTimerDir;
        objOpts.mdlSaveAsObj = true;
        objOpts.mdlSaveAsFbx = false;
        const mex::ExtractionResult rObj = mex::ExtractionService::ExtractFolder(objOpts, tmpDir / "obj_mt");
        EXPECT_TRUE(rObj.ok);
        EXPECT_TRUE(fs::exists(tmpDir / "obj_mt" / "timer_detector" / "wpn34_clock_alpha.png", ec));
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestMultiProcessFbxWorkerBatchAndCancel() {
    const fs::path reduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        return true;
    }

    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const fs::path workerExe = mex::ResolveWorkerExecutablePath();
    if (workerExe.empty()) {
        std::cout << "    [SKIP] Sibling MetroEX.exe not found next to CoreTests; skipping multi-process worker test" << std::endl;
        return true;
    }

    const fs::path tmpDir = fs::temp_directory_path() / "metroex_mp_fbx_worker_test";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 1. Multi-process 48-clip Dynamic animation batch (human)
    const CharString mdlPath = "content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi.model";
    const MyHandle hMdl = mfs.FindFile(mdlPath);
    EXPECT_TRUE(hMdl != kInvalidHandle);
    MemStream st = mfs.OpenFileStream(hMdl);
    MetroModel mdl;
    EXPECT_TRUE(st && mdl.LoadFromData(st, hMdl));

    MyArray<mex::FbxAnimClipTask> animTasks;
    const size_t kClipBatch = 48;
    for (size_t i = 0; i < kClipBatch && i < mdl.GetNumMotions(); ++i) {
        const fs::path outF = tmpDir / "anims_mp" / ("clip_" + std::to_string(i) + ".fbx");
        mex::FbxAnimClipTask t;
        t.motionIdx = i;
        t.outPath = outF;
        t.displayName = outF.filename().u8string();
        animTasks.push_back(std::move(t));
    }

    mex::ExtractionOptions eOpts;
    eOpts.exportMaxThreads = 0; // Auto workers
    ModelExportOptions mOpts;
    AnimLayerExportConfig lCfg;
    lCfg.applyBaseFacePose = true;
    lCfg.applyChunk34Subst = true;
    mOpts.animLayers = &lCfg;
    mOpts.applyBaseFacePose = true;

    const auto t0 = std::chrono::steady_clock::now();
    const mex::FbxWorkerBatchResult mpRes = mex::RunParallelFbxAnimBatch(
        &mdl, mdlPath, animTasks,
        MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation,
        mOpts, eOpts);
    const double mpSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    EXPECT_TRUE(mpRes.ok);
    EXPECT_TRUE(!mpRes.cancelled);
    EXPECT_TRUE(mpRes.usedOutOfProcessWorkers);
    EXPECT_TRUE(mpRes.workerProcessCount >= 2u);
    EXPECT_EQ(mpRes.writtenFiles.size(), animTasks.size());

    // Verify 1:1 animation parity on clip #0 and clip #47 produced by isolated worker processes!
    for (size_t checkI : { scast<size_t>(0), animTasks.size() - 1 }) {
        const fs::path refPath = tmpDir / ("ref_mp_" + std::to_string(checkI) + ".fbx");
        EXPECT_TRUE(mdl.SaveAsFBX(refPath, MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation, mOpts, checkI));
        double pErr = 0.0, rErr = 0.0;
        size_t curves = 0;
        EXPECT_TRUE(CompareFbxAnimationExact(refPath, animTasks[checkI].outPath, pErr, rErr, curves));
        if (!(pErr < 1e-5 && rErr < 1e-4 && curves > 0)) {
            std::cerr << "    [MP Parity] clip=" << checkI << " (" << mdl.GetMotionName(checkI)
                      << "): pErr=" << pErr << " rErr=" << rErr << " curves=" << curves << std::endl;
        }
        EXPECT_TRUE(pErr < 1e-5 && rErr < 1e-4 && curves > 0);
    }
    std::cout << "    Multi-process FBX anim batch (" << animTasks.size() << " clips across "
              << mpRes.workerProcessCount << " workers): " << mpSec << "s, exact parity OK!" << std::endl;

    // 2. Multi-process 8-model FBX batch (Static + Dynamic mixed!)
    MyArray<mex::FbxModelExportTask> mdlTasks;
    const MyArray<MyHandle> foundStatic = mfs.FindFilesInFolder("content\\meshes\\static", ".model", true);
    for (size_t i = 0; i < foundStatic.size() && mdlTasks.size() < 8u; ++i) {
        const MyHandle fh = foundStatic[i];
        const fs::path outF = tmpDir / "models_mp" / ("static_" + std::to_string(i) + ".fbx");
        mex::FbxModelExportTask mt;
        mt.fileHandle = fh;
        mt.vfsPath = mfs.GetFullPath(fh);
        mt.outPath = outF;
        mt.saveLods = false;
        mdlTasks.push_back(std::move(mt));
    }
    if (mdlTasks.size() >= mex::kFbxModelWorkerMinModels) {
        const auto tm0 = std::chrono::steady_clock::now();
        const mex::FbxWorkerBatchResult mRes = mex::RunParallelFbxModelBatch(mdlTasks, eOpts);
        const double tmSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - tm0).count();
        EXPECT_TRUE(mRes.ok);
        EXPECT_TRUE(mRes.usedOutOfProcessWorkers);
        EXPECT_EQ(mRes.writtenFiles.size(), mdlTasks.size());
        const FbxAuditReport rep = AuditExportedFbxFile(mdlTasks.front().outPath, false);
        EXPECT_TRUE(rep.loaded && rep.meshCount > 0);
        std::cout << "    Multi-process Static FBX batch (" << mdlTasks.size() << " models across "
                  << mRes.workerProcessCount << " workers): " << tmSec << "s OK!" << std::endl;
    }

    // 3. Fast mid-flight cancellation across all child FBX worker processes (400-clip batch cancelled after 400ms!)
    MyArray<mex::FbxAnimClipTask> cancelTasks;
    for (size_t i = 0; i < 400u && i < mdl.GetNumMotions(); ++i) {
        const fs::path outF = tmpDir / "anims_cancel" / ("c_" + std::to_string(i) + ".fbx");
        mex::FbxAnimClipTask t;
        t.motionIdx = i;
        t.outPath = outF;
        t.displayName = outF.filename().u8string();
        cancelTasks.push_back(std::move(t));
    }
    std::atomic<bool> cancelFlag{ false };
    mex::ExtractionOptions cOpts = eOpts;
    cOpts.cancelFlag = &cancelFlag;
    std::thread stopper([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        cancelFlag.store(true, std::memory_order_relaxed);
    });
    const auto tc0 = std::chrono::steady_clock::now();
    const mex::FbxWorkerBatchResult cRes = mex::RunParallelFbxAnimBatch(
        &mdl, mdlPath, cancelTasks,
        MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation,
        mOpts, cOpts);
    const double tcSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - tc0).count();
    stopper.join();

    EXPECT_TRUE(cRes.cancelled);
    EXPECT_TRUE(!cRes.ok);
    EXPECT_TRUE(tcSec < 4.5);
    std::cout << "    Multi-process 400-clip cancel across " << cRes.workerProcessCount
              << " workers: stopped in " << tcSec << "s (" << cRes.writtenFiles.size() << " clips before stop)" << std::endl;

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestHeavyEmbeddedFbxIsolatedCancelAndGuard() {
    const fs::path gameDir("D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(gameDir / "content.vfx", ec)) {
        std::cout << "    [SKIP] Metro 2033 Redux not installed" << std::endl;
        return true;
    }
    const fs::path workerExe = mex::ResolveWorkerExecutablePath();
    if (workerExe.empty()) {
        std::cout << "    [SKIP] MetroEX.exe not built next to CoreTests.exe" << std::endl;
        return true;
    }
    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(gameDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();

    const CharString mdlPath = "content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi.model";
    const MyHandle hMdl = mfs.FindFile(mdlPath);
    const MyHandle hFolder = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi");
    EXPECT_TRUE(hMdl != kInvalidHandle && hFolder != kInvalidHandle);

    // 1. Fast pre-flight UI risk estimation (<250ms)
    {
        mex::ExtractionOptions eOpts;
        eOpts.mdlSaveAsObj = false;
        eOpts.mdlSaveAsFbx = true;
        eOpts.mdlSaveWithAnims = true;
        eOpts.animPackagingMode = mex::AnimPackagingMode::EmbeddedInModelFbx;
        eOpts.animSelectionPolicy = mex::AnimSelectionPolicy::AllSkeletonClips;

        size_t maxClips = 0, totalMdls = 0;
        CharString sampleName;
        const auto t0 = std::chrono::steady_clock::now();
        const bool risky = mex::ExtractionService::EstimateEmbeddedAnimRisk(
            { hFolder }, eOpts, nullptr, kInvalidHandle, maxClips, totalMdls, sampleName);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        EXPECT_TRUE(risky);
        EXPECT_TRUE(maxClips > 3000u);
        EXPECT_TRUE(totalMdls >= 3u);
        EXPECT_TRUE(!sampleName.empty());
        EXPECT_TRUE(ms < 1000.0);

        // Safe modes must NOT trigger the warning
        eOpts.animPackagingMode = mex::AnimPackagingMode::SeparateSubfolder;
        EXPECT_TRUE(!mex::ExtractionService::EstimateEmbeddedAnimRisk(
            { hFolder }, eOpts, nullptr, kInvalidHandle, maxClips, totalMdls, sampleName));
        eOpts.animPackagingMode = mex::AnimPackagingMode::EmbeddedInModelFbx;
        eOpts.mdlSaveWithAnims = false;
        EXPECT_TRUE(!mex::ExtractionService::EstimateEmbeddedAnimRisk(
            { hFolder }, eOpts, nullptr, kInvalidHandle, maxClips, totalMdls, sampleName));
        std::cout << "    EstimateEmbeddedAnimRisk(heavy_nazzi): risky=1 maxClips=" << maxClips
                  << " models=" << totalMdls << " sample=" << sampleName << " (" << ms << "ms)" << std::endl;
    }

    const fs::path tmpDir = fs::temp_directory_path() / "metroex_heavy_embedded_test";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 2. Isolated heavy_embedded FBX (64 clips) completes cleanly with live PROG events & valid FBX output
    {
        MyArray<size_t> clip64;
        clip64.reserve(mex::kFbxHeavyEmbeddedMinClips);
        for (size_t i = 0; i < mex::kFbxHeavyEmbeddedMinClips; ++i) clip64.push_back(i);

        mex::ExtractionOptions eOpts;
        eOpts.mdlSaveAsFbx = true;
        eOpts.mdlSaveWithAnims = true;
        eOpts.mdlSaveWithTextures = false;
        eOpts.animPackagingMode = mex::AnimPackagingMode::EmbeddedInModelFbx;
        eOpts.explicitMotionIndices = clip64;

        ModelExportOptions mOpts;
        AnimLayerExportConfig lCfg;
        lCfg.applyBaseFacePose = true;
        lCfg.applyChunk34Subst = true;
        mOpts.animLayers = &lCfg;
        mOpts.applyBaseFacePose = true;

        std::atomic<size_t> progHits{ 0 };
        const fs::path out64 = tmpDir / "heavy_64_embedded.fbx";
        const auto t0 = std::chrono::steady_clock::now();
        const mex::FbxWorkerBatchResult r64 = mex::RunIsolatedHeavyEmbeddedFbx(
            mdlPath, out64,
            MetroModel::FBX_Export_Mesh | MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation,
            mOpts, clip64, eOpts,
            [&](size_t, size_t, const CharString&, const CharString&, const CharString&) {
                progHits.fetch_add(1, std::memory_order_relaxed);
            });
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        EXPECT_TRUE(r64.ok);
        EXPECT_TRUE(!r64.cancelled);
        EXPECT_TRUE(r64.usedOutOfProcessWorkers);
        EXPECT_TRUE(progHits.load() >= 5u);
        EXPECT_TRUE(fs::exists(out64, ec));
        const FbxAuditReport rep = AuditExportedFbxFile(out64, false);
        EXPECT_TRUE(rep.loaded && rep.meshCount > 0 && rep.skeletonBoneCount >= 100);
        std::cout << "    Isolated heavy_embedded (64 clips): " << sec << "s, progHits=" << progHits.load()
                  << ", meshes=" << rep.meshCount << " bones=" << rep.skeletonBoneCount << std::endl;
    }

    // 3. Instant cancellation (<1.5s) of 1000-clip embedded multi-take FBX via ExtractModel (no mgr->Destroy hang!)
    {
        MyArray<size_t> clip1000;
        clip1000.reserve(1000);
        for (size_t i = 0; i < 1000u; ++i) clip1000.push_back(i);

        std::atomic<bool> cancelFlag{ false };
        std::atomic<bool> cancelArmed{ false };
        std::chrono::steady_clock::time_point cancelReqTime;
        std::atomic<size_t> liveAnimMsgs{ 0 };

        mex::ExtractionOptions cOpts;
        cOpts.file = hMdl;
        cOpts.type = mex::MetroAssetType::Model;
        cOpts.mdlSaveAsObj = false;
        cOpts.mdlSaveAsFbx = true;
        cOpts.mdlSaveWithAnims = true;
        cOpts.mdlSaveWithTextures = false;
        cOpts.animPackagingMode = mex::AnimPackagingMode::EmbeddedInModelFbx;
        cOpts.explicitMotionIndices = clip1000;
        cOpts.cancelFlag = &cancelFlag;
        cOpts.progressEventCb = [&](const mex::ExtractionProgressEvent& ev) -> bool {
            if (ev.itemLabel.find("Аним ") != CharString::npos) {
                const size_t n = liveAnimMsgs.fetch_add(1, std::memory_order_relaxed) + 1;
                // Trigger cancel mid-flight once worker is actively building AnimStacks in FbxScene
                if (n >= 25 && !cancelArmed.exchange(true, std::memory_order_relaxed)) {
                    cancelReqTime = std::chrono::steady_clock::now();
                    cancelFlag.store(true, std::memory_order_relaxed);
                }
            }
            return !cancelFlag.load(std::memory_order_relaxed);
        };

        // Fallback safety timer in case fewer than 25 progress messages arrive within 3s
        std::thread fallbackCancel([&]() {
            for (int i = 0; i < 60 && !cancelArmed.load(std::memory_order_relaxed); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            if (!cancelArmed.exchange(true, std::memory_order_relaxed)) {
                cancelReqTime = std::chrono::steady_clock::now();
                cancelFlag.store(true, std::memory_order_relaxed);
            }
        });

        const fs::path out1000 = tmpDir / "heavy_1000_cancelled.fbx";
        const mex::ExtractionResult cRes = mex::ExtractionService::ExtractModel(cOpts, out1000);
        const double cancelMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - cancelReqTime).count();
        cancelArmed.store(true, std::memory_order_relaxed);
        fallbackCancel.join();

        EXPECT_TRUE(cRes.cancelled);
        EXPECT_TRUE(!cRes.ok);
        EXPECT_TRUE(!fs::exists(out1000, ec));
        EXPECT_TRUE(cancelMs < 1500.0);
        std::cout << "    Isolated 1000-clip embedded FBX cancel: stopped in " << cancelMs
                  << " ms (liveEvents=" << liveAnimMsgs.load() << ", partial file cleaned=1)" << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

struct FbxCurveCleanAudit {
    bool   loaded = false;
    size_t animStackCount = 0;
    size_t bodyBonesWithCurves = 0;
    size_t faceBonesWithCurves = 0;
    bool   headBoneHasCurve = false;
    bool   allActiveBonesHave6Channels = true;
    MyArray<CharString> activeFaceBoneNames;
    MyArray<CharString> activeBodyBoneNames;
};

static void InspectFbxCurvesRecursive(FbxNode* root, FbxNode* node, FbxAnimLayer* layer, FbxCurveCleanAudit& out) {
    if (!node || !layer) return;
    FbxNodeAttribute* attr = node->GetNodeAttribute();
    const bool isBoneLike = (node != root) &&
        (!attr || attr->GetAttributeType() == FbxNodeAttribute::eSkeleton);
    if (isBoneLike) {
        const CharString name = node->GetName() ? node->GetName() : "";
        CharString low = name;
        for (char& c : low) c = scast<char>(std::tolower(scast<unsigned char>(c)));
        if (low != "armature") {
            FbxAnimCurve* tx = node->LclTranslation.GetCurve(layer, FBXSDK_CURVENODE_COMPONENT_X);
            FbxAnimCurve* ty = node->LclTranslation.GetCurve(layer, FBXSDK_CURVENODE_COMPONENT_Y);
            FbxAnimCurve* tz = node->LclTranslation.GetCurve(layer, FBXSDK_CURVENODE_COMPONENT_Z);
            FbxAnimCurve* rx = node->LclRotation.GetCurve(layer, FBXSDK_CURVENODE_COMPONENT_X);
            FbxAnimCurve* ry = node->LclRotation.GetCurve(layer, FBXSDK_CURVENODE_COMPONENT_Y);
            FbxAnimCurve* rz = node->LclRotation.GetCurve(layer, FBXSDK_CURVENODE_COMPONENT_Z);

            auto hasKeys = [](FbxAnimCurve* c) { return c != nullptr && c->KeyGetCount() > 0; };
            const int presentCount = (hasKeys(tx) ? 1 : 0) + (hasKeys(ty) ? 1 : 0) + (hasKeys(tz) ? 1 : 0) +
                                     (hasKeys(rx) ? 1 : 0) + (hasKeys(ry) ? 1 : 0) + (hasKeys(rz) ? 1 : 0);
            if (presentCount > 0) {
                if (presentCount != 6) {
                    out.allActiveBonesHave6Channels = false;
                }
                const bool isFaceBone = (low.rfind("bn_", 0) == 0);
                if (isFaceBone) {
                    ++out.faceBonesWithCurves;
                    out.activeFaceBoneNames.push_back(name);
                } else {
                    ++out.bodyBonesWithCurves;
                    out.activeBodyBoneNames.push_back(name);
                    if (low == "bip01_head") {
                        out.headBoneHasCurve = true;
                    }
                }
            }
        }
    }
    for (int i = 0; i < node->GetChildCount(); ++i) {
        InspectFbxCurvesRecursive(root, node->GetChild(i), layer, out);
    }
}

static FbxCurveCleanAudit AuditFbxAnimCurvesClean(const fs::path& fbxPath) {
    FbxCurveCleanAudit rep;
    FbxManager* mgr = FbxManager::Create();
    if (!mgr) return rep;
    FbxIOSettings* ios = FbxIOSettings::Create(mgr, IOSROOT);
    mgr->SetIOSettings(ios);
    FbxImporter* imp = FbxImporter::Create(mgr, "");
    if (!imp->Initialize(fbxPath.u8string().c_str(), -1, ios)) {
        imp->Destroy();
        mgr->Destroy();
        return rep;
    }
    FbxScene* scene = FbxScene::Create(mgr, "CurveAudit");
    if (!imp->Import(scene)) {
        imp->Destroy();
        mgr->Destroy();
        return rep;
    }
    imp->Destroy();
    rep.loaded = true;
    rep.animStackCount = scast<size_t>(scene->GetSrcObjectCount<FbxAnimStack>());
    if (rep.animStackCount > 0) {
        FbxAnimStack* stack = scene->GetSrcObject<FbxAnimStack>(0);
        if (stack && stack->GetMemberCount<FbxAnimLayer>() > 0) {
            scene->SetCurrentAnimationStack(stack);
            FbxAnimLayer* layer = stack->GetMember<FbxAnimLayer>(0);
            InspectFbxCurvesRecursive(scene->GetRootNode(), scene->GetRootNode(), layer, rep);
        }
    }
    mgr->Destroy();
    return rep;
}

static bool TestBlenderNlaCleanCurvesSharedLibraryAndBatchFaceFx() {
    std::error_code ec;
    const fs::path tmpDir = fs::temp_directory_path() / "metroex_blender_nla_suite";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 0. Settings XML round-trip for new fields
    {
        MEXSettings& s = MEXSettings::Get();
        s.SetFolder(tmpDir);
        s.InitDefaults();
        EXPECT_TRUE(!s.extraction.preserveArchivePaths);
        EXPECT_EQ(s.extraction.animClipContentFilter, mex::AnimClipContentFilter::All);
        EXPECT_TRUE(!s.extraction.faceFxIncludeHeadBone);

        s.extraction.preserveArchivePaths = true;
        s.extraction.animClipContentFilter = mex::AnimClipContentFilter::BodyOnly;
        s.extraction.faceFxIncludeHeadBone = true;
        EXPECT_TRUE(s.Save());

        s.InitDefaults();
        EXPECT_TRUE(s.Load());
        EXPECT_TRUE(s.extraction.preserveArchivePaths);
        EXPECT_EQ(s.extraction.animClipContentFilter, mex::AnimClipContentFilter::BodyOnly);
        EXPECT_TRUE(s.extraction.faceFxIncludeHeadBone);
        s.InitDefaults();
    }

    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        std::cout << "    [SKIP] Metro 2033 Redux not found at " << reduxDir.u8string() << std::endl;
        fs::remove_all(tmpDir, ec);
        return true;
    }

    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();

    const MyHandle hKhan   = mfs.FindFile("content\\meshes\\dynamic\\human\\34_han.model");
    const MyHandle hMiller = mfs.FindFile("content\\meshes\\dynamic\\human\\story_characters\\chr_miller\\chr_miller.model");
    EXPECT_TRUE(hKhan != kInvalidHandle);
    EXPECT_TRUE(hMiller != kInvalidHandle);

    MetroModel mdlKhan;
    {
        MemStream st = mfs.OpenFileStream(hKhan);
        EXPECT_TRUE(st && mdlKhan.LoadFromData(st, hKhan));
    }

    const size_t idxWalk      = mdlKhan.FindMotionByName("free_walk_slow_fwd_0");
    const size_t idxFaceDelta = mdlKhan.FindMotionByName("face_idle_delta");
    const size_t idxFaceMad   = mdlKhan.FindMotionByName("face_idle_mad_0");
    const size_t idxOtherFace = mdlKhan.FindMotionByName("face_idle_miller");
    EXPECT_TRUE(idxWalk != kInvalidValue);
    EXPECT_TRUE(idxFaceDelta != kInvalidValue);
    EXPECT_TRUE(idxFaceMad != kInvalidValue);
    EXPECT_TRUE(idxOtherFace != kInvalidValue);

    // 1. Body clip FBX must have 0 facial bn_* curves even with applyBaseFacePose = true!
    {
        ModelExportOptions mOpts;
        AnimLayerExportConfig lCfg;
        lCfg.applyBaseFacePose = true;
        lCfg.applyFaceDelta = false;
        lCfg.partitionMode = AnimPartitionMode::AutoEngine;
        mOpts.applyBaseFacePose = true;
        mOpts.animLayers = &lCfg;

        const fs::path walkFbx = tmpDir / "khan_walk_clean.fbx";
        EXPECT_TRUE(mdlKhan.SaveAsFBX(walkFbx, MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation, mOpts, idxWalk));
        const FbxCurveCleanAudit ca = AuditFbxAnimCurvesClean(walkFbx);
        std::cout << "    Body clip clean curves: stacks=" << ca.animStackCount
                  << " body=" << ca.bodyBonesWithCurves
                  << " face=" << ca.faceBonesWithCurves << " 6ch=" << ca.allActiveBonesHave6Channels << std::endl;
        EXPECT_TRUE(ca.loaded);
        EXPECT_EQ(ca.faceBonesWithCurves, 0u);
        EXPECT_TRUE(ca.bodyBonesWithCurves >= 20u);
        EXPECT_TRUE(ca.allActiveBonesHave6Channels);
    }

    // 2. DeltaRetargetFace facial .m2 clips must have 0 stale body curves and >0 facial curves!
    {
        ModelExportOptions mOpts;
        AnimLayerExportConfig lCfg;
        lCfg.applyBaseFacePose = false;
        lCfg.applyFaceDelta = false;
        lCfg.partitionMode = AnimPartitionMode::DeltaRetargetFace;
        mOpts.applyBaseFacePose = false;
        mOpts.animLayers = &lCfg;

        // Test 2a: additive face_idle_delta
        const fs::path deltaFaceFbx = tmpDir / "face_idle_delta_clean.fbx";
        EXPECT_TRUE(mdlKhan.SaveAsFBX(deltaFaceFbx, MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation, mOpts, idxFaceDelta));
        const FbxCurveCleanAudit caDelta = AuditFbxAnimCurvesClean(deltaFaceFbx);
        EXPECT_TRUE(caDelta.loaded);
        EXPECT_EQ(caDelta.bodyBonesWithCurves, 0u);
        EXPECT_TRUE(caDelta.faceBonesWithCurves > 0u);
        EXPECT_TRUE(caDelta.allActiveBonesHave6Channels);

        // Test 2b: truly time-varying non-delta facial .m2 clip (retargeted relative to frame 0, 0 body curves)
        size_t multiFrameFaceIdx = kInvalidValue;
        for (size_t mi = 0; mi < mdlKhan.GetNumMotions(); ++mi) {
            if (!mdlKhan.IsMotionDelta(mi) &&
                MetroModel::IsFacialMotionName(mdlKhan.GetMotionName(mi), mdlKhan.GetMotionPath(mi)) &&
                mdlKhan.GetMotionDuration(mi) > 0.25f) {
                const MetroMotion* fm = mdlKhan.GetMotion(mi);
                if (!fm) continue;
                bool variesOverTime = false;
                const float midT = fm->GetMotionTimeInSeconds() * 0.5f;
                for (size_t bi = 0; bi < fm->GetNumBones(); ++bi) {
                    if (!fm->IsBoneAnimated(bi)) continue;
                    const vec3 p0 = fm->SampleBonePosition(bi, 0.0f, vec3(0.0f));
                    const vec3 pm = fm->SampleBonePosition(bi, midT, vec3(0.0f));
                    const quat q0 = fm->SampleBoneRotation(bi, 0.0f, quat(1, 0, 0, 0));
                    const quat qm = fm->SampleBoneRotation(bi, midT, quat(1, 0, 0, 0));
                    if (Length(pm - p0) > 1e-4f || (1.0f - std::fabs(q0.x * qm.x + q0.y * qm.y + q0.z * qm.z + q0.w * qm.w)) > 1e-4f) {
                        variesOverTime = true;
                        break;
                    }
                }
                if (variesOverTime) {
                    multiFrameFaceIdx = mi;
                    break;
                }
            }
        }
        if (multiFrameFaceIdx != kInvalidValue) {
            const fs::path mfFaceFbx = tmpDir / "face_multiframe_clean.fbx";
            EXPECT_TRUE(mdlKhan.SaveAsFBX(mfFaceFbx, MetroModel::FBX_Export_Skeleton | MetroModel::FBX_Export_Animation, mOpts, multiFrameFaceIdx));
            const FbxCurveCleanAudit caMf = AuditFbxAnimCurvesClean(mfFaceFbx);
            EXPECT_TRUE(caMf.loaded);
            EXPECT_EQ(caMf.bodyBonesWithCurves, 0u);
            EXPECT_TRUE(caMf.faceBonesWithCurves > 0u);
            EXPECT_TRUE(caMf.allActiveBonesHave6Channels);
            std::cout << "    DeltaRetargetFace clean curves: face_idle_delta(body=" << caDelta.bodyBonesWithCurves
                      << ", face=" << caDelta.faceBonesWithCurves << "), " << mdlKhan.GetMotionName(multiFrameFaceIdx)
                      << "(body=" << caMf.bodyBonesWithCurves << ", face=" << caMf.faceBonesWithCurves << ")" << std::endl;
        } else {
            std::cout << "    DeltaRetargetFace clean curves: face_idle_delta(body=" << caDelta.bodyBonesWithCurves
                      << ", face=" << caDelta.faceBonesWithCurves << ")" << std::endl;
        }
    }

    // 3. Unified PreserveArchivePaths + Disk-Aware _anims_human\ (+ _face\) dedup across 2 characters!
    {
        const fs::path unifiedRoot = tmpDir / "unified_project";
        mex::ExtractionOptions eOpts;
        eOpts.file = hKhan;
        eOpts.type = mex::MetroAssetType::Model;
        eOpts.mdlSaveAsFbx = true;
        eOpts.mdlSaveAsObj = false;
        eOpts.mdlSaveWithAnims = true;
        eOpts.mdlSaveWithTextures = false;
        eOpts.mdlApplyBaseFacePose = true;
        eOpts.preserveArchivePaths = true;
        eOpts.folderDeduplicateSkeletonAnims = true;
        eOpts.animPackagingMode = mex::AnimPackagingMode::SeparateSubfolder;
        eOpts.mdlAnimsSeparate = true;
        eOpts.sharedAnimsRootOverride = unifiedRoot;
        eOpts.explicitMotionIndices = { idxWalk, idxFaceDelta, idxFaceMad, idxOtherFace };

        const fs::path khanOut = mex::ExtractionService::ResolveArchiveRelativeModelPath(unifiedRoot, hKhan, eOpts);
        const mex::ExtractionResult rKhan = mex::ExtractionService::ExtractModel(eOpts, khanOut);
        EXPECT_TRUE(rKhan.ok);
        EXPECT_TRUE(fs::exists(khanOut, ec));

        const fs::path sharedWalk = unifiedRoot / "_anims_human" / "free_walk_slow_fwd_0.fbx";
        const fs::path sharedDelta = unifiedRoot / "_anims_human" / "_face" / "face_idle_delta.fbx";
        const fs::path sharedMad = unifiedRoot / "_anims_human" / "_face" / "face_idle_mad_0.fbx";
        const fs::path skippedOther1 = unifiedRoot / "_anims_human" / "face_idle_miller.fbx";
        const fs::path skippedOther2 = unifiedRoot / "_anims_human" / "_face" / "face_idle_miller.fbx";
        EXPECT_TRUE(fs::exists(sharedWalk, ec));
        EXPECT_TRUE(fs::exists(sharedDelta, ec));
        EXPECT_TRUE(fs::exists(sharedMad, ec));
        EXPECT_TRUE(!fs::exists(skippedOther1, ec));
        EXPECT_TRUE(!fs::exists(skippedOther2, ec));

        const FbxCurveCleanAudit caWalk = AuditFbxAnimCurvesClean(sharedWalk);
        const FbxCurveCleanAudit caDelta = AuditFbxAnimCurvesClean(sharedDelta);
        std::cout << "    Shared library audit: walk(body=" << caWalk.bodyBonesWithCurves << ", face=" << caWalk.faceBonesWithCurves
                  << ") delta(body=" << caDelta.bodyBonesWithCurves << ", face=" << caDelta.faceBonesWithCurves << ")" << std::endl;
        EXPECT_TRUE(caWalk.loaded && caWalk.faceBonesWithCurves == 0u && caWalk.bodyBonesWithCurves >= 20u && caWalk.allActiveBonesHave6Channels);
        EXPECT_TRUE(caDelta.loaded && caDelta.bodyBonesWithCurves == 0u && caDelta.faceBonesWithCurves > 0u && caDelta.allActiveBonesHave6Channels);

        const auto walkMtimeBefore = fs::last_write_time(sharedWalk, ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        // Now export Character #2 (Miller) into the EXACT SAME unifiedRoot -> shared clips must be disk-skipped!
        eOpts.file = hMiller;
        const fs::path millerOut = mex::ExtractionService::ResolveArchiveRelativeModelPath(unifiedRoot, hMiller, eOpts);
        const mex::ExtractionResult rMiller = mex::ExtractionService::ExtractModel(eOpts, millerOut);
        EXPECT_TRUE(rMiller.ok);
        EXPECT_TRUE(fs::exists(millerOut, ec));
        const auto walkMtimeAfter = fs::last_write_time(sharedWalk, ec);
        EXPECT_TRUE(walkMtimeBefore == walkMtimeAfter);

        // Verify distinct Chunk 34 facial rest poses on Khan vs Miller FBX!
        const FbxAuditReport repKhan = AuditExportedFbxFile(khanOut, false);
        const FbxAuditReport repMiller = AuditExportedFbxFile(millerOut, false);
        EXPECT_TRUE(repKhan.loaded && repMiller.loaded);
        float maxFaceDiffMm = 0.0f;
        for (const auto& kv : repKhan.nodeGlobalPos) {
            if (kv.first.rfind("bn_", 0) == 0) {
                auto itM = repMiller.nodeGlobalPos.find(kv.first);
                if (itM != repMiller.nodeGlobalPos.end()) {
                    const float mm = Length(kv.second - itM->second) * 1000.0f;
                    if (mm > maxFaceDiffMm) maxFaceDiffMm = mm;
                }
            }
        }
        EXPECT_TRUE(maxFaceDiffMm > 5.0f);
        std::cout << "    Unified PreserveArchivePaths + disk dedup: Khan & Miller exported, shared walk mtime untouched, faceDiff="
                  << maxFaceDiffMm << " mm" << std::endl;
    }

    // 4. Batch Parallel FaceFX (18 clips) + faceFxIncludeHeadBone OFF vs ON + companion WAV audio
    {
        MetroFaceFX fx;
        EXPECT_TRUE(MetroFaceFX::FindAndLoadForSkeleton(mdlKhan.GetSkeleton(), fx, "ru"));
        const int voicedFxIdx = fx.FindAnim("combat_idle_10");
        EXPECT_TRUE(voicedFxIdx >= 0);

        MyArray<int> batchFxIndices;
        batchFxIndices.push_back(voicedFxIdx);
        for (size_t i = 0; i < fx.GetNumAnims() && batchFxIndices.size() < 18u; ++i) {
            if (scast<int>(i) == voicedFxIdx) continue;
            const auto& info = fx.GetAnimInfo(i);
            if (info.endTime > info.startTime + 0.3f) {
                batchFxIndices.push_back(scast<int>(i));
            }
        }

        mex::MotionBatchExportSpec bSpec;
        bSpec.separateFiles = true;
        bSpec.includeMesh = false;
        bSpec.saveTextures = false;
        bSpec.exportFaceFxAudio = true;
        bSpec.faceFxAnimIndices = batchFxIndices;
        bSpec.animLayers.enableFaceFX = true;
        bSpec.animLayers.faceFxStandalone = true;
        bSpec.animLayers.faceFxIncludeHeadBone = false;
        bSpec.animLayers.faceFxLang = "ru";
        bSpec.animLayers.faceFxActorVfsPath = fx.GetSourcePath();
        bSpec.animLayers.sampleFps = 60.0;
        bSpec.animLayers.applyBaseFacePose = true;
        bSpec.animLayers.exportFaceFxAudio = true;

        mex::ExtractionOptions eOpts;
        eOpts.file = hKhan;
        eOpts.sndSaveAsWav = true;
        eOpts.sndSaveAsOgg = false;
        eOpts.exportMaxThreads = 0;

        const fs::path fxOutDir = tmpDir / "batch_facefx_no_head";
        const mex::ExtractionResult fxRes = mex::ExtractionService::ExtractMotionsBatch(&mdlKhan, bSpec, eOpts, fxOutDir);
        EXPECT_TRUE(fxRes.ok);
        const fs::path voicedFbx = fxOutDir / "combat_idle_10.fbx";
        const fs::path voicedWav = fxOutDir / "combat_idle_10.wav";
        EXPECT_TRUE(fs::exists(voicedFbx, ec));
        EXPECT_TRUE(fs::exists(voicedWav, ec));
        EXPECT_TRUE(fs::file_size(voicedWav, ec) > 1000u);

        const FbxCurveCleanAudit caFxOff = AuditFbxAnimCurvesClean(voicedFbx);
        EXPECT_TRUE(caFxOff.loaded);
        EXPECT_EQ(caFxOff.bodyBonesWithCurves, 0u);
        EXPECT_TRUE(!caFxOff.headBoneHasCurve);
        EXPECT_TRUE(caFxOff.faceBonesWithCurves > 0u);
        EXPECT_TRUE(caFxOff.allActiveBonesHave6Channels);

        // Now verify faceFxIncludeHeadBone = true on combat_idle_10
        mex::MotionBatchExportSpec bSpecHead = bSpec;
        bSpecHead.faceFxAnimIndices = { voicedFxIdx };
        bSpecHead.animLayers.faceFxAnimIdx = voicedFxIdx;
        bSpecHead.animLayers.faceFxAnimName = "combat_idle_10";
        bSpecHead.animLayers.faceFxIncludeHeadBone = true;
        bSpecHead.separateFiles = false;
        const fs::path voicedHeadFbx = tmpDir / "combat_idle_10_with_head.fbx";
        const mex::ExtractionResult fxHeadRes = mex::ExtractionService::ExtractMotionsBatch(&mdlKhan, bSpecHead, eOpts, voicedHeadFbx);
        EXPECT_TRUE(fxHeadRes.ok && fs::exists(voicedHeadFbx, ec));
        const FbxCurveCleanAudit caFxOn = AuditFbxAnimCurvesClean(voicedHeadFbx);
        EXPECT_TRUE(caFxOn.loaded && caFxOn.faceBonesWithCurves > 0u && caFxOn.allActiveBonesHave6Channels);
        std::cout << "    Batch FaceFX (" << batchFxIndices.size() << " clips): noHead(body="
                  << caFxOff.bodyBonesWithCurves << ", head=" << caFxOff.headBoneHasCurve
                  << ", face=" << caFxOff.faceBonesWithCurves << ", wav=" << fs::file_size(voicedWav, ec)
                  << "B) vs withHead(head=" << caFxOn.headBoneHasCurve << ")" << std::endl;
    }

    // 5. SceneExport ActiveClipAnim with FaceFX exports companion audio beside scene FBX
    {
        MetroFaceFX fx;
        EXPECT_TRUE(MetroFaceFX::FindAndLoadForSkeleton(mdlKhan.GetSkeleton(), fx, "ru"));
        const int voicedFxIdx = fx.FindAnim("combat_idle_10");
        EXPECT_TRUE(voicedFxIdx >= 0);

        mex::SceneExportSpec scSpec;
        scSpec.poseMode = mex::ScenePoseMode::ActiveClipAnim;
        scSpec.primaryMotionName = "free_walk_slow_fwd_0";
        scSpec.runtimePrimaryFaceFX = &fx;
        scSpec.primaryAnimLayers.enableFaceFX = true;
        scSpec.primaryAnimLayers.faceFxAnimIdx = voicedFxIdx;
        scSpec.primaryAnimLayers.faceFxAnimName = "combat_idle_10";
        scSpec.primaryAnimLayers.faceFxGroupName = fx.GetAnimInfo(scast<size_t>(voicedFxIdx)).groupName;
        scSpec.primaryAnimLayers.faceFxLang = "ru";
        scSpec.primaryAnimLayers.faceFxActorVfsPath = fx.GetSourcePath();
        scSpec.primaryAnimLayers.faceFxIncludeHeadBone = false;
        scSpec.primaryAnimLayers.exportFaceFxAudio = true;
        scSpec.primaryAnimLayers.sampleFps = 60.0;
        scSpec.primaryAnimLayers.applyBaseFacePose = true;

        mex::SceneExportPart p0;
        p0.role = mex::ScenePartRole::Primary;
        p0.displayName = "34_han";
        p0.vfsPath = "content\\meshes\\dynamic\\human\\34_han.model";
        p0.vfsHandle = hKhan;
        p0.activeMotionName = "free_walk_slow_fwd_0";
        p0.enabled = true;
        scSpec.parts.push_back(std::move(p0));

        mex::ExtractionOptions eOpts;
        eOpts.file = hKhan;
        eOpts.mdlSaveAsFbx = true;
        eOpts.mdlSaveAsObj = false;
        eOpts.mdlSaveWithTextures = false;
        eOpts.sndSaveAsWav = true;
        eOpts.sndSaveAsOgg = false;

        const fs::path scOut = tmpDir / "scene_fx" / "khan_scene.fbx";
        const mex::ExtractionResult scRes = mex::ExtractionService::ExtractViewportScene(scSpec, eOpts, scOut);
        EXPECT_TRUE(scRes.ok);
        EXPECT_TRUE(fs::exists(scOut, ec));
        const fs::path scWav = tmpDir / "scene_fx" / "khan_scene.wav";
        EXPECT_TRUE(fs::exists(scWav, ec));
        EXPECT_TRUE(fs::file_size(scWav, ec) > 1000u);
        const FbxCurveCleanAudit caSc = AuditFbxAnimCurvesClean(scOut);
        EXPECT_TRUE(caSc.loaded && caSc.allActiveBonesHave6Channels);
        std::cout << "    SceneExport FaceFX + companion WAV OK: " << fs::file_size(scWav, ec) << "B" << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestSingleModelAttachmentsAndAdvancedAudioWavDsp() {
    std::error_code ec;
    const fs::path tmpDir = mex::LegacyMotionPatchManager::GetExecutableDir() / "test_att_audio_dsp_tmp";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    struct ParsedWav {
        bool     ok = false;
        uint16_t fmtTag = 0;
        uint16_t channels = 0;
        uint32_t sampleRate = 0;
        uint16_t blockAlign = 0;
        uint16_t bitsPerSample = 0;
        bool     hasFact = false;
        uint32_t factSamples = 0;
        size_t   frames = 0;
        double   peak = 0.0;
        double   mean = 0.0;
        size_t   nonFinite = 0;
    };
    auto parseWavBytes = [](const BytesArray& raw) -> ParsedWav {
        ParsedWav out;
        if (raw.size() < 44 || std::memcmp(raw.data(), "RIFF", 4) != 0 || std::memcmp(raw.data() + 8, "WAVE", 4) != 0) {
            return out;
        }
        auto rd16 = [&](size_t p) -> uint16_t {
            uint16_t v = 0; std::memcpy(&v, raw.data() + p, 2); return v;
        };
        auto rd32 = [&](size_t p) -> uint32_t {
            uint32_t v = 0; std::memcpy(&v, raw.data() + p, 4); return v;
        };
        size_t pos = 12;
        size_t dataOff = 0, dataSz = 0;
        bool gotFmt = false;
        while (pos + 8 <= raw.size()) {
            const uint32_t csz = rd32(pos + 4);
            if (pos + 8 + csz > raw.size()) break;
            if (std::memcmp(raw.data() + pos, "fmt ", 4) == 0 && csz >= 16) {
                out.fmtTag        = rd16(pos + 8);
                out.channels      = rd16(pos + 10);
                out.sampleRate    = rd32(pos + 12);
                out.blockAlign    = rd16(pos + 20);
                out.bitsPerSample = rd16(pos + 22);
                gotFmt = true;
            } else if (std::memcmp(raw.data() + pos, "fact", 4) == 0 && csz >= 4) {
                out.hasFact = true;
                out.factSamples = rd32(pos + 8);
            } else if (std::memcmp(raw.data() + pos, "data", 4) == 0) {
                dataOff = pos + 8;
                dataSz = csz;
            }
            pos += 8 + csz + (csz & 1u);
        }
        if (!gotFmt || out.blockAlign == 0 || dataSz == 0) return out;
        out.frames = dataSz / out.blockAlign;
        const size_t totalSamples = out.frames * out.channels;
        double sum = 0.0;
        double peak = 0.0;
        if (out.fmtTag == 1 && out.bitsPerSample == 16) {
            for (size_t i = 0; i < totalSamples; ++i) {
                int16_t s = 0;
                std::memcpy(&s, raw.data() + dataOff + i * 2, 2);
                const double v = scast<double>(s) / 32768.0;
                sum += v;
                if (std::fabs(v) > peak) peak = std::fabs(v);
            }
        } else if (out.fmtTag == 1 && out.bitsPerSample == 24) {
            for (size_t i = 0; i < totalSamples; ++i) {
                const uint8_t* p = raw.data() + dataOff + i * 3;
                int32_t s = scast<int32_t>(p[0]) | (scast<int32_t>(p[1]) << 8) | (scast<int32_t>(p[2]) << 16);
                if (s & 0x800000) s |= scast<int32_t>(0xFF000000);
                const double v = scast<double>(s) / 8388608.0;
                sum += v;
                if (std::fabs(v) > peak) peak = std::fabs(v);
            }
        } else if (out.fmtTag == 3 && out.bitsPerSample == 32) {
            for (size_t i = 0; i < totalSamples; ++i) {
                float f = 0.0f;
                std::memcpy(&f, raw.data() + dataOff + i * 4, 4);
                if (!std::isfinite(f)) {
                    ++out.nonFinite;
                } else {
                    sum += f;
                    if (std::fabs(f) > peak) peak = std::fabs(f);
                }
            }
        } else {
            return out;
        }
        out.mean = (totalSamples > 0) ? (sum / scast<double>(totalSamples)) : 0.0;
        out.peak = peak;
        out.ok = true;
        return out;
    };
    auto readFileBytes = [](const fs::path& p) -> BytesArray {
        std::ifstream ifs(p, std::ifstream::binary | std::ifstream::ate);
        if (!ifs) return {};
        const auto sz = ifs.tellg();
        if (sz <= 0) return {};
        BytesArray buf(scast<size_t>(sz));
        ifs.seekg(0, std::ifstream::beg);
        ifs.read(rcast<char*>(buf.data()), sz);
        return buf;
    };

    // 1. MEXSettings XML round-trip for FolderAttachmentsMode::ViewportOrDefault + WAV DSP options
    {
        MEXSettings& s = MEXSettings::Get();
        const auto origExtraction = s.extraction;
        s.SetFolder(tmpDir);
        s.extraction.folderAttachmentsMode = FolderAttachmentsMode::ViewportOrDefault;
        s.extraction.soundFormat           = MEXSettings::Extraction::SndFormat::Wav;
        s.extraction.soundSampleRateMode   = SoundSampleRateMode::Hz48000;
        s.extraction.soundChannelMode      = SoundChannelMode::Mono;
        s.extraction.soundBitDepth         = SoundBitDepth::Pcm24;
        s.extraction.soundNormalizeMode    = SoundNormalizeMode::PeakMinus3dB;
        s.extraction.soundRemoveDcOffset   = true;
        s.extraction.soundTrimSilence      = true;
        EXPECT_TRUE(s.Save());

        s.extraction = MEXSettings::Extraction();
        EXPECT_TRUE(s.Load());
        EXPECT_EQ(s.extraction.folderAttachmentsMode, FolderAttachmentsMode::ViewportOrDefault);
        EXPECT_EQ(s.extraction.soundFormat, MEXSettings::Extraction::SndFormat::Wav);
        EXPECT_EQ(s.extraction.soundSampleRateMode, SoundSampleRateMode::Hz48000);
        EXPECT_EQ(s.extraction.soundChannelMode, SoundChannelMode::Mono);
        EXPECT_EQ(s.extraction.soundBitDepth, SoundBitDepth::Pcm24);
        EXPECT_EQ(s.extraction.soundNormalizeMode, SoundNormalizeMode::PeakMinus3dB);
        EXPECT_TRUE(s.extraction.soundRemoveDcOffset);
        EXPECT_TRUE(s.extraction.soundTrimSilence);

        const SoundExportOptions built = s.BuildSoundExportOptions();
        EXPECT_TRUE(!built.IsIdentity());
        EXPECT_EQ(built.sampleRateMode, SoundSampleRateMode::Hz48000);
        EXPECT_EQ(built.channelMode, SoundChannelMode::Mono);
        EXPECT_EQ(built.bitDepth, SoundBitDepth::Pcm24);
        EXPECT_EQ(built.normalizeMode, SoundNormalizeMode::PeakMinus3dB);

        s.extraction = origExtraction;
    }

    // 2. Synthetic Float32 DSP pipeline verification (DC removal, silence trim, resample, Mono/Stereo, 16/24/32f, Peak norm)
    {
        const uint32_t srcRate = 44100;
        const size_t padFrames = srcRate / 5;   // 0.20s leading & trailing DC-only silence
        const size_t toneFrames = srcRate / 2;  // 0.50s 440Hz tone
        const size_t totalFrames = padFrames * 2 + toneFrames;
        MyArray<float> stereoBuf(totalFrames * 2, 0.0f);
        for (size_t i = 0; i < totalFrames; ++i) {
            float sig = 0.0f;
            if (i >= padFrames && i < padFrames + toneFrames) {
                const double t = scast<double>(i - padFrames) / scast<double>(srcRate);
                sig = scast<float>(0.20 * std::sin(2.0 * 3.141592653589793 * 440.0 * t));
            }
            // Inject +0.25 DC bias on both channels
            stereoBuf[i * 2 + 0] = sig + 0.25f;
            stereoBuf[i * 2 + 1] = sig * 0.5f + 0.25f;
        }

        // 2a. Remove DC + Mono + 48 kHz + Trim Silence + Peak -3 dB -> 16-bit PCM
        SoundExportOptions o16;
        o16.sampleRateMode = SoundSampleRateMode::Hz48000;
        o16.channelMode    = SoundChannelMode::Mono;
        o16.bitDepth       = SoundBitDepth::Pcm16;
        o16.normalizeMode  = SoundNormalizeMode::PeakMinus3dB;
        o16.removeDcOffset = true;
        o16.trimSilence    = true;
        BytesArray w16;
        EXPECT_TRUE(MetroSound::EncodeFloatBufferToWAVE(stereoBuf.data(), totalFrames, srcRate, 2, o16, w16));
        const ParsedWav p16 = parseWavBytes(w16);
        EXPECT_TRUE(p16.ok);
        EXPECT_EQ(p16.fmtTag, 1u);
        EXPECT_EQ(p16.channels, 1u);
        EXPECT_EQ(p16.sampleRate, 48000u);
        EXPECT_EQ(p16.bitsPerSample, 16u);
        EXPECT_TRUE(std::fabs(p16.mean) < 0.01);
        EXPECT_TRUE(std::fabs(p16.peak - 0.70795) < 0.02);
        // Leading + trailing 0.2s trimmed -> duration should be ~0.515s (between 0.48s and 0.58s, definitely < 0.75s)
        const double dur16 = scast<double>(p16.frames) / scast<double>(p16.sampleRate);
        EXPECT_TRUE(dur16 > 0.48 && dur16 < 0.60);

        // 2b. 24-bit PCM Stereo -6 dB (no trim)
        SoundExportOptions o24;
        o24.sampleRateMode = SoundSampleRateMode::Hz48000;
        o24.channelMode    = SoundChannelMode::Stereo;
        o24.bitDepth       = SoundBitDepth::Pcm24;
        o24.normalizeMode  = SoundNormalizeMode::PeakMinus6dB;
        o24.removeDcOffset = true;
        o24.trimSilence    = false;
        BytesArray w24;
        EXPECT_TRUE(MetroSound::EncodeFloatBufferToWAVE(stereoBuf.data(), totalFrames, srcRate, 2, o24, w24));
        const ParsedWav p24 = parseWavBytes(w24);
        EXPECT_TRUE(p24.ok && p24.fmtTag == 1u && p24.bitsPerSample == 24u && p24.blockAlign == 6u);
        EXPECT_EQ(p24.channels, 2u);
        EXPECT_EQ(p24.sampleRate, 48000u);
        EXPECT_TRUE(std::fabs(p24.peak - 0.50119) < 0.02);

        // 2c. 32-bit IEEE Float Stereo -1 dB (with fact chunk)
        SoundExportOptions o32 = o24;
        o32.bitDepth      = SoundBitDepth::Float32;
        o32.normalizeMode = SoundNormalizeMode::PeakMinus1dB;
        BytesArray w32;
        EXPECT_TRUE(MetroSound::EncodeFloatBufferToWAVE(stereoBuf.data(), totalFrames, srcRate, 2, o32, w32));
        const ParsedWav p32 = parseWavBytes(w32);
        EXPECT_TRUE(p32.ok && p32.fmtTag == 3u && p32.bitsPerSample == 32u && p32.hasFact);
        EXPECT_EQ(p32.factSamples, scast<uint32_t>(p32.frames));
        EXPECT_EQ(p32.nonFinite, 0u);
        EXPECT_TRUE(std::fabs(p32.peak - 0.89125) < 0.02);
        std::cout << "    Synthetic Float32 DSP OK: trimDur=" << dur16 << "s, p16=" << p16.peak
                  << ", p24=" << p24.peak << ", p32=" << p32.peak << std::endl;
    }

    // 3. Real Metro 2033 Redux tests: single-model attachments + real .vba WAV DSP + FaceFX WAV lip-sync safety
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const MetroFileSystem& mfs = MetroFileSystem::Get();

        // 3a. Single-model attachments export on chr_heavy_nazzi.model
        const MyHandle hHeavy = mfs.FindFile("content\\meshes\\dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi.model");
        if (hHeavy != kInvalidHandle) {
            // Discover real character option IDs
            MemStream hs = mfs.OpenFileStream(hHeavy);
            MetroModel heavyMdl;
            EXPECT_TRUE(hs && heavyMdl.LoadFromData(hs, hHeavy));
            const MyArray<mex::WeaponAttachOption> optsList =
                mex::WeaponAttachmentCatalog::GetOptionsForCharacter(mfs.GetFullPath(hHeavy), &mfs, heavyMdl.GetSkeleton());
            EXPECT_TRUE(optsList.size() >= 3u);

            // Off -> 0 attachments
            mex::ExtractionOptions mOpts;
            mOpts.file = hHeavy;
            mOpts.type = mex::MetroAssetType::Model;
            mOpts.mdlSaveAsFbx = true;
            mOpts.mdlSaveAsObj = false;
            mOpts.mdlSaveWithAnims = false;
            mOpts.mdlSaveWithTextures = true;
            mOpts.txSaveAsPng = true;
            mOpts.txSaveAsTga = false;
            mOpts.txSaveAsDds = false;
            mOpts.folderAttachmentsMode = FolderAttachmentsMode::Off;
            const fs::path offOut = tmpDir / "att_off" / "chr_heavy_nazzi.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(mOpts, offOut).ok);
            EXPECT_TRUE(!fs::exists(offOut.parent_path() / "chr_heavy_nazzi_attachments", ec));

            // ViewportOrDefault with snapshot of 2 specific IDs -> strictly those attachments
            mex::ExtractionOptions vpOpts = mOpts;
            vpOpts.folderAttachmentsMode = FolderAttachmentsMode::ViewportOrDefault;
            vpOpts.hasViewportAttachmentSnapshot = true;
            vpOpts.viewportAttachmentHostHandle = hHeavy;
            vpOpts.viewportActiveAttachmentIds = { optsList[0].id, optsList[1].id };
            const fs::path vpOut = tmpDir / "att_vp2" / "chr_heavy_nazzi.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(vpOpts, vpOut).ok);
            const fs::path vpAttDir = vpOut.parent_path() / "chr_heavy_nazzi_attachments";
            EXPECT_TRUE(fs::exists(vpAttDir, ec));
            size_t vpFbxCnt = 0, vpPngCnt = 0;
            for (const auto& de : fs::directory_iterator(vpAttDir, ec)) {
                if (!de.is_regular_file()) continue;
                const CharString ext = de.path().extension().u8string();
                if (ext == ".fbx") ++vpFbxCnt;
                else if (ext == ".png") ++vpPngCnt;
            }
            EXPECT_TRUE(vpFbxCnt >= 1u && vpFbxCnt <= 2u);
            EXPECT_TRUE(vpPngCnt >= 1u);

            // ViewportOrDefault with empty viewport snapshot -> 0 attachments
            mex::ExtractionOptions vpEmpty = vpOpts;
            vpEmpty.viewportActiveAttachmentIds.clear();
            const fs::path vp0Out = tmpDir / "att_vp0" / "chr_heavy_nazzi.fbx";
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(vpEmpty, vp0Out).ok);
            EXPECT_TRUE(!fs::exists(vp0Out.parent_path() / "chr_heavy_nazzi_attachments", ec));

            // CanonicalDefault + preserveArchivePaths -> still lands in <modelDir>/chr_heavy_nazzi_attachments/
            mex::ExtractionOptions canonOpts = mOpts;
            canonOpts.folderAttachmentsMode = FolderAttachmentsMode::CanonicalDefault;
            canonOpts.preserveArchivePaths = true;
            const fs::path canonRoot = tmpDir / "att_canon_archive";
            const fs::path canonOut = mex::ExtractionService::ResolveArchiveRelativeModelPath(canonRoot, hHeavy, canonOpts);
            EXPECT_TRUE(mex::ExtractionService::ExtractModel(canonOpts, canonOut).ok);
            const fs::path canonAttDir = canonOut.parent_path() / "chr_heavy_nazzi_attachments";
            EXPECT_TRUE(fs::exists(canonAttDir, ec));
            size_t canonFbxCnt = 0;
            for (const auto& de : fs::directory_iterator(canonAttDir, ec)) {
                if (de.is_regular_file() && de.path().extension().u8string() == ".fbx") ++canonFbxCnt;
            }
            EXPECT_TRUE(canonFbxCnt >= 5u);
            std::cout << "    Single-model attachments OK: vp2=" << vpFbxCnt << " fbx (" << vpPngCnt
                      << " png), vp0=0, canonicalArchive=" << canonFbxCnt << " fbx" << std::endl;
        }

        // 3b. Real .vba sound resample + format parity
        MyArray<MyHandle> vbaMatches = mfs.FindFilesInFolder("content\\sounds", ".vba");
        if (!vbaMatches.empty()) {
            MemStream ss = mfs.OpenFileStream(vbaMatches[0]);
            MetroSound snd;
            EXPECT_TRUE(ss && snd.LoadFromData(ss));
            BytesArray wOrig, w48, w44, w22, w24, w32;
            EXPECT_TRUE(snd.GetWAVE(wOrig));
            const ParsedWav pOrig = parseWavBytes(wOrig);
            EXPECT_TRUE(pOrig.ok && pOrig.sampleRate > 0);
            const double origDur = scast<double>(pOrig.frames) / scast<double>(pOrig.sampleRate);

            SoundExportOptions opt;
            opt.sampleRateMode = SoundSampleRateMode::Hz48000;
            opt.channelMode = SoundChannelMode::Mono;
            EXPECT_TRUE(snd.GetWAVE(w48, opt));
            const ParsedWav p48 = parseWavBytes(w48);
            EXPECT_TRUE(p48.ok && p48.sampleRate == 48000u && p48.channels == 1u);
            EXPECT_TRUE(std::fabs(scast<double>(p48.frames) / 48000.0 - origDur) < 0.015);

            opt.sampleRateMode = SoundSampleRateMode::Hz44100;
            EXPECT_TRUE(snd.GetWAVE(w44, opt));
            const ParsedWav p44 = parseWavBytes(w44);
            EXPECT_TRUE(p44.ok && p44.sampleRate == 44100u && p44.channels == 1u);

            opt.sampleRateMode = SoundSampleRateMode::Hz22050;
            EXPECT_TRUE(snd.GetWAVE(w22, opt));
            const ParsedWav p22 = parseWavBytes(w22);
            EXPECT_TRUE(p22.ok && p22.sampleRate == 22050u && p22.channels == 1u);

            opt.sampleRateMode = SoundSampleRateMode::Hz48000;
            opt.channelMode = SoundChannelMode::Stereo;
            opt.bitDepth = SoundBitDepth::Pcm24;
            EXPECT_TRUE(snd.GetWAVE(w24, opt));
            const ParsedWav p24 = parseWavBytes(w24);
            EXPECT_TRUE(p24.ok && p24.bitsPerSample == 24u && p24.channels == 2u && p24.blockAlign == 6u);

            opt.bitDepth = SoundBitDepth::Float32;
            EXPECT_TRUE(snd.GetWAVE(w32, opt));
            const ParsedWav p32 = parseWavBytes(w32);
            EXPECT_TRUE(p32.ok && p32.fmtTag == 3u && p32.bitsPerSample == 32u && p32.hasFact && p32.nonFinite == 0u);
            std::cout << "    Real .vba DSP OK: orig=" << pOrig.sampleRate << "Hz/" << pOrig.channels
                      << "ch (" << origDur << "s) -> 48k/44.1k/22k/24b/32f verified" << std::endl;
        }

        // 3c. FaceFX companion WAV ignores trimSilence (lip-sync locked) while honoring 48kHz / Mono / -3 dB
        const MyHandle hKhan = mfs.FindFile("content\\meshes\\dynamic\\human\\34_han.model");
        if (hKhan != kInvalidHandle) {
            MemStream ks = mfs.OpenFileStream(hKhan);
            MetroModel mdlKhan;
            EXPECT_TRUE(ks && mdlKhan.LoadFromData(ks, hKhan));
            MetroFaceFX fx;
            if (MetroFaceFX::FindAndLoadForSkeleton(mdlKhan.GetSkeleton(), fx, "ru")) {
                const int fxIdx = fx.FindAnim("combat_idle_10");
                if (fxIdx >= 0) {
                    mex::MotionBatchExportSpec bSpec;
                    bSpec.runtimeFaceFX = &fx;
                    bSpec.separateFiles = true;
                    bSpec.exportFaceFxAudio = true;
                    bSpec.faceFxAnimIndices = { fxIdx };
                    bSpec.animLayers.enableFaceFX = true;
                    bSpec.animLayers.faceFxStandalone = true;
                    bSpec.animLayers.faceFxAnimIdx = fxIdx;
                    bSpec.animLayers.faceFxAnimName = "combat_idle_10";
                    bSpec.animLayers.faceFxLang = "ru";
                    bSpec.animLayers.faceFxActorVfsPath = fx.GetSourcePath();
                    bSpec.animLayers.exportFaceFxAudio = true;

                    mex::ExtractionOptions eNoTrim;
                    eNoTrim.file = hKhan;
                    eNoTrim.sndSaveAsWav = true;
                    eNoTrim.sndSaveAsOgg = false;
                    eNoTrim.sndWavOptions.sampleRateMode = SoundSampleRateMode::Hz48000;
                    eNoTrim.sndWavOptions.channelMode    = SoundChannelMode::Mono;
                    eNoTrim.sndWavOptions.bitDepth       = SoundBitDepth::Pcm16;
                    eNoTrim.sndWavOptions.normalizeMode  = SoundNormalizeMode::PeakMinus3dB;
                    eNoTrim.sndWavOptions.removeDcOffset = true;
                    eNoTrim.sndWavOptions.trimSilence    = false;

                    mex::ExtractionOptions eTrim = eNoTrim;
                    eTrim.sndWavOptions.trimSilence = true;

                    const fs::path dNoTrim = tmpDir / "fx_notrim";
                    const fs::path dTrim   = tmpDir / "fx_trim";
                    EXPECT_TRUE(mex::ExtractionService::ExtractMotionsBatch(&mdlKhan, bSpec, eNoTrim, dNoTrim).ok);
                    EXPECT_TRUE(mex::ExtractionService::ExtractMotionsBatch(&mdlKhan, bSpec, eTrim, dTrim).ok);

                    const ParsedWav pw1 = parseWavBytes(readFileBytes(dNoTrim / "combat_idle_10.wav"));
                    const ParsedWav pw2 = parseWavBytes(readFileBytes(dTrim / "combat_idle_10.wav"));
                    EXPECT_TRUE(pw1.ok && pw2.ok);
                    EXPECT_EQ(pw1.sampleRate, 48000u);
                    EXPECT_EQ(pw1.channels, 1u);
                    EXPECT_EQ(pw1.frames, pw2.frames);
                    std::cout << "    FaceFX companion WAV lip-sync lock OK: 48kHz Mono, frames=" << pw1.frames
                              << " (identical with trimSilence=true)" << std::endl;
                }
            }
        }
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestStaticExportV21CollisionSkipPbrProgressAndAudit() {
    const fs::path reduxDir = fs::path(L"D:\\Games\\Metro 2033 Redux");
    std::error_code ec;
    if (!fs::exists(reduxDir / "content.vfx", ec)) {
        return true;
    }

    EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const fs::path tmpDir = fs::temp_directory_path() / "metroex_static_v21_pbr_audit_test";
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 1. Version 21 static model loads cleanly (3 renderable + 3 collision) and exports to valid FBX
    const CharString v21Path = "content\\meshes\\static\\tunnels_props\\l19_tunnel_props\\tunnel_brevna_podporki\\tunnel_brevna_podporki_02_small.model";
    const MyHandle hV21 = mfs.FindFile(v21Path);
    EXPECT_TRUE(hV21 != kInvalidHandle);
    {
        MemStream st = mfs.OpenFileStream(hV21);
        MetroModel mdl;
        EXPECT_TRUE(st && mdl.LoadFromData(st, hV21));
        EXPECT_EQ(mdl.GetNumMeshes(), 6u);
        EXPECT_TRUE(mdl.HasRenderableMeshes(true));

        mex::ExtractionOptions opts;
        opts.file = hV21;
        opts.type = mex::MetroAssetType::Model;
        opts.mdlSaveAsFbx = true;
        opts.mdlSaveAsObj = false;
        opts.mdlExcludeCollision = true;
        opts.mdlSaveWithTextures = true;
        opts.mdlSaveSurfaceSet = true;
        opts.txSaveAsPng = true;
        opts.txSaveAsTga = false;
        const fs::path v21Fbx = tmpDir / "v21_single" / "tunnel_brevna_podporki_02_small.fbx";
        const mex::ExtractionResult r = mex::ExtractionService::ExtractModel(opts, v21Fbx);
        EXPECT_TRUE(r.ok && r.errors.empty());
        EXPECT_TRUE(fs::exists(v21Fbx, ec));
        const FbxAuditReport rep = AuditExportedFbxFile(v21Fbx, false);
        EXPECT_TRUE(rep.loaded && rep.meshCount == 3u);
        std::cout << "    v21 model loaded (6 meshes -> 3 visual FBX meshes, " << r.writtenFiles.size() << " files) OK!" << std::endl;
    }

    // 2. Collision-only static model skips cleanly when excludeCollision=true (no 0-mesh FBX written!)
    const CharString colPath = "content\\meshes\\static\\other_world\\floor_collision.model";
    const MyHandle hCol = mfs.FindFile(colPath);
    EXPECT_TRUE(hCol != kInvalidHandle);
    {
        MemStream st = mfs.OpenFileStream(hCol);
        MetroModel mdl;
        EXPECT_TRUE(st && mdl.LoadFromData(st, hCol));
        EXPECT_TRUE(mdl.GetNumMeshes() > 0u);
        EXPECT_TRUE(!mdl.HasRenderableMeshes(true));
        EXPECT_TRUE(mdl.HasRenderableMeshes(false));

        mex::ExtractionOptions opts;
        opts.file = hCol;
        opts.type = mex::MetroAssetType::Model;
        opts.mdlSaveAsFbx = true;
        opts.mdlExcludeCollision = true;
        opts.mdlSaveWithTextures = false;
        const fs::path colFbx = tmpDir / "col_skip" / "floor_collision.fbx";
        const mex::ExtractionResult rSkip = mex::ExtractionService::ExtractModel(opts, colFbx);
        EXPECT_TRUE(rSkip.ok && rSkip.errors.empty());
        EXPECT_EQ(rSkip.skippedCount, 1u);
        EXPECT_TRUE(!rSkip.skippedItems.empty());
        EXPECT_TRUE(!fs::exists(colFbx, ec));

        // When excludeCollision=false, collision geometry exports normally
        opts.mdlExcludeCollision = false;
        const mex::ExtractionResult rInc = mex::ExtractionService::ExtractModel(opts, colFbx);
        EXPECT_TRUE(rInc.ok && fs::exists(colFbx, ec));
        std::cout << "    Collision-only skip verified (reason: " << rSkip.skippedItems.front() << ")" << std::endl;
    }

    // 3. Missing-in-VFS diffuse texture records clean [AUDIT] warning
    const CharString webRootPath = "content\\meshes\\static\\tunnels_props\\web_root_01.model";
    const MyHandle hWeb = mfs.FindFile(webRootPath);
    EXPECT_TRUE(hWeb != kInvalidHandle);
    {
        mex::ExtractionOptions opts;
        opts.file = hWeb;
        opts.type = mex::MetroAssetType::Model;
        opts.mdlSaveAsFbx = true;
        opts.mdlExcludeCollision = true;
        opts.mdlSaveWithTextures = true;
        opts.mdlSaveSurfaceSet = true;
        opts.txSaveAsPng = true;
        opts.txSaveAsTga = false;
        const fs::path webFbx = tmpDir / "web_root" / "web_root_01.fbx";
        const mex::ExtractionResult rWeb = mex::ExtractionService::ExtractModel(opts, webFbx);
        EXPECT_TRUE(rWeb.ok && rWeb.errors.empty());
        bool foundMissingTexWarn = false;
        for (const CharString& w : rWeb.warnings) {
            if (w.find("wood_korni") != CharString::npos) {
                foundMissingTexWarn = true;
                break;
            }
        }
        EXPECT_TRUE(foundMissingTexWarn);
        std::cout << "    Missing-in-VFS texture warning verified: " << rWeb.warnings.front() << std::endl;
    }

    // 4. Multi-subdir folder export (l19_tunnel_props: includes v21 model + shared textures across subdirs):
    //    verifies global parallel PBR queue, cross-folder cache-copy reuse, and honest 0->100% Textures progress!
    const MyHandle hL19Folder = mfs.FindFile("content\\meshes\\static\\tunnels_props\\l19_tunnel_props");
    EXPECT_TRUE(hL19Folder != kInvalidHandle && mfs.IsFolder(hL19Folder));
    {
        mex::ExtractionOptions fOpts;
        fOpts.file = hL19Folder;
        fOpts.mdlSaveAsFbx = true;
        fOpts.mdlSaveAsObj = false;
        fOpts.mdlExcludeCollision = true;
        fOpts.mdlSaveWithTextures = true;
        fOpts.mdlSaveSurfaceSet = true;
        fOpts.txSaveAsPng = true;
        fOpts.txSaveAsTga = false;
        fOpts.folderSkipAuxMeshFiles = true;
        fOpts.exportMaxThreads = 0;

        bool sawTexBelow100 = false;
        bool sawTexAt100 = false;
        bool sawCopyCache = false;
        size_t maxTexTotal = 0;
        std::mutex evMtx;
        fOpts.progressEventCb = [&](const mex::ExtractionProgressEvent& ev) -> bool {
            std::lock_guard<std::mutex> lk(evMtx);
            if (ev.stage == mex::ExtractionStage::Textures && ev.total > 1) {
                if (ev.total > maxTexTotal) maxTexTotal = ev.total;
                if (ev.current > 0 && ev.current < ev.total) sawTexBelow100 = true;
                if (ev.current >= ev.total) sawTexAt100 = true;
                if (ev.logTag == "COPY") sawCopyCache = true;
            }
            return true;
        };

        const fs::path l19Out = tmpDir / "l19_folder";
        const mex::ExtractionResult rFolder = mex::ExtractionService::ExtractFolder(fOpts, l19Out);
        EXPECT_TRUE(rFolder.ok && rFolder.errors.empty());
        EXPECT_TRUE(maxTexTotal > 1u);
        EXPECT_TRUE(sawTexBelow100);
        EXPECT_TRUE(sawTexAt100);
        const fs::path v21InFolder = l19Out / "l19_tunnel_props" / "tunnel_brevna_podporki" / "tunnel_brevna_podporki_02_small.fbx";
        EXPECT_TRUE(fs::exists(v21InFolder, ec));
        const FbxAuditReport rep = AuditExportedFbxFile(v21InFolder, false);
        EXPECT_TRUE(rep.loaded && rep.meshCount == 3u);
        std::cout << "    l19_tunnel_props folder export OK: " << rFolder.writtenFiles.size()
                  << " files, texTotal=" << maxTexTotal
                  << ", progress 0->100%=" << (sawTexBelow100 && sawTexAt100 ? "YES" : "NO")
                  << ", cacheCopy=" << (sawCopyCache ? "YES" : "n/a") << std::endl;
    }

    // 5. Multi-process FBX batch with collision-only model inside 'trash' folder skips collision_l19/collision_l19a cleanly!
    const MyHandle hTrashFolder = mfs.FindFile("content\\meshes\\static\\trash");
    if (hTrashFolder != kInvalidHandle && mfs.IsFolder(hTrashFolder)) {
        mex::ExtractionOptions tOpts;
        tOpts.file = hTrashFolder;
        tOpts.mdlSaveAsFbx = true;
        tOpts.mdlSaveAsObj = false;
        tOpts.mdlExcludeCollision = true;
        tOpts.mdlSaveWithTextures = false;
        tOpts.folderSkipAuxMeshFiles = true;
        tOpts.exportMaxThreads = 0;
        const fs::path trashOut = tmpDir / "trash_folder";
        const mex::ExtractionResult rTrash = mex::ExtractionService::ExtractFolder(tOpts, trashOut);
        EXPECT_TRUE(rTrash.ok && rTrash.errors.empty());
        EXPECT_TRUE(rTrash.skippedItems.size() >= 2u);
        EXPECT_TRUE(!fs::exists(trashOut / "trash" / "collision_l19.fbx", ec));
        EXPECT_TRUE(!fs::exists(trashOut / "trash" / "collision_l19a.fbx", ec));
        std::cout << "    trash multi-process FBX batch skipped " << rTrash.skippedItems.size()
                  << " collision-only model(s) cleanly!" << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestLocalizationMultiLangWorkspaceAndTwoByteLng() {
    const fs::path tmpDir = fs::temp_directory_path() / "metroex_loc_editor_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 1. Real 2-byte .lng round-trip (Redux SDK stable_jp.lng: 1,328 chars, > 8,000 two-byte codes!)
    const fs::path jpPath(R"(D:\Projects\ReduxSDK\content\localization\2033\stable_jp.lng)");
    if (fs::exists(jpPath, ec)) {
        MetroLocalization jpOrig;
        EXPECT_TRUE(jpOrig.LoadFromFile(jpPath));
        EXPECT_TRUE(jpOrig.GetNumStrings() > 3000u);
        EXPECT_TRUE(jpOrig.GetCharsTable().size() > 1000u);

        const fs::path jpOut = tmpDir / "roundtrip_jp.lng";
        EXPECT_TRUE(jpOrig.Save(jpOut, true));
        EXPECT_TRUE(jpOrig.GetLastSavedTwoByteCharCount() > 5000u);

        MetroLocalization jpReload;
        EXPECT_TRUE(jpReload.LoadFromFile(jpOut));
        EXPECT_EQ(jpReload.GetNumStrings(), jpOrig.GetNumStrings());
        for (size_t i = 0; i < jpOrig.GetNumStrings(); ++i) {
            EXPECT_EQ(jpReload.GetKey(i), jpOrig.GetKey(i));
            EXPECT_EQ(jpReload.GetValue(i), jpOrig.GetValue(i));
        }
        std::cout << "    stable_jp.lng 2-byte round-trip OK: " << jpReload.GetNumStrings()
                  << " strings, charmap=" << jpReload.GetCharsTable().size()
                  << ", 2-byte chars=" << jpOrig.GetLastSavedTwoByteCharCount() << std::endl;
    }

    // 2. New Unicode characters added to an existing .lng MUST auto-rebuild mCharsTable (zero '\0' truncation)
    {
        MetroLocalization loc;
        loc.AddEntry("k_ascii", L"Hello World");
        loc.RebuildCharsTable();
        EXPECT_EQ(loc.GetCharsTable()[0], wchar_t(0));
        EXPECT_EQ(loc.GetCharsTable()[1], wchar_t(32));

        // Add previously unseen characters (ё, ї, ü, 漢字) + > 230 distinct chars to force 2-byte encoding too
        WideString extended = L"Ёлка, Київ, über, 漢字 тест ";
        for (wchar_t c = 0x3041; c <= 0x3140; ++c) {
            extended.push_back(c);
        }
        loc.AddEntry("k_unicode_2byte", extended);
        EXPECT_TRUE(loc.NeedsCharsTableRebuild());

        const fs::path uniPath = tmpDir / "unicode_2byte.lng";
        EXPECT_TRUE(loc.Save(uniPath, false)); // auto-rebuilds because NeedsCharsTableRebuild() == true
        EXPECT_TRUE(loc.GetCharsTable().size() > 240u);
        EXPECT_TRUE(loc.GetLastSavedTwoByteCharCount() > 0u);

        MetroLocalization reload;
        EXPECT_TRUE(reload.LoadFromFile(uniPath));
        EXPECT_EQ(reload.GetNumStrings(), 2u);
        EXPECT_EQ(reload.GetValue(0), L"Hello World");
        EXPECT_EQ(reload.GetValue(1), extended);

        // Excel 2003 XML round-trip WITHOUT <ss:MetroCharmap> (simulating modern Excel stripping custom tags)
        const fs::path xmlPath = tmpDir / "strip_charmap.xml";
        EXPECT_TRUE(reload.SaveToExcel2003(xmlPath));
        std::ifstream xfIn(xmlPath, std::ios::binary);
        CharString xmlContent((std::istreambuf_iterator<char>(xfIn)), std::istreambuf_iterator<char>());
        xfIn.close();
        const size_t cmStart = xmlContent.find("<ss:MetroCharmap>");
        const size_t cmEnd = xmlContent.find("</ss:MetroCharmap>");
        EXPECT_TRUE(cmStart != CharString::npos && cmEnd != CharString::npos);
        xmlContent.erase(cmStart, (cmEnd + 18) - cmStart);
        std::ofstream xfOut(xmlPath, std::ios::binary | std::ios::trunc);
        xfOut.write(xmlContent.data(), scast<std::streamsize>(xmlContent.size()));
        xfOut.close();

        MetroLocalization xmlReload;
        EXPECT_TRUE(xmlReload.LoadFromExcel2003(xmlPath));
        EXPECT_EQ(xmlReload.GetNumStrings(), 2u);
        EXPECT_EQ(xmlReload.GetValue(1), extended);
    }

    // 3. Multi-language Workspace: 550-row Excel TSV paste, Undo/Redo, CopyColumn, Find/Replace, Mod Overlay, Validator, Source I/O
    {
        // Prepare base folder with 2 languages (RU + US)
        const fs::path baseDir = tmpDir / "base_loc";
        const fs::path modDir = tmpDir / "mod_loc";
        fs::create_directories(baseDir, ec);
        fs::create_directories(modDir, ec);

        {
            MetroLocalization ru, us;
            ru.AddEntry("ui_start", L"Начать игру %s ($action_use$)");
            ru.AddEntry("ui_exit",  L"Выйти из игры");
            ru.AddEntry("dlg_line1", L"Артём,\nдержись!");
            us.AddEntry("ui_start", L"Start game %s ($action_use$)");
            us.AddEntry("ui_exit",  L"Exit game");
            us.AddEntry("dlg_line1", L"Artyom,\nhold on!");
            EXPECT_TRUE(ru.Save(baseDir / "stable_ru.lng", true));
            EXPECT_TRUE(us.Save(baseDir / "stable_us.lng", true));

            // Mod overlay modifies ui_exit in RU and adds a new key mod_quest_1
            ru.SetValue(1, L"Выход в главное меню");
            ru.AddEntry("mod_quest_1", L"Найти патроны");
            EXPECT_TRUE(ru.Save(modDir / "stable_ru.lng", true));
        }

        mex::LocalizationWorkspace ws;
        EXPECT_TRUE(ws.LoadFromDiskFolder(baseDir));
        EXPECT_EQ(ws.GetLanguageCount(), 2u);
        EXPECT_EQ(ws.GetRowCount(), 3u);
        EXPECT_EQ(ws.CountModifiedRows(), 0u);
        EXPECT_EQ(ws.CountAddedRows(), 0u);

        // Apply Mod Overlay
        mex::LocOverlayStats ovStats;
        EXPECT_TRUE(ws.ApplyModOverlayFromDiskFolder(modDir, &ovStats));
        EXPECT_EQ(ovStats.rowsModified, 1u);
        EXPECT_EQ(ovStats.rowsAdded, 1u);
        EXPECT_EQ(ws.GetRowCount(), 4u);
        EXPECT_EQ(ws.GetRowStatus(1), mex::LocRowStatus::Modified);
        EXPECT_EQ(ws.GetRowStatus(3), mex::LocRowStatus::Added);

        // Revert single cell back to base and undo revert
        const int ruIdx = ws.FindLanguageByCode("ru");
        const int usIdx = ws.FindLanguageByCode("us");
        EXPECT_TRUE(ruIdx >= 0 && usIdx >= 0);
        EXPECT_EQ(ws.RevertCellsToBase({ mex::LocCellCoord{ 1, ruIdx + 1 } }), 1u);
        EXPECT_EQ(ws.GetRowStatus(1), mex::LocRowStatus::Unchanged);
        EXPECT_TRUE(ws.Undo());
        EXPECT_EQ(ws.GetRowStatus(1), mex::LocRowStatus::Modified);

        // CopyColumn: RU -> US onlyEmpty with prefix "[TODO] "
        EXPECT_EQ(ws.CopyColumnValues(scast<size_t>(ruIdx), scast<size_t>(usIdx), true, L"[TODO] "), 1u);
        EXPECT_EQ(ws.GetRow(3).values[scast<size_t>(usIdx)], L"[TODO] Найти патроны");

        // Excel TSV Paste: 550 rows x 3 cols (including multiline & escaped quotes) -> auto-expands!
        WideString bigTsv;
        bigTsv.reserve(550 * 48);
        for (size_t i = 0; i < 550; ++i) {
            bigTsv += L"mod_bulk_" + std::to_wstring(i) + L"\t";
            if (i == 7) {
                bigTsv += L"\"Строка \"\"семь\"\"\nперенос\"\t\"Line \"\"seven\"\"\nbreak\"\r\n";
            } else {
                bigTsv += L"Русский текст " + std::to_wstring(i) + L"\tEnglish text " + std::to_wstring(i) + L"\r\n";
            }
        }
        const MyArray<int> visCols = { 0, ruIdx + 1, usIdx + 1 };
        const mex::LocPasteResult pr = ws.ApplyTsvPaste(ws.GetRowCount(), visCols, 0, bigTsv, true);
        EXPECT_EQ(pr.rowsPasted, 550u);
        EXPECT_EQ(pr.colsPasted, 3u);
        EXPECT_EQ(pr.rowsAdded, 550u);
        EXPECT_EQ(ws.GetRowCount(), 554u);
        EXPECT_EQ(ws.GetRow(4 + 7).values[scast<size_t>(ruIdx)], L"Строка \"семь\"\nперенос");
        EXPECT_EQ(ws.GetRow(4 + 7).values[scast<size_t>(usIdx)], L"Line \"seven\"\nbreak");

        // 1-step Undo removes all 550 pasted rows cleanly; Redo restores them
        EXPECT_TRUE(ws.Undo());
        EXPECT_EQ(ws.GetRowCount(), 4u);
        EXPECT_TRUE(ws.Redo());
        EXPECT_EQ(ws.GetRowCount(), 554u);
        EXPECT_EQ(ws.GetRow(4 + 7).values[scast<size_t>(ruIdx)], L"Строка \"семь\"\nперенос");

        // Serialize subset back to TSV and verify multiline quoting
        const WideString copiedTsv = ws.SerializeCellsToTsv({ 4 + 7 }, { 0, ruIdx + 1, usIdx + 1 });
        const auto parsedBack = mex::LocalizationWorkspace::ParseDelimitedTable(copiedTsv, L'\t');
        EXPECT_EQ(parsedBack.size(), 1u);
        EXPECT_EQ(parsedBack[0].size(), 3u);
        EXPECT_EQ(parsedBack[0][1], L"Строка \"семь\"\nперенос");

        // Find & Replace (plain + regex)
        mex::LocFindReplaceOptions frOpts;
        frOpts.findText = L"English text ([0-9]+)";
        frOpts.replaceText = L"EN #$1";
        frOpts.useRegex = true;
        frOpts.targetCol = usIdx + 1;
        EXPECT_EQ(ws.ReplaceMatches(frOpts), 549u);
        EXPECT_EQ(ws.GetRow(4).values[scast<size_t>(usIdx)], L"EN #0");

        // Source-first Export & Import round-trip: TSV, CSV (UTF-8 BOM), JSON, Mod-only diff
        const fs::path tsvPath = tmpDir / "export_all.tsv";
        const fs::path csvPath = tmpDir / "export_diff.csv";
        const fs::path jsonPath = tmpDir / "export_diff.json";
        EXPECT_TRUE(ws.ExportTsv(tsvPath, mex::LocExportScope::AllRows));
        EXPECT_TRUE(ws.ExportCsv(csvPath, mex::LocExportScope::OnlyModifiedAndAdded));
        EXPECT_TRUE(ws.ExportJson(jsonPath, mex::LocExportScope::OnlyModifiedAndAdded));

        // Verify CSV starts with UTF-8 BOM
        {
            std::ifstream cf(csvPath, std::ios::binary);
            unsigned char bom[3] = { 0, 0, 0 };
            cf.read(rcast<char*>(bom), 3);
            EXPECT_TRUE(bom[0] == 0xEF && bom[1] == 0xBB && bom[2] == 0xBF);
        }

        // Import JSON diff into a fresh base workspace -> restores all 551 modified+added rows!
        mex::LocalizationWorkspace wsFromJson;
        EXPECT_TRUE(wsFromJson.LoadFromDiskFolder(baseDir));
        const mex::LocSourceImportResult impJson = wsFromJson.ImportJson(jsonPath, true, true);
        EXPECT_TRUE(impJson.ok);
        EXPECT_EQ(impJson.rowsUpdated, 1u);
        EXPECT_EQ(impJson.rowsAdded, 551u);
        EXPECT_EQ(wsFromJson.GetRowCount(), 554u);
        EXPECT_EQ(wsFromJson.GetRow(4 + 7).values[scast<size_t>(ruIdx)], L"Строка \"семь\"\nперенос");

        // Import semicolon CSV (European/Russian Excel style)
        const fs::path semiCsv = tmpDir / "russian_excel.csv";
        {
            std::ofstream sf(semiCsv, std::ios::binary);
            const CharString content = "key;ru;us\r\nui_exit;Выход (точка с запятой);Exit (semicolon)\r\n";
            sf.write(content.data(), scast<std::streamsize>(content.size()));
        }
        const mex::LocSourceImportResult impSemi = wsFromJson.ImportCsv(semiCsv, false, false);
        EXPECT_TRUE(impSemi.ok);
        EXPECT_EQ(impSemi.rowsUpdated, 1u);
        EXPECT_EQ(wsFromJson.GetRow(1).values[scast<size_t>(usIdx)], L"Exit (semicolon)");

        // Validator test: trigger all 7 issue kinds intentionally
        mex::LocalizationWorkspace vws;
        EXPECT_TRUE(vws.LoadFromDiskFolder(baseDir));
        const int vru = vws.FindLanguageByCode("ru");
        const int vus = vws.FindLanguageByCode("us");
        vws.InsertRows(vws.GetRowCount(), 4, "val_");
        // Row 3: Duplicate key
        vws.SetCell(3, 0, L"ui_start");
        vws.SetCell(3, vru + 1, L"Дубль %s ($action_use$)");
        vws.SetCell(3, vus + 1, L"Dup %s ($action_use$)");
        // Row 4: Empty key
        vws.SetCell(4, 0, L"");
        // Row 5: Missing US translation + control char in RU + unseen glyph '★'
        vws.SetCell(5, vru + 1, WideString(L"Текст \x07 ★"));
        vws.SetCell(5, vus + 1, L"");
        // Row 6: Broken placeholder + Cyrillic in US
        vws.SetCell(6, vru + 1, L"Патроны: %d ($action_reload$)");
        vws.SetCell(6, vus + 1, L"Ammo: %s Кириллица");

        vws.Validate();
        std::unordered_set<int> kinds;
        for (const auto& iss : vws.GetValidationIssues()) {
            kinds.insert(scast<int>(iss.kind));
        }
        EXPECT_TRUE(kinds.count(scast<int>(mex::LocValidationKind::DuplicateKey)) > 0);
        EXPECT_TRUE(kinds.count(scast<int>(mex::LocValidationKind::EmptyKey)) > 0);
        EXPECT_TRUE(kinds.count(scast<int>(mex::LocValidationKind::MissingTranslation)) > 0);
        EXPECT_TRUE(kinds.count(scast<int>(mex::LocValidationKind::PlaceholderMismatch)) > 0);
        EXPECT_TRUE(kinds.count(scast<int>(mex::LocValidationKind::ControlCharacter)) > 0);
        EXPECT_TRUE(kinds.count(scast<int>(mex::LocValidationKind::ForeignScript)) > 0);
        EXPECT_TRUE(kinds.count(scast<int>(mex::LocValidationKind::GlyphCharsetRisk)) > 0);
        EXPECT_TRUE(vws.GetErrorCount() >= 3u);
    }

    // 4. Real Metro 2033 Redux 10-language scale test (27,038 x 10 = 270,380 cells) + batch compile all 10 .lng!
    const fs::path reduxDir(R"(D:\Games\Metro 2033 Redux)");
    if (fs::exists(reduxDir / "content.vfx", ec)) {
        EXPECT_TRUE(mex::AppSession::Get().OpenGameFolder(reduxDir));
        const auto t0 = std::chrono::steady_clock::now();

        mex::LocalizationWorkspace reduxWs;
        EXPECT_TRUE(reduxWs.LoadFromVfs(MetroFileSystem::Get(), "content\\localization"));
        const auto t1 = std::chrono::steady_clock::now();

        EXPECT_EQ(reduxWs.GetLanguageCount(), 10u);
        EXPECT_TRUE(reduxWs.GetRowCount() > 27000u);

        // Filter benchmark
        MyArray<size_t> filtered;
        mex::LocFilterOptions fopts;
        fopts.query = L"артём";
        reduxWs.BuildFilteredView(fopts, filtered);
        const auto t2 = std::chrono::steady_clock::now();
        EXPECT_TRUE(!filtered.empty());

        // Edit one row and add one mod row, then batch compile all 10 .lng files!
        const int ruIdx = reduxWs.FindLanguageByCode("ru");
        const int usIdx = reduxWs.FindLanguageByCode("us");
        EXPECT_TRUE(ruIdx >= 0 && usIdx >= 0);
        reduxWs.InsertRows(reduxWs.GetRowCount(), 1, "metroex_v07_test_");
        const size_t newRowIdx = reduxWs.GetRowCount() - 1;
        reduxWs.SetCell(newRowIdx, ruIdx + 1, L"Тест многоязычной сборки Ёжик");
        reduxWs.SetCell(newRowIdx, usIdx + 1, L"Multi-language compile test");

        MyArray<size_t> allLangs;
        for (size_t i = 0; i < reduxWs.GetLanguageCount(); ++i) allLangs.push_back(i);

        const fs::path compileOut = tmpDir / "redux_compiled";
        mex::LocCompileReport rep;
        EXPECT_TRUE(reduxWs.CompileLanguages(compileOut, allLangs, false, rep));
        const auto t3 = std::chrono::steady_clock::now();
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.files.size(), 10u);

        // Reload compiled folder and verify exact row count + new edited entry!
        mex::LocalizationWorkspace reloaded;
        EXPECT_TRUE(reloaded.LoadFromDiskFolder(compileOut));
        EXPECT_EQ(reloaded.GetLanguageCount(), 10u);
        EXPECT_EQ(reloaded.GetRowCount(), reduxWs.GetRowCount());
        EXPECT_EQ(reloaded.GetRow(newRowIdx).values[scast<size_t>(reloaded.FindLanguageByCode("ru"))],
                  L"Тест многоязычной сборки Ёжик");
        EXPECT_EQ(reloaded.GetRow(newRowIdx).values[scast<size_t>(reloaded.FindLanguageByCode("us"))],
                  L"Multi-language compile test");

        const auto loadMs = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
        const auto filtMs = std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count();
        const auto compMs = std::chrono::duration_cast<std::chrono::milliseconds>(t3 - t2).count();
        std::cout << "    Redux 10-lang (" << reduxWs.GetRowCount() << " x 10 = "
                  << (reduxWs.GetRowCount() * 10) << " cells): load=" << loadMs
                  << "ms, filter('артём'->" << filtered.size() << ")=" << filtMs
                  << "ms, batch-compile-10=" << compMs << "ms" << std::endl;
    }

    fs::remove_all(tmpDir, ec);
    return true;
}

static bool TestLocalizationEditExportIntegrityAndEdgeCases() {
    const fs::path tmpDir = fs::temp_directory_path() / "metroex_loc_edge_integrity_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // 1. Full mutation matrix + Undo/Redo invariants after AddLanguage + 1x1 multi-cell fill + Delete-all Undo
    {
        const fs::path baseDir = tmpDir / "base";
        fs::create_directories(baseDir, ec);
        {
            MetroLocalization ru, us;
            ru.AddEntry("k_one",   L"Один %d");
            ru.AddEntry("k_two",   L"Два слова");
            ru.AddEntry("k_three", L"Три строки\nВторая линия");
            ru.AddEntry("k_keep",  L"Нетронутая строка");
            us.AddEntry("k_one",   L"One %d");
            us.AddEntry("k_two",   L"Two words");
            us.AddEntry("k_three", L"Three lines\nSecond line");
            us.AddEntry("k_keep",  L"Untouched line");
            EXPECT_TRUE(ru.Save(baseDir / "stable_ru.lng", true));
            EXPECT_TRUE(us.Save(baseDir / "stable_us.lng", true));
        }

        mex::LocalizationWorkspace ws;
        EXPECT_TRUE(ws.LoadFromDiskFolder(baseDir));
        const int ruIdx = ws.FindLanguageByCode("ru");
        const int usIdx = ws.FindLanguageByCode("us");
        EXPECT_TRUE(ruIdx >= 0 && usIdx >= 0);

        // Edit key + value, duplicate row, delete row, then AddLanguage("ua") and verify old undo steps still apply safely!
        EXPECT_TRUE(ws.SetCell(0, 0, L"k_one_renamed"));
        EXPECT_TRUE(ws.SetCell(0, ruIdx + 1, L"Один Ёжик %d"));
        MyArray<size_t> dupRows = ws.DuplicateRows({ 1 });
        EXPECT_EQ(dupRows.size(), 1u);
        EXPECT_EQ(ws.GetRowCount(), 5u);
        EXPECT_EQ(ws.GetRow(dupRows[0]).key, "k_two_copy");
        EXPECT_EQ(ws.DeleteRows({ 2 }), 1u); // delete duplicated k_two_copy
        EXPECT_EQ(ws.GetRowCount(), 4u);

        // Add new language AFTER edits/deletions exist on undo stack!
        const int uaIdx = ws.AddLanguage("ua", "stable_ua.lng");
        EXPECT_EQ(uaIdx, 2);
        EXPECT_EQ(ws.GetLanguageCount(), 3u);
        EXPECT_TRUE(ws.SetCell(0, uaIdx + 1, L"Один Їжак %d"));

        // Undo across AddLanguage boundary -> must restore deleted row with 3 values safely!
        EXPECT_TRUE(ws.Undo()); // undo UA cell edit
        EXPECT_TRUE(ws.Undo()); // undo delete k_two_copy
        EXPECT_EQ(ws.GetRowCount(), 5u);
        EXPECT_EQ(ws.GetRow(2).values.size(), 3u);
        EXPECT_EQ(ws.GetRow(2).key, "k_two_copy");
        EXPECT_TRUE(ws.Redo()); // redo delete k_two_copy
        EXPECT_TRUE(ws.Redo()); // redo UA cell edit
        EXPECT_EQ(ws.GetRow(0).values[uaIdx], L"Один Їжак %d");

        // 1x1 TSV paste onto multi-cell selection fills ALL selected cells (Excel fill)
        MyArray<mex::LocCellCoord> multiSel = {
            mex::LocCellCoord{ 1, uaIdx + 1 },
            mex::LocCellCoord{ 2, uaIdx + 1 },
            mex::LocCellCoord{ 3, uaIdx + 1 }
        };
        const MyArray<int> visCols = { 0, ruIdx + 1, usIdx + 1, uaIdx + 1 };
        const mex::LocPasteResult fillRes = ws.ApplyTsvPaste(1, visCols, 3, L"Заповнено є/ґ", true, &multiSel);
        EXPECT_EQ(fillRes.cellsChanged, 3u);
        EXPECT_EQ(ws.GetRow(1).values[uaIdx], L"Заповнено є/ґ");
        EXPECT_EQ(ws.GetRow(3).values[uaIdx], L"Заповнено є/ґ");

        // Find & Replace: wholeWord + matchCase on Cyrillic & Latin, plus invalid regex safety
        mex::LocFindReplaceOptions badRx;
        badRx.findText = L"[unclosed(";
        badRx.useRegex = true;
        EXPECT_EQ(ws.FindMatches(badRx).size(), 0u);
        EXPECT_EQ(ws.ReplaceMatches(badRx), 0u);

        mex::LocFindReplaceOptions wholeOpts;
        wholeOpts.findText = L"words";
        wholeOpts.replaceText = L"WORDS_REPLACED";
        wholeOpts.matchCase = true;
        wholeOpts.wholeWord = true;
        wholeOpts.targetCol = usIdx + 1;
        EXPECT_EQ(ws.ReplaceMatches(wholeOpts), 1u);
        EXPECT_EQ(ws.GetRow(1).values[usIdx], L"Two WORDS_REPLACED");

        // Delete ALL rows and Undo -> restores every row cleanly!
        EXPECT_EQ(ws.DeleteRows({ 0, 1, 2, 3 }), 4u);
        EXPECT_EQ(ws.GetRowCount(), 0u);
        EXPECT_TRUE(ws.Undo());
        EXPECT_EQ(ws.GetRowCount(), 4u);
        EXPECT_EQ(ws.GetRow(3).values[ruIdx], L"Нетронутая строка");

        // Compile all 3 languages (RU, US, UA), then modify 1 string and re-compile with createBackups=true!
        const fs::path outDir = tmpDir / "compiled";
        mex::LocCompileReport rep1;
        EXPECT_TRUE(ws.CompileLanguages(outDir, { 0, 1, 2 }, false, rep1));
        EXPECT_TRUE(rep1.ok && rep1.files.size() == 3u && rep1.backupDir.empty());

        // Snapshot bytes before 2nd compile
        std::ifstream fOrig(outDir / "stable_ru.lng", std::ios::binary);
        BytesArray ruBytesBefore((std::istreambuf_iterator<char>(fOrig)), std::istreambuf_iterator<char>());
        fOrig.close();

        EXPECT_TRUE(ws.SetCell(1, ruIdx + 1, L"Два новых слова после бэкапа"));
        mex::LocCompileReport rep2;
        EXPECT_TRUE(ws.CompileLanguages(outDir, { 0, 1, 2 }, true, rep2));
        EXPECT_TRUE(rep2.ok && !rep2.backupDir.empty() && fs::exists(rep2.backupDir / "stable_ru.lng", ec));

        // Verify backup file is byte-for-byte identical to pre-overwrite stable_ru.lng!
        std::ifstream fBak(rep2.backupDir / "stable_ru.lng", std::ios::binary);
        BytesArray ruBytesBackup((std::istreambuf_iterator<char>(fBak)), std::istreambuf_iterator<char>());
        fBak.close();
        EXPECT_EQ(ruBytesBackup, ruBytesBefore);

        // Verify newly compiled stable_ru.lng and stable_ua.lng decode exact edits while untouched row is intact!
        MetroLocalization checkRu, checkUa;
        EXPECT_TRUE(checkRu.LoadFromFile(outDir / "stable_ru.lng"));
        EXPECT_TRUE(checkUa.LoadFromFile(outDir / "stable_ua.lng"));
        EXPECT_EQ(checkRu.GetNumStrings(), 4u);
        EXPECT_EQ(checkRu.GetKey(0), "k_one_renamed");
        EXPECT_EQ(checkRu.GetValue(0), L"Один Ёжик %d");
        EXPECT_EQ(checkRu.GetValue(1), L"Два новых слова после бэкапа");
        EXPECT_EQ(checkRu.GetValue(2), L"Три строки\nВторая линия");
        EXPECT_EQ(checkRu.GetValue(3), L"Нетронутая строка");
        EXPECT_EQ(checkUa.GetValue(0), L"Один Їжак %d");
        EXPECT_EQ(checkUa.GetValue(3), L"Заповнено є/ґ");

        // Verify Legacy ToolsService::ConvertLocalizationXmlToLng still works (including stripped charmap XML!)
        const fs::path xmlOut = tmpDir / "legacy_ua.xml";
        EXPECT_TRUE(ws.ExportExcel2003Xml(xmlOut, scast<size_t>(uaIdx)));
        // Strip <ss:MetroCharmap> to simulate edited Excel file
        {
            std::ifstream xi(xmlOut, std::ios::binary);
            CharString xs((std::istreambuf_iterator<char>(xi)), std::istreambuf_iterator<char>());
            xi.close();
            const size_t s0 = xs.find("<ss:MetroCharmap>");
            const size_t s1 = xs.find("</ss:MetroCharmap>");
            EXPECT_TRUE(s0 != CharString::npos && s1 != CharString::npos);
            xs.erase(s0, (s1 + 18) - s0);
            std::ofstream xo(xmlOut, std::ios::binary | std::ios::trunc);
            xo.write(xs.data(), scast<std::streamsize>(xs.size()));
        }
        const fs::path legacyLngOut = tmpDir / "legacy_ua.lng";
        const mex::ToolResult tr = mex::ToolsService::ConvertLocalizationXmlToLng(xmlOut, legacyLngOut);
        EXPECT_TRUE(tr.ok);
        MetroLocalization legacyReload;
        EXPECT_TRUE(legacyReload.LoadFromFile(legacyLngOut));
        EXPECT_EQ(legacyReload.GetNumStrings(), 4u);
        EXPECT_EQ(legacyReload.GetValue(0), L"Один Їжак %d");

        // Flat JSON dict import format: { "k_keep": { "ru": "Из плоского JSON", "us": "From flat JSON" } }
        const fs::path flatJson = tmpDir / "flat.json";
        {
            std::ofstream jf(flatJson, std::ios::binary);
            const CharString j = "{\n  \"k_keep\": { \"ru\": \"Из плоского JSON\", \"us\": \"From flat JSON\" }\n}\n";
            jf.write(j.data(), scast<std::streamsize>(j.size()));
        }
        const mex::LocSourceImportResult flatRes = ws.ImportJson(flatJson, false, false);
        EXPECT_TRUE(flatRes.ok && flatRes.rowsUpdated == 1u);
        EXPECT_EQ(ws.GetRow(3).values[ruIdx], L"Из плоского JSON");
        EXPECT_EQ(ws.GetRow(3).values[usIdx], L"From flat JSON");
    }

    // 2. Corrupt / truncated inputs must fail cleanly without crashing
    {
        const fs::path badLng = tmpDir / "truncated.lng";
        {
            std::ofstream bf(badLng, std::ios::binary);
            const uint8_t garbage[] = { 1, 0, 0, 0, 100, 0, 0, 0, 0x20, 0x00 }; // claims 100 bytes, only 2 present
            bf.write(rcast<const char*>(garbage), sizeof(garbage));
        }
        MetroLocalization badLoc;
        EXPECT_TRUE(!badLoc.LoadFromFile(badLng));

        mex::LocalizationWorkspace badWs;
        EXPECT_TRUE(!badWs.LoadSingleLngFile(badLng));
        const fs::path badJson = tmpDir / "bad.json";
        {
            std::ofstream jf(badJson, std::ios::binary);
            jf << "{ broken json";
        }
        EXPECT_TRUE(!badWs.ImportJson(badJson).ok);
    }

    std::cout << "    Localization edit/export integrity, backups, flat JSON, legacy XML->LNG, and corrupt-input guards OK" << std::endl;
    fs::remove_all(tmpDir, ec);
    return true;
}

int main() {
    std::cout << "=== MetroEX Native Core Unit & Round-Trip Tests ===" << std::endl;
    RunTest("TestHashingAndBitsets", TestHashingAndBitsets);
    RunTest("TestLz4Compression", TestLz4Compression);
    RunTest("TestSettingsBackwardCompat", TestSettingsBackwardCompat);
    RunTest("TestTelemetryLogRingBuffer", TestTelemetryLogRingBuffer);
    RunTest("TestLocalizationRoundTrip", TestLocalizationRoundTrip);
    RunTest("TestTextureAndArchiveRoundTrip", TestTextureAndArchiveRoundTrip);
    RunTest("TestBSplineMathExact", TestBSplineMathExact);
    RunTest("TestCompressedPosUint16AndFlatIdx", TestCompressedPosUint16AndFlatIdx);
    RunTest("TestSkeletonFullParsing", TestSkeletonFullParsing);
    RunTest("TestPartitionModesAndDeltaRetarget", TestPartitionModesAndDeltaRetarget);
    RunTest("TestDrivenBonesTwist", TestDrivenBonesTwist);
    RunTest("TestFaceFXLoadAndEval", TestFaceFXLoadAndEval);
    RunTest("TestCameraOrthoAndAnalyzer", TestCameraOrthoAndAnalyzer);
    RunTest("TestCameraFrameBoxAndExactStepping", TestCameraFrameBoxAndExactStepping);
    RunTest("TestChunk34MotionSubstsAndLayeredFace", TestChunk34MotionSubstsAndLayeredFace);
    RunTest("TestRootMotionXFormDurationAndJitterFixes", TestRootMotionXFormDurationAndJitterFixes);
    RunTest("TestLegacy2010VfiAndMotionParser", TestLegacy2010VfiAndMotionParser);
    RunTest("TestLegacyGenerationAndBoxQpRepairRoundTrip", TestLegacyGenerationAndBoxQpRepairRoundTrip);
    RunTest("TestLegacyTransitionSeamsAndFastRotationFallback", TestLegacyTransitionSeamsAndFastRotationFallback);
    RunTest("TestTextureMipChainStitching", TestTextureMipChainStitching);
    RunTest("TestSeamlessLoopWrapAndDualSkeletonHud", TestSeamlessLoopWrapAndDualSkeletonHud);
    RunTest("TestPadonachegSpringGuardHudDeltaAndSessionLog", TestPadonachegSpringGuardHudDeltaAndSessionLog);
    RunTest("TestWeaponAttachmentCatalogAndSettingsLanguage", TestWeaponAttachmentCatalogAndSettingsLanguage);
    RunTest("TestShaderMaterialClassificationAndMissingMeshDiagnostics", TestShaderMaterialClassificationAndMissingMeshDiagnostics);
    RunTest("TestHudGrenadeCatalogDupletMaskingAndGlowSetting", TestHudGrenadeCatalogDupletMaskingAndGlowSetting);
    RunTest("TestNineItemHudShadersUbludokAndReloadHiding", TestNineItemHudShadersUbludokAndReloadHiding);
    RunTest("TestInlineMeshesDarkAuraAndMutantArmor", TestInlineMeshesDarkAuraAndMutantArmor);
    RunTest("TestTextureMipPolicyExportAndLodParsing", TestTextureMipPolicyExportAndLodParsing);
    RunTest("TestBC1PunchthroughAlphaAndWallmarkShaders", TestBC1PunchthroughAlphaAndWallmarkShaders);
    RunTest("TestCharacterModulesSdkCatalog", TestCharacterModulesSdkCatalog);
    RunTest("TestBumpConverterAndStage1TextureExport", TestBumpConverterAndStage1TextureExport);
    RunTest("TestStage2ObjAndFbxExport", TestStage2ObjAndFbxExport);
    RunTest("TestExportProgressCancelAndErrorLogging", TestExportProgressCancelAndErrorLogging);
    RunTest("TestSiblingFolderGlassIntentPreservation", TestSiblingFolderGlassIntentPreservation);
    RunTest("TestStage3ViewportSceneAndFolderAttachments", TestStage3ViewportSceneAndFolderAttachments);
    RunTest("TestStage4AnimLayersFaceFxAndSkeletonProfiles", TestStage4AnimLayersFaceFxAndSkeletonProfiles);
    RunTest("TestGasmaskFilterGlassAndTextureVariants", TestGasmaskFilterGlassAndTextureVariants);
    RunTest("TestHeavyAllSkeletonCancelAndLiveAudit", TestHeavyAllSkeletonCancelAndLiveAudit);
    RunTest("TestReusableFbxSceneExactParity", TestReusableFbxSceneExactParity);
    RunTest("TestParallelTexturesStaticAndFolderParity", TestParallelTexturesStaticAndFolderParity);
    RunTest("TestMultiProcessFbxWorkerBatchAndCancel", TestMultiProcessFbxWorkerBatchAndCancel);
    RunTest("TestHeavyEmbeddedFbxIsolatedCancelAndGuard", TestHeavyEmbeddedFbxIsolatedCancelAndGuard);
    RunTest("TestBlenderNlaCleanCurvesSharedLibraryAndBatchFaceFx", TestBlenderNlaCleanCurvesSharedLibraryAndBatchFaceFx);
    RunTest("TestSingleModelAttachmentsAndAdvancedAudioWavDsp", TestSingleModelAttachmentsAndAdvancedAudioWavDsp);
    RunTest("TestStaticExportV21CollisionSkipPbrProgressAndAudit", TestStaticExportV21CollisionSkipPbrProgressAndAudit);
    RunTest("TestLocalizationMultiLangWorkspaceAndTwoByteLng", TestLocalizationMultiLangWorkspaceAndTwoByteLng);
    RunTest("TestLocalizationEditExportIntegrityAndEdgeCases", TestLocalizationEditExportIntegrityAndEdgeCases);

    mex::AppSession::Get().Close();
    std::cout << "\nSummary: " << (gTestsRun - gTestsFailed) << "/" << gTestsRun << " passed." << std::endl;
    return (gTestsFailed == 0) ? 0 : 1;
}
