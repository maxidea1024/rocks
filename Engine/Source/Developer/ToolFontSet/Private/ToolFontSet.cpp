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
constexpr StringView RobotoRegularPath =
    "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr StringView RobotoMediumPath =
    "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Medium.ttf";
constexpr StringView RobotoLightPath =
    "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Light.ttf";
constexpr StringView RobotoBoldPath =
    "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Bold.ttf";
constexpr StringView RobotoBlackPath =
    "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Black.ttf";
constexpr StringView RobotoItalicPath =
    "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Italic.ttf";
constexpr StringView RobotoBoldItalicPath = "Source/ThirdParty/TestFontRoboto/"
                                            "roboto-3-classic-v3.016/hinted/static/"
                                            "Roboto-BoldItalic.ttf";
constexpr StringView RobotoBlackItalicPath = "Source/ThirdParty/TestFontRoboto/"
                                             "roboto-3-classic-v3.016/hinted/static/"
                                             "Roboto-BlackItalic.ttf";
// UE Roboto-BoldCondensed(Italic)는 Roboto 3의 RobotoCondensed-Bold(Italic)다.
constexpr StringView RobotoBoldCondensedPath = "Source/ThirdParty/TestFontRoboto/"
                                               "roboto-3-classic-v3.016/hinted/static/"
                                               "RobotoCondensed-Bold.ttf";
constexpr StringView RobotoBoldCondensedItalicPath = "Source/ThirdParty/TestFontRoboto/"
                                                     "roboto-3-classic-v3.016/hinted/static/"
                                                     "RobotoCondensed-BoldItalic.ttf";
// UE Mono typeface(DroidSansMono)다.
constexpr StringView MonoFontPath =
    "Source/ThirdParty/TestFontDroidSansMono/aosp-android-4.4_r1/DroidSansMono.ttf";
// UE 기본 합성 글꼴의 대체 typeface와 "Roboto에 없는 글리프" 보조 typeface(DroidSansFallback)다.
// CJK 한자·가나는 대체 typeface가 받는다(33.14절).
constexpr StringView FallbackFontPath =
    "Source/ThirdParty/TestFontDroidSansFallback/aosp-android-4.4_r1/DroidSansFallback.ttf";
constexpr StringView ArabicFontPath = "Source/ThirdParty/TestFontNotoNaskhArabic/"
                                      "google-fonts-06bfe0d62a98/ofl/notonaskharabic/"
                                      "NotoNaskhArabic-wght.ttf";
constexpr StringView HangulRegularPath = "Source/ThirdParty/TestFontNanumGothic/"
                                         "google-fonts-06bfe0d62a98/ofl/nanumgothic/"
                                         "NanumGothic-Regular.ttf";
constexpr StringView HangulBoldPath = "Source/ThirdParty/TestFontNanumGothic/"
                                      "google-fonts-06bfe0d62a98/ofl/nanumgothic/"
                                      "NanumGothic-Bold.ttf";
constexpr StringView HangulExtraBoldPath = "Source/ThirdParty/TestFontNanumGothic/"
                                           "google-fonts-06bfe0d62a98/ofl/nanumgothic/"
                                           "NanumGothic-ExtraBold.ttf";
constexpr StringView EmojiFontPath =
    "Source/ThirdParty/TestFontGenerated/generated-2026-11-24/NotoColorEmoji-U1F600.ttf";

// UE 기본 합성 글꼴의 기본 typeface다(LegacySlateFontInfoCache.cpp 111–122행과 같은 순서·이름·
// hinting). VeryLight는 UE처럼 Light 파일을 Auto hinting으로 쓴다.
constexpr ToolFontFace DefaultFaces[] = {{"Regular", RobotoRegularPath},
                                         {"Italic", RobotoItalicPath},
                                         {"Bold", RobotoBoldPath},
                                         {"BoldItalic", RobotoBoldItalicPath},
                                         {"BoldCondensed", RobotoBoldCondensedPath},
                                         {"BoldCondensedItalic", RobotoBoldCondensedItalicPath},
                                         {"Black", RobotoBlackPath},
                                         {"BlackItalic", RobotoBlackItalicPath},
                                         {"Medium", RobotoMediumPath},
                                         {"Light", RobotoLightPath},
                                         {"VeryLight", RobotoLightPath, text::FontHinting::Auto},
                                         {"Mono", MonoFontPath}};
