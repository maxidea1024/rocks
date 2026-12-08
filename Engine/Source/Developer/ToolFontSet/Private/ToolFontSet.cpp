#include <ToolFontSet/ToolFontSet.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <HostConfig/EngineFiles.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogToolFontSet{"ToolFontSet"};
// 파일 하나의 읽기 상한이다(가장 큰 것은 ICU 데이터 약 3.5MB).
constexpr uint64 MaxFontFileBytes = 64ull * 1024 * 1024;
// 엔진 폴더 기준 ICU 데이터·도구 글꼴 경로다(Engine/Source/ThirdParty).
constexpr StringView IcuDataPath = "Source/ThirdParty/IcuData/icudata-79.1-rocks/icudt79l.dat";
// UE 기본 합성 글꼴의 typeface다(LegacySlateFontInfoCache.cpp 111–122행과 같은 이름). VeryLight는
// UE처럼 Light 파일이고(UE는 hinting만 다르다), BoldCondensed는 Roboto 3의 RobotoCondensed-Bold다.
struct LatinFace {
    const char* typeface;
    StringView path;
};

constexpr LatinFace LatinFaces[] = {
    {"Regular",
     "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf"},
    {"Medium",
     "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Medium.ttf"},
    {"Light",
     "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Light.ttf"},
    {"VeryLight",
     "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Light.ttf"},
    {"Bold",
     "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Bold.ttf"},
    {"Black",
     "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Black.ttf"},
    {"Italic",
     "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Italic.ttf"},
    {"BoldItalic", "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
                   "Roboto-BoldItalic.ttf"},
    {"BlackItalic", "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
                    "Roboto-BlackItalic.ttf"},
    {"BoldCondensed", "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
                      "RobotoCondensed-Bold.ttf"},
    {"BoldCondensedItalic", "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/"
                            "static/RobotoCondensed-BoldItalic.ttf"}};
constexpr usize LatinFaceCount = sizeof(LatinFaces) / sizeof(LatinFaces[0]);
static_assert(LatinFaceCount + 1 == ToolFontSet::DefaultTypefaceCount,
              "DefaultTypefaceCount must be the Latin faces plus Mono");
// UE Mono typeface(DroidSansMono)다.
constexpr StringView MonoFontPath =
    "Source/ThirdParty/TestFontDroidSansMono/aosp-android-4.4_r1/DroidSansMono.ttf";
constexpr StringView HangulFontPath =
    "Source/ThirdParty/TestFontNanumGothic/google-fonts-06bfe0d62a98/"
    "ofl/nanumgothic/NanumGothic-Regular.ttf";
constexpr StringView ArabicFontPath = "Source/ThirdParty/TestFontNotoNaskhArabic/"
                                      "google-fonts-06bfe0d62a98/ofl/notonaskharabic/"
                                      "NotoNaskhArabic-wght.ttf";
// UE 기본 합성 글꼴의 대체 typeface와 "Roboto에 없는 글리프" 보조 typeface(DroidSansFallback —
// LegacySlateFontInfoCache.cpp 125–136행)다. CJK 한자·가나는 대체 typeface가 받는다(33.14절).
constexpr StringView FallbackFontPath =
    "Source/ThirdParty/TestFontDroidSansFallback/aosp-android-4.4_r1/DroidSansFallback.ttf";
constexpr StringView EmojiFontPath =
    "Source/ThirdParty/TestFontGenerated/generated-2026-11-24/NotoColorEmoji-U1F600.ttf";

// 보조 typeface의 code point 구간이다(한글 자모·호환 자모·음절, 아랍 문자 기본·보충·표시형).
constexpr text::CodePointRange HangulRanges[] = {
    {0x1100, 0x11FF}, {0x3130, 0x318F}, {0xA960, 0xA97F}, {0xAC00, 0xD7AF}, {0xD7B0, 0xD7FF}};
constexpr text::CodePointRange ArabicRanges[] = {
    {0x0600, 0x06FF}, {0x0750, 0x077F}, {0x08A0, 0x08FF}, {0xFB50, 0xFDFF}, {0xFE70, 0xFEFF}};
