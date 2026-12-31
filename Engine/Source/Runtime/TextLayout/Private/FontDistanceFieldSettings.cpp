#include <TextLayout/FontDistanceFieldSettings.h>

namespace rocks::text {

namespace {

bool IsKnownFontRasterMode(FontRasterMode mode) noexcept {
    switch (mode) {
    case FontRasterMode::Bitmap:
    case FontRasterMode::Msdf:
    case FontRasterMode::Sdf:
    case FontRasterMode::SdfApproximation:
        return true;
    }

    return false;
}

bool IsValidFontPpem(uint32 ppem) noexcept {
    return ppem >= MinFontDistanceFieldPpem && ppem <= MaxFontDistanceFieldPpem;
}

bool IsValidFontPpemTable(const FontDistanceFieldPpem& table) noexcept {
    return IsValidFontPpem(table.low) && IsValidFontPpem(table.medium) &&
           IsValidFontPpem(table.high);
}

bool IsValidFixedFontRaster(const FontFaceRaster& raster) noexcept {
    return IsKnownFontRasterMode(raster.mode) &&
           (raster.mode == FontRasterMode::Bitmap ? raster.distanceFieldPpem == 0
                                                  : IsValidFontPpem(raster.distanceFieldPpem));
}

// 등급으로 표 값을 고른다(UE: 1 이하 low, 3 이상 high, 나머지 medium).
uint32 FontPpemForLevel(const FontDistanceFieldPpem& table, int32 level) noexcept {
    if (level <= LowFontDistanceFieldLevel) {
        return table.low;
    }

    if (level >= HighFontDistanceFieldLevel) {
        return table.high;
    }

    return table.medium;
}

} // namespace

bool IsValidFontDistanceFieldSettings(const FontDistanceFieldSettings& settings) noexcept {
    return IsValidFontPpemTable(settings.sdfPpem) && IsValidFontPpemTable(settings.msdfPpem) &&
           IsKnownFontRasterMode(settings.modeOverride.msdf) &&
           IsKnownFontRasterMode(settings.modeOverride.sdf) &&
           IsKnownFontRasterMode(settings.modeOverride.sdfApproximation) &&
           (!settings.isFixed || IsValidFixedFontRaster(settings.fixedRaster));
}

FontFaceRaster ResolveFontFaceRaster(const FontDistanceFieldSettings& settings,
                                     const FontRasterPolicy& policy) noexcept {
    if (!IsValidFontDistanceFieldSettings(settings)) {
        return {};
    }

    if (settings.isFixed) {
        return settings.fixedRaster;
    }

    if (!settings.enabled || !policy.enabled) {
        return {};
    }

    FontRasterMode mode = policy.mode;
    if (settings.overrideModes) {
        switch (mode) {
        case FontRasterMode::Bitmap:
            break;
        case FontRasterMode::Msdf:
            mode = settings.modeOverride.msdf;
            break;
        case FontRasterMode::Sdf:
            mode = settings.modeOverride.sdf;
            break;
        case FontRasterMode::SdfApproximation:
            mode = settings.modeOverride.sdfApproximation;
            break;
        }
    }

    if (mode == FontRasterMode::Bitmap || !IsKnownFontRasterMode(mode)) {
        return {};
    }

    const bool multichannel = mode == FontRasterMode::Msdf;
    return {mode,
            FontPpemForLevel(multichannel ? settings.msdfPpem : settings.sdfPpem, policy.level)};
}

StringView FontRasterModeName(FontRasterMode mode) noexcept {
    const Span<const StringView> names = CVarEnumNames(mode);
    const auto index = static_cast<usize>(mode);
    return index < names.Size() ? names[index] : StringView("Unknown");
}

} // namespace rocks::text