constexpr ToolFontFace FallbackFaces[] = {{"Regular", FallbackFontPath}};
constexpr ToolFontFace ExplicitFallbackFaces[] = {{"Regular", FallbackFontPath}};
constexpr ToolFontFace ArabicFaces[] = {{"Regular", ArabicFontPath}};
// UE 에디터 한국어 보조와 같은 굵기 배치다(LegacySlateFontInfoCache.cpp 218–238행).
constexpr ToolFontFace HangulFaces[] = {
    {"Regular", HangulRegularPath},    {"Italic", HangulRegularPath},
    {"Bold", HangulBoldPath},          {"BoldItalic", HangulBoldPath},
    {"BoldCondensed", HangulBoldPath}, {"BoldCondensedItalic", HangulBoldPath},
    {"Black", HangulExtraBoldPath},    {"BlackItalic", HangulExtraBoldPath},
    {"Light", HangulRegularPath},      {"VeryLight", HangulRegularPath}};

// 보조 typeface의 code point 구간이다(UE APPEND_RANGE 순서 — UnicodeBlockRange.inl 값).
// 박스 그리기·블록 요소·반각/전각 형태다.
constexpr text::CodePointRange ExplicitFallbackRanges[] = {
    {0x2500, 0x257F}, {0x2580, 0x259F}, {0xFF00, 0xFFEF}};
// 아랍 문자 기본·확장 A·수학 기호·표시형 A·B·보충이다.
constexpr text::CodePointRange ArabicRanges[] = {{0x0600, 0x06FF},   {0x08A0, 0x08FF},
                                                 {0x1EE00, 0x1EEFF}, {0xFB50, 0xFDFF},
                                                 {0xFE70, 0xFEFF},   {0x0750, 0x077F}};
// 한글 자모·자모 확장 A·B·호환 자모·음절이다.
constexpr text::CodePointRange HangulRanges[] = {
    {0x1100, 0x11FF}, {0xA960, 0xA97F}, {0xD7B0, 0xD7FF}, {0x3130, 0x318F}, {0xAC00, 0xD7AF}};

constexpr ToolFontSubTypeface SubTypefaces[] = {{ExplicitFallbackFaces, ExplicitFallbackRanges},
                                                {ArabicFaces, ArabicRanges},
                                                {HangulFaces, HangulRanges}};

static_assert(sizeof(DefaultFaces) / sizeof(DefaultFaces[0]) == ToolFontSet::DefaultTypefaceCount,
              "DefaultTypefaceCount must match the default faces");
static_assert(sizeof(SubTypefaces) / sizeof(SubTypefaces[0]) == ToolFontSet::SubTypefaceCount,
              "SubTypefaceCount must match the sub typefaces");
static_assert(sizeof(FallbackFaces) / sizeof(FallbackFaces[0]) == ToolFontSet::FallbackFaceCount,
              "FallbackFaceCount must match the fallback faces");
static_assert(sizeof(ExplicitFallbackFaces) / sizeof(ExplicitFallbackFaces[0]) ==
                  ToolFontSet::ExplicitFallbackFaceCount,
              "ExplicitFallbackFaceCount must match the explicit fallback faces");
static_assert(sizeof(ArabicFaces) / sizeof(ArabicFaces[0]) == ToolFontSet::ArabicFaceCount,
              "ArabicFaceCount must match the Arabic faces");
static_assert(sizeof(HangulFaces) / sizeof(HangulFaces[0]) == ToolFontSet::HangulFaceCount,
              "HangulFaceCount must match the Hangul faces");

