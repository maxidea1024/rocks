#include "FontCacheCommands.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <UiWindowHost/Text/UiFontSettings.h>

namespace rocks::ui {

namespace {

constinit CVar<bool> DistanceFieldEnableVar =
    cvar::Var("ui.font.distance_field_enable", true)
        .Help("Enables distance field text rendering; false draws every font face as a bitmap "
              "(UE UI.SlateSDFText.Enable).");

constinit CVar<text::FontRasterMode> DistanceFieldModeVar =
    cvar::Var("ui.font.distance_field_mode", text::FontRasterMode::Bitmap)
        .Help("Rasterization mode of font faces with distance field rendering enabled: Bitmap, "
              "Msdf, Sdf or SdfApproximation (UE UI.SlateSDFText.RasterizationMode).");

constinit CVar<int32> DistanceFieldLevelVar =
    cvar::Var("ui.font.distance_field_level", text::DefaultFontDistanceFieldLevel)
        .Help("Distance field resolution level of font faces: 1 low, 2 medium, 3 high (UE "
              "UI.SlateSDFText.ResolutionLevel).");

constinit CVar<bool> UnloadFaceDataOnFlushVar =
    cvar::Var("ui.font.unload_face_data_on_flush", true)
        .Help("Closes font faces that were not used since the previous flush when the glyph cache "
              "is flushed (UE Slate.UnloadFreeTypeDataOnFlush).");

// UE Localization.HangulTextWrappingMethod의 PerSyllable 값이다(나머지 값은 모두 단어 단위다).
constexpr int32 HangulWrappingPerSyllable = 0;
constexpr int32 HangulWrappingPerWord = 1;

constinit CVar<int32> HangulWrappingVar =
    cvar::Var("ui.text.hangul_wrapping", HangulWrappingPerWord)
        .Help("How Hangul text wraps: 0 between any two syllables, 1 only between words (UE "
              "Localization.HangulTextWrappingMethod).");

} // namespace

Result<void> RegisterUiFontSettings(config::ConfigContext& context) noexcept {
    if (auto registered =
            context.Register(DistanceFieldEnableVar, DistanceFieldModeVar, DistanceFieldLevelVar,
                             UnloadFaceDataOnFlushVar, HangulWrappingVar);
        !registered) {
        return registered;
    }

    return RegisterFontCacheCommands(context);
}

text::FontRasterPolicy ReadUiFontRasterPolicy() noexcept {
    text::FontRasterPolicy policy;
    policy.enabled = DistanceFieldEnableVar.Get();
    policy.mode = DistanceFieldModeVar.Get();
    policy.level = DistanceFieldLevelVar.Get();
    return policy;
}

bool ReadUiFontUnloadFacesOnFlush() noexcept {
    return UnloadFaceDataOnFlushVar.Get();
}

text::HangulWrapping ReadUiHangulWrapping() noexcept {
    return HangulWrappingVar.Get() == HangulWrappingPerSyllable ? text::HangulWrapping::Syllable
                                                                : text::HangulWrapping::Word;
}

} // namespace rocks::ui
