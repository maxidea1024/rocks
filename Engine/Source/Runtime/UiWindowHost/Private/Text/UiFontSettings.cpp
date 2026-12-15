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

} // namespace

Result<void> RegisterUiFontSettings(config::ConfigContext& context) noexcept {
    return context.Register(DistanceFieldEnableVar, DistanceFieldModeVar, DistanceFieldLevelVar);
}

text::FontRasterPolicy ReadUiFontRasterPolicy() noexcept {
    text::FontRasterPolicy policy;
    policy.enabled = DistanceFieldEnableVar.Get();
    policy.mode = DistanceFieldModeVar.Get();
    policy.level = DistanceFieldLevelVar.Get();
    return policy;
}

} // namespace rocks::ui