// 박스 그리기·블록 요소·반각/전각 형태다(UE BoxDrawing·BlockElements·HalfwidthAndFullwidthForms).
constexpr text::CodePointRange FallbackRanges[] = {
    {0x2500, 0x257F}, {0x2580, 0x259F}, {0xFF00, 0xFFEF}};

// 엔진 폴더 기준 relative 파일을 out에 읽는다. 실패는 원인을 Error로 남긴다(없음과 읽기 실패를
// 가른다).
Result<void> ReadToolFile(StringView relative, Array<uint8>& out) noexcept {
    auto read = ReadEngineFile(relative, MaxFontFileBytes, out);
    if (!read) {
        if (read.Error() == ErrorCode::NotFound) {
            Log::Error(LogToolFontSet,
                       "Tool font file not found under the engine directory: {Path}", relative);
        } else {
            Log::Error(LogToolFontSet, "Tool font file {Path} could not be read ({Error})",
                       relative, ErrorCodeName(read.Error()));
        }

        return read;
    }

    if (out.IsEmpty()) {
        Log::Error(LogToolFontSet, "Tool font file {Path} is empty", relative);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

Result<void> LoadFace(Allocator& allocator, StringView relative,
                      SharedPtr<const text::FontFaceData>& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadToolFile(relative, bytes); !read) {
        return read;
    }

    auto data = text::FontFaceData::TryCreate(allocator, bytes.View());
    if (!data) {
        Log::Error(LogToolFontSet, "Tool font {Path} could not be loaded ({Error})", relative,
                   ErrorCodeName(data.Error()));
        return Result<void>::Failure(data.Error());
    }

    out = Move(data.Value());
    return Result<void>::Success();
}

} // namespace

ToolFontSet::ToolFontSet(Allocator& allocator) noexcept
    : allocator_(allocator), icuData_(allocator) {
}

Result<void> ToolFontSet::Load() noexcept {
    if (loaded_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto read = ReadToolFile(IcuDataPath, icuData_); !read) {
        return read;
    }

    SharedPtr<const text::FontFaceData> faces[DefaultTypefaceCount];
    for (usize i = 0; i < LatinFaceCount; ++i) {
        if (auto loaded = LoadFace(allocator_, LatinFaces[i].path, faces[i]); !loaded) {
            return loaded;
        }

        defaultFaces_[i] = {LatinFaces[i].typeface, {.data = faces[i]}};
    }

    if (auto loaded = LoadFace(allocator_, MonoFontPath, faces[LatinFaceCount]); !loaded) {
        return loaded;
    }

    defaultFaces_[LatinFaceCount] = {"Mono", {.data = faces[LatinFaceCount]}};
    SharedPtr<const text::FontFaceData> hangul;
    SharedPtr<const text::FontFaceData> arabic;
    SharedPtr<const text::FontFaceData> fallback;
    SharedPtr<const text::FontFaceData> emoji;
    if (auto loaded = LoadFace(allocator_, HangulFontPath, hangul); !loaded) {
        return loaded;
    }

    if (auto loaded = LoadFace(allocator_, ArabicFontPath, arabic); !loaded) {
        return loaded;
    }

    if (auto loaded = LoadFace(allocator_, FallbackFontPath, fallback); !loaded) {
        return loaded;
    }

    if (auto loaded = LoadFace(allocator_, EmojiFontPath, emoji); !loaded) {
        return loaded;
    }

    hangulFace_[0] = {"Regular", {.data = hangul}};
    arabicFace_[0] = {"Regular", {.data = arabic}};
    fallbackFace_[0] = {"Regular", {.data = fallback}};
    subTypefaces_[0] = {.typeface = hangulFace_, .ranges = HangulRanges};
    subTypefaces_[1] = {.typeface = arabicFace_, .ranges = ArabicRanges};
    subTypefaces_[2] = {.typeface = fallbackFace_, .ranges = FallbackRanges};
    spec_.defaultTypeface = defaultFaces_;
    spec_.fallbackTypeface = fallbackFace_;
    spec_.subTypefaces = subTypefaces_;
    spec_.lastResort = {.data = emoji};
    loaded_ = true;
    return Result<void>::Success();
}

} // namespace rocks::ui
