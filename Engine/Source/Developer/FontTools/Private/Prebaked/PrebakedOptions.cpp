#include "../FontToolsLog.h"
#include "PrebakedCharacterSet.h"
#include "PrebakedOptions.h"

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Font/PrebakedFontMetrics.h>
#include <FontTools/PrebakedFontOptionIssue.h>
#include <TextLayout/FontGlyphBaker.h>

namespace rocks::prebaked_font {

namespace {

constexpr int32 MaxSubFaceIndex = 65535;
constexpr int32 MaxHeight = 1024;
constexpr int32 MinPageSide = 4;
constexpr int32 MaxPageSide = 8192;
constexpr int32 MaxPadding = 256;
constexpr int32 MaxBoxExtension = 1024;
constexpr int32 MaxKerning = 1024;
constexpr int32 MinDistanceFieldScale = 2;
constexpr int32 MaxDistanceFieldScale = 64;
constexpr int32 MaxScanRadiusScale = 4;
// 거리장의 이웃 글자가 섞이지 않는 가장 작은 간격이다(UE와 같다).
constexpr int32 MinDistanceFieldPadding = 4;
// 간격의 반까지 거리를 적는다(marginX·marginY).
static_assert(static_cast<float>(MinDistanceFieldPadding / 2) >=
              PrebakedFontMetrics::DistanceFieldMargin);
constexpr float MinDistanceFieldRadius = 1.0f;
// 8 bit의 한 단계가 1/4 화소를 넘지 않는 반경이다.
constexpr float MaxDistanceFieldRadius = 32.0f;

using OptionIssue = PrebakedFontOptionIssue;

// 정수나 실수 칸 하나의 범위다.
struct OptionRange {
    StringView option;
    double value;
    int32 minimum;
    int32 maximum;
};

OptionIssue FindOutOfRange(Span<const OptionRange> ranges) noexcept {
    for (const OptionRange& range : ranges) {
        // NaN은 어느 비교도 참이 아니라 여기서 걸린다.
        if (!(range.value >= range.minimum && range.value <= range.maximum)) {
            return {.kind = OptionIssue::Kind::OutOfRange,
                    .option = range.option,
                    .value = range.value,
                    .minimum = range.minimum,
                    .maximum = range.maximum};
        }
    }

    return {};
}

// 거리장의 배율을 2의 거듭제곱으로 올린 값이다.
int32 DistanceFieldScaleOf(const PrebakedFontImportOptions& options) noexcept {
    int32 scale = MinDistanceFieldScale;
    while (scale < options.distanceFieldScale) {
        scale *= 2;
    }

    return scale;
}

// 거리장에만 쓰는 값의 잘못이다. height는 범위 안이다.
OptionIssue FindDistanceFieldIssue(const PrebakedFontImportOptions& options) noexcept {
    const OptionRange ranges[] = {
        {"distanceFieldScale", static_cast<double>(options.distanceFieldScale),
         MinDistanceFieldScale, MaxDistanceFieldScale},
        {"distanceFieldScanRadiusScale", options.distanceFieldScanRadiusScale, 0,
         MaxScanRadiusScale},
    };
    if (const OptionIssue issue = FindOutOfRange(ranges); issue.kind != OptionIssue::Kind::None) {
        return issue;
    }

    const int32 scale = DistanceFieldScaleOf(options);
    const int32 maximum = static_cast<int32>(text::MaxBakedPixelHeight);
    if (options.height * scale <= maximum) {
        return {};
    }

    int32 usable = scale;
    while (options.height * usable > maximum) {
        usable /= 2;
    }

    return {.kind = OptionIssue::Kind::ScaleTooLarge,
            .option = "distanceFieldScale",
            .value = static_cast<double>(scale),
            .maximum = usable};
}

// 문자를 고르는 칸이 아닌 것의 첫 잘못이다.
OptionIssue FindValueIssue(const PrebakedFontImportOptions& options) noexcept {
    if (options.characterSet > FontImportCharacterSet::Symbol) {
        return {.kind = OptionIssue::Kind::UnknownCharacterSet,
                .option = "characterSet",
                .value = static_cast<double>(options.characterSet)};
    }

    const LinearColor& color = options.foregroundColor;
    const FontBoxExtension& extend = options.extendBox;
    const auto whole = [](int32 value) noexcept { return static_cast<double>(value); };
    const OptionRange ranges[] = {
        {"subFaceIndex", whole(options.subFaceIndex), 0, MaxSubFaceIndex},
        {"height", whole(options.height), 1, MaxHeight},
        {"foregroundColor.r", color.r, 0, 1},
        {"foregroundColor.g", color.g, 0, 1},
        {"foregroundColor.b", color.b, 0, 1},
        {"foregroundColor.a", color.a, 0, 1},
        {"pageWidth", whole(options.pageWidth), MinPageSide, MaxPageSide},
        {"pageMaxHeight", whole(options.pageMaxHeight), MinPageSide, MaxPageSide},
        {"padding.x", whole(options.padding.x), 0, MaxPadding},
        {"padding.y", whole(options.padding.y), 0, MaxPadding},
        {"extendBox.top", whole(extend.top), 0, MaxBoxExtension},
        {"extendBox.bottom", whole(extend.bottom), 0, MaxBoxExtension},
        {"extendBox.left", whole(extend.left), 0, MaxBoxExtension},
        {"extendBox.right", whole(extend.right), 0, MaxBoxExtension},
        {"kerning", whole(options.kerning), -MaxKerning, MaxKerning},
    };
    if (const OptionIssue issue = FindOutOfRange(ranges); issue.kind != OptionIssue::Kind::None) {
        return issue;
    }

    return options.distanceFieldAlpha ? FindDistanceFieldIssue(options) : OptionIssue{};
}

void LogValueIssue(const PrebakedFontImportOptions& options, const OptionIssue& issue) noexcept {
    switch (issue.kind) {
    case OptionIssue::Kind::OutOfRange:
        Log::Error(LogFontTools, "{Option} is {Value}; it must be between {Minimum} and {Maximum}",
                   issue.option, issue.value, issue.minimum, issue.maximum);
        return;
    case OptionIssue::Kind::UnknownCharacterSet:
        Log::Error(LogFontTools, "characterSet is {Value}, which is not a character set",
                   issue.value);
        return;
    case OptionIssue::Kind::ScaleTooLarge:
        Log::Error(LogFontTools,
                   "distanceFieldScale {Scale} is too large for height {Height}; the largest scale "
                   "that can be used is {Usable}",
                   issue.value, options.height, issue.maximum);
        return;
    case OptionIssue::Kind::None:
    case OptionIssue::Kind::InvalidRange:
        // 문자의 잘못은 SelectCharacters가 적는다.
        return;
    }
}

int32 AlignToFour(int32 value) noexcept {
    return (value + 3) & ~3;
}

// 거리장에만 쓰는 값을 채운다. 옵션은 검사했다.
void ResolveDistanceField(const PrebakedFontImportOptions& options, BakeSettings& out) noexcept {
    out.scale = DistanceFieldScaleOf(options);
    // 덮임이 부분인 화소에서 경계의 자리를 찾으므로 늘 부드럽게, 격자에 맞추지 않고 그린다.
    out.antialiasing = true;
    out.hinting = false;
    out.alphaOnly = true;
    out.dropShadow = false;
    out.paddingX = math::Max(options.padding.x, MinDistanceFieldPadding);
    out.paddingY = math::Max(options.padding.y, MinDistanceFieldPadding);
    out.marginX = out.paddingX / 2;
    out.marginY = out.paddingY / 2;
    const float radius =
        static_cast<float>(options.height) * 0.5f * options.distanceFieldScanRadiusScale;
    out.distanceFieldRadius = math::Clamp(radius, MinDistanceFieldRadius, MaxDistanceFieldRadius);
    if (radius > MaxDistanceFieldRadius) {
        Log::Info(LogFontTools,
                  "The distance field radius is limited to {Maximum} pixels; {Requested} was "
                  "requested",
                  MaxDistanceFieldRadius, radius);
    }

    if (options.dropShadow) {
        Log::Info(LogFontTools, "dropShadow has no effect on distance fields; the material that "
                                "draws the text makes the shadow");
    }
}

} // namespace

Result<void> ResolveSettings(const PrebakedFontImportOptions& options, BakeSettings& out) noexcept {
    if (const OptionIssue issue = FindValueIssue(options); issue.kind != OptionIssue::Kind::None) {
        LogValueIssue(options, issue);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = BakeSettings{};
    out.subFaceIndex = options.subFaceIndex;
    out.height = options.height;
    out.antialiasing = options.antialiasing;
    out.bold = options.bold;
    out.italic = options.italic;
    out.underline = options.underline;
    out.dropShadow = options.dropShadow;
    out.symbolCharacters = options.characterSet == FontImportCharacterSet::Symbol;
    out.distanceField = options.distanceFieldAlpha;
    out.alphaOnly = options.alphaOnly && !options.dropShadow;
    out.color = options.foregroundColor;
    out.pageWidth = AlignToFour(options.pageWidth);
    out.pageMaxHeight = AlignToFour(options.pageMaxHeight);
    out.paddingX = options.padding.x;
    out.paddingY = options.padding.y;
    out.extendBox = options.extendBox;
    out.kerning = options.kerning;
    if (options.distanceFieldAlpha) {
        ResolveDistanceField(options, out);
    } else if (options.alphaOnly && options.dropShadow) {
        Log::Info(LogFontTools, "alphaOnly has no effect with dropShadow because the shadow needs "
                                "the color channels");
    }

    return Result<void>::Success();
}

} // namespace rocks::prebaked_font

namespace rocks {

PrebakedFontOptionIssue
CheckPrebakedFontOptions(const PrebakedFontImportOptions& options) noexcept {
    using Kind = PrebakedFontOptionIssue::Kind;
    PrebakedFontOptionIssue issue = prebaked_font::FindValueIssue(options);
    if (issue.kind != Kind::None) {
        return issue;
    }

    for (usize index = 0; index < options.unicodeRanges.Size(); ++index) {
        if (!prebaked_font::IsValidCodePointRange(options.unicodeRanges[index])) {
            return {.kind = Kind::InvalidRange,
                    .option = "unicodeRanges",
                    .item = static_cast<uint32>(index)};
        }
    }

    return issue;
}

} // namespace rocks
