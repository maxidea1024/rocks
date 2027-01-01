#include <TestSupport/Test.h>
#include <TextLayout/FontDistanceFieldSettings.h>

using namespace rocks;
namespace font_distance_field_settings_tests_file {

// face 거리장 설정과 기기 정책으로 래스터 방식을 고르는 시험이다(Docs/Design/UiToolkit 49.2절
// UO1b1 — UE UFontFace::UpdateDeviceRasterizationSettings).

namespace {

constexpr uint32 DefaultSdfLow = 32;
constexpr uint32 DefaultSdfMedium = 48;
constexpr uint32 DefaultSdfHigh = 64;
constexpr uint32 DefaultMsdfMedium = 40;
constexpr uint32 DefaultMsdfHigh = 56;
constexpr int32 BelowLowLevel = -3;
constexpr int32 AboveHighLevel = 9;
constexpr uint8 UnknownRasterMode = 0xFF;
constexpr uint32 FixedPpem = 48;

text::FontDistanceFieldSettings EnabledSettings() noexcept {
    text::FontDistanceFieldSettings settings;
    settings.enabled = true;
    return settings;
}

text::FontRasterPolicy Policy(text::FontRasterMode mode,
                              int32 level = text::DefaultFontDistanceFieldLevel) noexcept {
    text::FontRasterPolicy policy;
    policy.mode = mode;
    policy.level = level;
    return policy;
}

text::FontDistanceFieldSettings FixedSettings(text::FontRasterMode mode, uint32 ppem) noexcept {
    text::FontDistanceFieldSettings settings;
    settings.isFixed = true;
    settings.fixedRaster = {mode, ppem};
    return settings;
}

} // namespace

TEST(TextLayout_FontFaceRasterFollowsSettingsAndPolicy) {
    const text::FontDistanceFieldSettings settings = EnabledSettings();
    // 기본 정책(모드 Bitmap)은 비트맵이다(UE 기본 RasterizationMode).
    CHECK((text::ResolveFontFaceRaster(settings, {}) == text::FontFaceRaster{}));

    // Msdf는 msdfPpem, Sdf·SdfApproximation은 sdfPpem에서 등급으로 고른다.
    const text::FontFaceRaster msdf =
        text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Msdf));
    CHECK(msdf.mode == text::FontRasterMode::Msdf && msdf.distanceFieldPpem == DefaultMsdfMedium);
    const text::FontFaceRaster sdf =
        text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Sdf));
    CHECK(sdf.mode == text::FontRasterMode::Sdf && sdf.distanceFieldPpem == DefaultSdfMedium);
    const text::FontFaceRaster approximation =
        text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::SdfApproximation));
    CHECK(approximation.mode == text::FontRasterMode::SdfApproximation &&
          approximation.distanceFieldPpem == DefaultSdfMedium);

    // 등급은 1 이하 low, 3 이상 high다(UE ResolutionLevel).
    CHECK(text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Sdf, BelowLowLevel))
              .distanceFieldPpem == DefaultSdfLow);
    CHECK(text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Sdf, AboveHighLevel))
              .distanceFieldPpem == DefaultSdfHigh);
    CHECK(text::ResolveFontFaceRaster(
              settings, Policy(text::FontRasterMode::Msdf, text::HighFontDistanceFieldLevel))
              .distanceFieldPpem == DefaultMsdfHigh);

    // face 설정이 꺼졌거나 정책이 꺼졌으면 비트맵이다.
    CHECK((text::ResolveFontFaceRaster({}, Policy(text::FontRasterMode::Msdf)) ==
           text::FontFaceRaster{}));
    text::FontRasterPolicy disabled = Policy(text::FontRasterMode::Msdf);
    disabled.enabled = false;
    CHECK((text::ResolveFontFaceRaster(settings, disabled) == text::FontFaceRaster{}));
}

TEST(TextLayout_FontFaceRasterAppliesModeOverrides) {
    text::FontDistanceFieldSettings settings = EnabledSettings();
    settings.overrideModes = true;
    settings.modeOverride.msdf = text::FontRasterMode::Sdf;
    settings.modeOverride.sdf = text::FontRasterMode::Bitmap;
    // Msdf 기기에서 Sdf로 바뀌면 ppem도 sdfPpem에서 고른다.
    const text::FontFaceRaster msdf =
        text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Msdf));
    CHECK(msdf.mode == text::FontRasterMode::Sdf && msdf.distanceFieldPpem == DefaultSdfMedium);
    // 재정의가 Bitmap이면 비트맵이다.
    CHECK((text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Sdf)) ==
           text::FontFaceRaster{}));
    // 재정의 표는 overrideModes가 참일 때만 쓴다.
    settings.overrideModes = false;
    CHECK(text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Sdf)).mode ==
          text::FontRasterMode::Sdf);
}

