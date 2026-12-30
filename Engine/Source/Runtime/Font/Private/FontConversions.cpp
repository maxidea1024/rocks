#include <Font/FontConversions.h>

namespace rocks {

namespace {

// 미러와 본체의 값이 같은지다. 어긋나면 아래 static_cast가 다른 뜻이 된다.
template <class Mirror, class Body>
constexpr bool SameFontValue(Mirror mirror, Body body) noexcept {
    return static_cast<uint8>(mirror) == static_cast<uint8>(body);
}

static_assert(SameFontValue(FontHinting::Default, text::FontHinting::Default) &&
              SameFontValue(FontHinting::Auto, text::FontHinting::Auto) &&
              SameFontValue(FontHinting::AutoLight, text::FontHinting::AutoLight) &&
              SameFontValue(FontHinting::Monochrome, text::FontHinting::Monochrome) &&
              SameFontValue(FontHinting::None, text::FontHinting::None));
static_assert(SameFontValue(FontLayoutMethod::Metrics, text::FontLayoutMethod::Metrics) &&
              SameFontValue(FontLayoutMethod::BoundingBox, text::FontLayoutMethod::BoundingBox));
static_assert(SameFontValue(FontRasterMode::Bitmap, text::FontRasterMode::Bitmap) &&
              SameFontValue(FontRasterMode::Msdf, text::FontRasterMode::Msdf) &&
              SameFontValue(FontRasterMode::Sdf, text::FontRasterMode::Sdf) &&
              SameFontValue(FontRasterMode::SdfApproximation,
                            text::FontRasterMode::SdfApproximation));

text::FontDistanceFieldPpem ToTextFontPpem(const FontDistanceFieldPpem& ppem) noexcept {
    return {ppem.low, ppem.medium, ppem.high};
}

} // namespace

text::FontHinting ToTextFont(FontHinting hinting) noexcept {
    return static_cast<text::FontHinting>(hinting);
}

text::FontLayoutMethod ToTextFont(FontLayoutMethod method) noexcept {
    return static_cast<text::FontLayoutMethod>(method);
}

text::FontRasterMode ToTextFont(FontRasterMode mode) noexcept {
    return static_cast<text::FontRasterMode>(mode);
}

text::FontDistanceFieldSettings ToTextFont(const FontDistanceFieldSettings& settings) noexcept {
    text::FontDistanceFieldSettings result;
    result.enabled = settings.enabled;
    result.sdfPpem = ToTextFontPpem(settings.sdfPpem);
    result.msdfPpem = ToTextFontPpem(settings.msdfPpem);
    result.overrideModes = settings.overrideModes;
    result.modeOverride.msdf = ToTextFont(settings.modeOverride.msdf);
    result.modeOverride.sdf = ToTextFont(settings.modeOverride.sdf);
    result.modeOverride.sdfApproximation = ToTextFont(settings.modeOverride.sdfApproximation);
    return result;
}

} // namespace rocks