constexpr ToolFontLayout FontLayout{.defaultTypeface = DefaultFaces,
                                    .fallbackTypeface = FallbackFaces,
                                    .subTypefaces = SubTypefaces,
                                    .lastResort = EmojiFontPath,
                                    .icuData = IcuDataPath};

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

// 읽은 글꼴 파일이다. 같은 경로의 face는 data를 함께 쓴다(Light·VeryLight, 한글 굵기 배치).
struct ToolFontLoadedFile {
    StringView path;
    SharedPtr<const text::FontFaceData> data;
};

// 한 번의 Load가 읽은 파일 목록이다. 파일 수는 face 수 + 마지막 수단을 넘지 않는다.
struct ToolFontLoadedFiles {
    ToolFontLoadedFile files[ToolFontSet::FaceEntryCount + 1];
    usize count = 0;
};

Result<void> LoadToolFace(Allocator& allocator, StringView relative, ToolFontLoadedFiles& loaded,
                          SharedPtr<const text::FontFaceData>& out) noexcept {
    for (usize index = 0; index < loaded.count; ++index) {
        if (loaded.files[index].path == relative) {
            out = loaded.files[index].data;
            return Result<void>::Success();
        }
    }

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
    loaded.files[loaded.count] = {relative, out};
    ++loaded.count;
    return Result<void>::Success();
}

// faces를 차례로 읽어 entries에 쓴다. entries는 faces만큼 길어야 한다.
Result<void> LoadToolTypeface(Allocator& allocator, Span<const ToolFontFace> faces,
                              ToolFontLoadedFiles& loaded,
                              text::CompositeTypefaceEntry* entries) noexcept {
    for (usize index = 0; index < faces.Size(); ++index) {
        SharedPtr<const text::FontFaceData> data;
        if (auto face = LoadToolFace(allocator, faces[index].path, loaded, data); !face) {
            return face;
        }

        entries[index] = {faces[index].typeface,
                          {.data = Move(data), .hinting = faces[index].hinting}};
    }

    return Result<void>::Success();
}

} // namespace

const ToolFontLayout& ToolFontSet::Layout() noexcept {
    return FontLayout;
}

ToolFontSet::ToolFontSet(Allocator& allocator) noexcept
    : allocator_(allocator), icuData_(allocator) {
}

Result<void> ToolFontSet::Load() noexcept {
    if (loaded_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto read = ReadToolFile(FontLayout.icuData, icuData_); !read) {
        return read;
    }

    ToolFontLoadedFiles loaded;
    usize next = 0;
    const auto loadTypeface =
        [&](Span<const ToolFontFace> faces,
            Span<const text::CompositeTypefaceEntry>& out) noexcept -> Result<void> {
        if (auto typeface = LoadToolTypeface(allocator_, faces, loaded, faces_ + next); !typeface) {
            return typeface;
        }

        out = Span<const text::CompositeTypefaceEntry>(faces_ + next, faces.Size());
        next += faces.Size();
        return Result<void>::Success();
    };

    if (auto typeface = loadTypeface(FontLayout.defaultTypeface, spec_.defaultTypeface);
        !typeface) {
        return typeface;
    }

    if (auto typeface = loadTypeface(FontLayout.fallbackTypeface, spec_.fallbackTypeface);
        !typeface) {
        return typeface;
    }

    for (usize index = 0; index < SubTypefaceCount; ++index) {
        const ToolFontSubTypeface& sub = FontLayout.subTypefaces[index];
        subTypefaces_[index] = {.ranges = sub.ranges};
        if (auto typeface = loadTypeface(sub.faces, subTypefaces_[index].typeface); !typeface) {
            return typeface;
        }
    }

    SharedPtr<const text::FontFaceData> emoji;
    if (auto face = LoadToolFace(allocator_, FontLayout.lastResort, loaded, emoji); !face) {
        return face;
    }

    spec_.subTypefaces = subTypefaces_;
    spec_.lastResort = {.data = Move(emoji)};
    loaded_ = true;
    return Result<void>::Success();
}

} // namespace rocks::ui
