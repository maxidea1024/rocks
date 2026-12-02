#include "DemoFonts.h"

#include "DemoFiles.h"
#include "DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

namespace rocks::ui {

namespace {

// 엔진 폴더 기준 ICU 데이터·시험 글꼴 경로다(Engine/Source/ThirdParty).
constexpr char IcuDataPath[] = "Source/ThirdParty/IcuData/icudata-79.1-rocks/icudt79l.dat";
// UE 기본 합성 글꼴의 typeface다(LegacySlateFontInfoCache.cpp 111–122행과 같은 이름). VeryLight는
// UE처럼 Light 파일이고(UE는 hinting만 다르다), BoldCondensed는 Roboto 3의 RobotoCondensed-Bold다.
struct LatinFace {
    const char* typeface;
    const char* path;
};
constexpr char RobotoDirectory[] =
    "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/";
constexpr LatinFace LatinFaces[] = {{"Regular", "Roboto-Regular.ttf"},
                                    {"Medium", "Roboto-Medium.ttf"},
                                    {"Light", "Roboto-Light.ttf"},
                                    {"VeryLight", "Roboto-Light.ttf"},
                                    {"Bold", "Roboto-Bold.ttf"},
                                    {"Black", "Roboto-Black.ttf"},
                                    {"Italic", "Roboto-Italic.ttf"},
                                    {"BoldItalic", "Roboto-BoldItalic.ttf"},
                                    {"BlackItalic", "Roboto-BlackItalic.ttf"},
                                    {"BoldCondensed", "RobotoCondensed-Bold.ttf"},
                                    {"BoldCondensedItalic", "RobotoCondensed-BoldItalic.ttf"}};
// UE Mono typeface(DroidSansMono)다.
constexpr char MonoFontPath[] =
    "Source/ThirdParty/TestFontDroidSansMono/aosp-android-4.4_r1/DroidSansMono.ttf";
constexpr usize LatinFaceCount = sizeof(LatinFaces) / sizeof(LatinFaces[0]);
// 경로 버퍼 byte 수다.
constexpr usize FacePathBytes = 256;
constexpr char HangulFontPath[] = "Source/ThirdParty/TestFontNanumGothic/google-fonts-06bfe0d62a98/"
                                  "ofl/nanumgothic/NanumGothic-Regular.ttf";
constexpr char ArabicFontPath[] = "Source/ThirdParty/TestFontNotoNaskhArabic/"
                                  "google-fonts-06bfe0d62a98/ofl/notonaskharabic/"
                                  "NotoNaskhArabic-wght.ttf";
constexpr char EmojiFontPath[] =
    "Source/ThirdParty/TestFontGenerated/generated-2026-11-24/NotoColorEmoji-U1F600.ttf";

// 보조 typeface의 code point 구간이다(한글 자모·호환 자모·음절, 아랍 문자 기본·보충·표시형).
constexpr text::CodePointRange HangulRanges[] = {
    {0x1100, 0x11FF}, {0x3130, 0x318F}, {0xA960, 0xA97F}, {0xAC00, 0xD7AF}, {0xD7B0, 0xD7FF}};
constexpr text::CodePointRange ArabicRanges[] = {
    {0x0600, 0x06FF}, {0x0750, 0x077F}, {0x08A0, 0x08FF}, {0xFB50, 0xFDFF}, {0xFE70, 0xFEFF}};

Result<void> LoadFace(Allocator& allocator, StringView relativePath,
                      SharedPtr<const text::FontFaceData>& out) noexcept {
    Array<uint8> bytes(allocator);
    if (!ReadEngineFile(relativePath, bytes)) {
        Log::Error(LogUiDemo, "Font file not found: {Path}", relativePath);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto data = text::FontFaceData::TryCreate(allocator, bytes.View());
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    out = Move(data.Value());
    return Result<void>::Success();
}

} // namespace

DemoFonts::DemoFonts(Allocator& allocator) noexcept : allocator_(allocator), icuData_(allocator) {
}

Result<void> DemoFonts::Initialize(FontText& text) noexcept {
    // ICU 데이터는 프로세스 끝까지 살아야 한다(InitializeTextLibraries 계약) — 이 객체가 main
    // 수명이다.
    if (!ReadEngineFile(IcuDataPath, icuData_) || icuData_.Size() == 0) {
        Log::Error(LogUiDemo, "ICU data not found: {Path}", StringView(IcuDataPath));
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto ready = text::InitializeTextLibraries(icuData_.View()); !ready) {
        return ready;
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator_});
    if (!backend) {
        return Result<void>::Failure(backend.Error());
    }

    SharedPtr<const text::FontFaceData> latin[LatinFaceCount];
    SharedPtr<const text::FontFaceData> mono;
    SharedPtr<const text::FontFaceData> hangul;
    SharedPtr<const text::FontFaceData> arabic;
    SharedPtr<const text::FontFaceData> emoji;
    for (usize i = 0; i < LatinFaceCount; ++i) {
        char path[FacePathBytes] = {};
        usize length = 0;
        const char* parts[] = {RobotoDirectory, LatinFaces[i].path};
        for (const char* part : parts) {
            for (const char* c = part; *c != '\0' && length + 1 < FacePathBytes; ++c) {
                path[length++] = *c;
            }
        }

        if (auto loaded = LoadFace(allocator_, StringView(path, length), latin[i]); !loaded) {
            return loaded;
        }
    }

    if (auto loaded = LoadFace(allocator_, MonoFontPath, mono); !loaded) {
        return loaded;
    }

    if (auto loaded = LoadFace(allocator_, HangulFontPath, hangul); !loaded) {
        return loaded;
    }

    if (auto loaded = LoadFace(allocator_, ArabicFontPath, arabic); !loaded) {
        return loaded;
    }

    if (auto loaded = LoadFace(allocator_, EmojiFontPath, emoji); !loaded) {
        return loaded;
    }

    text::CompositeTypefaceEntry latinFace[LatinFaceCount + 1];
    for (usize i = 0; i < LatinFaceCount; ++i) {
        latinFace[i] = {LatinFaces[i].typeface, {.data = latin[i]}};
    }

    latinFace[LatinFaceCount] = {"Mono", {.data = mono}};

    const text::CompositeTypefaceEntry hangulFace[] = {{"Regular", {.data = hangul}}};
    const text::CompositeTypefaceEntry arabicFace[] = {{"Regular", {.data = arabic}}};
    const text::CompositeSubTypeface subTypefaces[] = {
        {.typeface = hangulFace, .ranges = HangulRanges},
        {.typeface = arabicFace, .ranges = ArabicRanges}};
    text::CompositeFontSpec spec;
    spec.defaultTypeface = latinFace;
    spec.fallbackTypeface = hangulFace;
    spec.subTypefaces = subTypefaces;
    spec.lastResort = {.data = emoji};
    return text.Initialize(Move(backend.Value()), spec);
}

} // namespace rocks::ui
