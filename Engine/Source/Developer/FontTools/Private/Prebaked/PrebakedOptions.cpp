#include "../FontToolsLog.h"
#include "PrebakedOptions.h"

#include <Core/Math/MathUtility.h>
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
constexpr float MaxScanRadiusScale = 4.0f;
// 거리장의 이웃 글자가 섞이지 않는 가장 작은 간격이다(UE와 같다).
constexpr int32 MinDistanceFieldPadding = 4;
constexpr float MinDistanceFieldRadius = 1.0f;
// 8 bit의 한 단계가 1/4 화소를 넘지 않는 반경이다.
constexpr float MaxDistanceFieldRadius = 32.0f;

bool IsInRange(StringView name, int32 value, int32 minimum, int32 maximum) noexcept {
    if (value >= minimum && value <= maximum) {
        return true;
    }

    Log::Error(LogFontTools, "{Option} is {Value}; it must be between {Minimum} and {Maximum}",
               name, value, minimum, maximum);
    return false;
}

bool IsInRange(StringView name, float value, float minimum, float maximum) noexcept {
    // NaN은 어느 비교도 참이 아니라 여기서 걸린다.
    if (value >= minimum && value <= maximum) {
        return true;
    }

    Log::Error(LogFontTools, "{Option} is {Value}; it must be between {Minimum} and {Maximum}",
               name, value, minimum, maximum);
    return false;
}

bool AreValid(const PrebakedFontImportOptions& options) noexcept {
    const LinearColor& color = options.foregroundColor;
    const FontBoxExtension& extend = options.extendBox;
    if (options.characterSet > FontImportCharacterSet::Symbol) {
        Log::Error(LogFontTools, "characterSet is {Value}, which is not a character set",
                   static_cast<uint32>(options.characterSet));
        return false;
    }

    return IsInRange("subFaceIndex", options.subFaceIndex, 0, MaxSubFaceIndex) &&
           IsInRange("height", options.height, 1, MaxHeight) &&
           IsInRange("foregroundColor.r", color.r, 0.0f, 1.0f) &&
           IsInRange("foregroundColor.g", color.g, 0.0f, 1.0f) &&
           IsInRange("foregroundColor.b", color.b, 0.0f, 1.0f) &&
           IsInRange("foregroundColor.a", color.a, 0.0f, 1.0f) &&
           IsInRange("pageWidth", options.pageWidth, MinPageSide, MaxPageSide) &&
           IsInRange("pageMaxHeight", options.pageMaxHeight, MinPageSide, MaxPageSide) &&
           IsInRange("padding.x", options.padding.x, 0, MaxPadding) &&
           IsInRange("padding.y", options.padding.y, 0, MaxPadding) &&
           IsInRange("extendBox.top", extend.top, 0, MaxBoxExtension) &&
           IsInRange("extendBox.bottom", extend.bottom, 0, MaxBoxExtension) &&
           IsInRange("extendBox.left", extend.left, 0, MaxBoxExtension) &&
           IsInRange("extendBox.right", extend.right, 0, MaxBoxExtension) &&
           IsInRange("kerning", options.kerning, -MaxKerning, MaxKerning);
}

int32 AlignToFour(int32 value) noexcept {
    return (value + 3) & ~3;
}

// 거리장에만 쓰는 값을 채운다.
Result<void> ResolveDistanceField(const PrebakedFontImportOptions& options,
                                  BakeSettings& out) noexcept {
    if (!IsInRange("distanceFieldScale", options.distanceFieldScale, MinDistanceFieldScale,
                   MaxDistanceFieldScale) ||
        !IsInRange("distanceFieldScanRadiusScale", options.distanceFieldScanRadiusScale, 0.0f,
                   MaxScanRadiusScale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    int32 scale = MinDistanceFieldScale;
    while (scale < options.distanceFieldScale) {
        scale *= 2;
    }

    const int32 maximum = static_cast<int32>(text::MaxBakedPixelHeight);
    if (options.height * scale > maximum) {
        int32 usable = scale;
        while (options.height * usable > maximum) {
            usable /= 2;
        }

        Log::Error(LogFontTools,
                   "distanceFieldScale {Scale} is too large for height {Height}; the largest scale "
                   "that can be used is {Usable}",
                   scale, options.height, usable);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.scale = scale;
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

    return Result<void>::Success();
}

} // namespace

Result<void> ResolveSettings(const PrebakedFontImportOptions& options, BakeSettings& out) noexcept {
    if (!AreValid(options)) {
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
        return ResolveDistanceField(options, out);
    }

    if (options.alphaOnly && options.dropShadow) {
        Log::Info(LogFontTools, "alphaOnly has no effect with dropShadow because the shadow needs "
                                "the color channels");
    }

    return Result<void>::Success();
}

} // namespace rocks::prebaked_font