// 고정한 방식은 기기 정책, face의 켬·끔, 재정의 표보다 앞선다(글꼴 설계 17.9절).
TEST(TextLayout_FontFaceRasterCanBeFixed) {
    const text::FontFaceRaster expected{text::FontRasterMode::Sdf, FixedPpem};
    text::FontDistanceFieldSettings settings = FixedSettings(text::FontRasterMode::Sdf, FixedPpem);
    CHECK(text::ResolveFontFaceRaster(settings, {}) == expected);
    CHECK(text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Msdf)) == expected);
    text::FontRasterPolicy disabled = Policy(text::FontRasterMode::Msdf);
    disabled.enabled = false;
    CHECK(text::ResolveFontFaceRaster(settings, disabled) == expected);

    settings.enabled = true;
    settings.overrideModes = true;
    settings.modeOverride.sdf = text::FontRasterMode::Bitmap;
    CHECK(text::ResolveFontFaceRaster(settings, Policy(text::FontRasterMode::Sdf)) == expected);

    // 켜진 face를 비트맵으로 고정한다.
    text::FontDistanceFieldSettings bitmap = EnabledSettings();
    bitmap.isFixed = true;
    CHECK((text::ResolveFontFaceRaster(bitmap, Policy(text::FontRasterMode::Msdf)) ==
           text::FontFaceRaster{}));

    // 고정하지 않았으면 fixedRaster는 듣지 않는다.
    settings = EnabledSettings();
    settings.fixedRaster = expected;
    CHECK((text::ResolveFontFaceRaster(settings, {}) == text::FontFaceRaster{}));
}

TEST(TextLayout_FixedFontRasterIsValidatedAndCompared) {
    const auto valid = [](text::FontRasterMode mode, uint32 ppem) noexcept {
        return text::IsValidFontDistanceFieldSettings(FixedSettings(mode, ppem));
    };
    CHECK(valid(text::FontRasterMode::Bitmap, 0));
    CHECK(!valid(text::FontRasterMode::Bitmap, FixedPpem));
    CHECK(valid(text::FontRasterMode::Msdf, text::MinFontDistanceFieldPpem));
    CHECK(valid(text::FontRasterMode::Msdf, text::MaxFontDistanceFieldPpem));
    CHECK(!valid(text::FontRasterMode::Msdf, text::MinFontDistanceFieldPpem - 1));
    CHECK(!valid(text::FontRasterMode::Msdf, text::MaxFontDistanceFieldPpem + 1));
    CHECK(!valid(static_cast<text::FontRasterMode>(UnknownRasterMode), FixedPpem));

    // 잘못된 고정 값은 비트맵이다.
    CHECK((text::ResolveFontFaceRaster(FixedSettings(text::FontRasterMode::Sdf, 1), {}) ==
           text::FontFaceRaster{}));

    // ppem이 같은 근사와 SDF도 다른 설정이다. 같으면 두 face가 글리프를 나눠 쓴다.
    CHECK(!(FixedSettings(text::FontRasterMode::Sdf, FixedPpem) ==
            FixedSettings(text::FontRasterMode::SdfApproximation, FixedPpem)));
    CHECK(!(FixedSettings(text::FontRasterMode::Sdf, FixedPpem) ==
            FixedSettings(text::FontRasterMode::Sdf, FixedPpem + 1)));
}

TEST(TextLayout_FontDistanceFieldSettingsValidation) {
    CHECK(text::IsValidFontDistanceFieldSettings({}));
    text::FontDistanceFieldSettings low;
    low.msdfPpem.low = text::MinFontDistanceFieldPpem - 1;
    CHECK(!text::IsValidFontDistanceFieldSettings(low));
    text::FontDistanceFieldSettings high;
    high.sdfPpem.high = text::MaxFontDistanceFieldPpem + 1;
    CHECK(!text::IsValidFontDistanceFieldSettings(high));
    text::FontDistanceFieldSettings unknown;
    unknown.modeOverride.sdfApproximation = static_cast<text::FontRasterMode>(UnknownRasterMode);
    CHECK(!text::IsValidFontDistanceFieldSettings(unknown));
    // 잘못된 설정은 켜져 있어도 비트맵이다(검사는 조합 글꼴을 만들 때 한다).
    high.enabled = true;
    CHECK((text::ResolveFontFaceRaster(high, Policy(text::FontRasterMode::Sdf)) ==
           text::FontFaceRaster{}));
    // 정책 모드가 모르는 값이어도 비트맵이다.
    CHECK((text::ResolveFontFaceRaster(
               EnabledSettings(), Policy(static_cast<text::FontRasterMode>(UnknownRasterMode))) ==
           text::FontFaceRaster{}));

    CHECK(text::FontRasterModeName(text::FontRasterMode::SdfApproximation) ==
          StringView("SdfApproximation"));
    CHECK(text::FontRasterModeName(static_cast<text::FontRasterMode>(UnknownRasterMode)) ==
          StringView("Unknown"));
}

} // namespace font_distance_field_settings_tests_file
