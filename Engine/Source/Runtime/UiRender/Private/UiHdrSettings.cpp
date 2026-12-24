#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <UiRender/UiHdrSettings.h>

// HDR 창의 UI 설정이다(Docs/Design/Renderer 51.8.17절 — UE r.HDR.UI.*). 범위 밖 대입은 거부한다.
namespace rocks::ui {

namespace {

constexpr UiHdrOutputSettings Defaults;

constinit CVar<float> LevelVar =
    cvar::Var("render.hdr.ui.level", Defaults.uiLevel)
        .Help("Luminance multiplier of the UI on a high dynamic range display (UE r.HDR.UI.Level).")
        .Range(0.0f, 10.0f);

constinit CVar<int32> NitsModeVar =
    cvar::Var("render.hdr.ui.nits_mode", 0)
        .Help("Luminance of UI white: 0 render.hdr.paper_white, 1 render.hdr.ui.nits (UE "
              "r.HDR.UI.Luminance.Mode).")
        .Range(0, 1);

constinit CVar<float> NitsVar =
    cvar::Var("render.hdr.ui.nits", Defaults.uiNits)
        .Help("Luminance of UI white in nits when render.hdr.ui.nits_mode is 1 (UE "
              "r.HDR.UI.Luminance).")
        .Range(80.0f, 1000.0f);

constinit CVar<int32> TransferVar =
    cvar::Var("render.hdr.ui.eotf", static_cast<int32>(Defaults.transfer))
        .Help("Curve that turns UI colors into light: 0 gamma 2.4, 1 sRGB (UE "
              "r.HDR.UI.CompositeEOTF).")
        .Range(0, 1);

constinit CVar<int32> BlendVar =
    cvar::Var("render.hdr.ui.blend", static_cast<int32>(Defaults.blend))
        .Help("How translucent UI mixes with the scene: 0 perceptual, 1 linear with the scene "
              "toned down behind the UI (UE r.HDR.UI.CompositeBlend).")
        .Range(0, 1);

} // namespace

Result<void> RegisterUiHdrSettings(config::ConfigContext& context) noexcept {
    return context.Register(LevelVar, NitsModeVar, NitsVar, TransferVar, BlendVar);
}

UiHdrOutputSettings ReadUiHdrOutput(bool enabled, float paperWhiteNits,
                                    UiHdrEncoding encoding) noexcept {
    UiHdrOutputSettings settings;
    settings.enabled = enabled;
    settings.encoding = encoding;
    settings.paperWhiteNits = paperWhiteNits;
    settings.uiNits = NitsModeVar.Get() != 0 ? NitsVar.Get() : paperWhiteNits;
    settings.uiLevel = LevelVar.Get();
    settings.transfer = static_cast<UiHdrTransfer>(TransferVar.Get());
    settings.blend = static_cast<UiHdrBlend>(BlendVar.Get());
    return settings;
}

} // namespace rocks::ui
