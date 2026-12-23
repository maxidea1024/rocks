#include "PostMaterialCVars.h"

#include <Config/CVar.h>
#include <Renderer/RendererSettings.h>

// 설정 render.post_materials*다(Docs/Design/Renderer 51.9.6절 PP6c). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace post_material_cvars_detail {

constinit CVar<int32> EnabledVar =
    cvar::Var("render.post_materials", 1)
        .Help("Draw post process materials; 0 draws none of them (UE "
              "r.PostProcessing.DisableMaterials).")
        .Range(0, 1);

constinit CVar<int32> StencilTestVar =
    cvar::Var("render.post_materials.stencil_test", 1)
        .Help("Let post process materials test the custom stencil; 0 changes every pixel (UE "
              "r.PostProcessAllowStencilTest).")
        .Range(0, 1);

constinit CVar<int32> BlendModesVar =
    cvar::Var("render.post_materials.blend_modes", 1)
        .Help("Let post process materials that output alpha blend; 0 always overwrites (UE "
              "r.PostProcessAllowBlendModes).")
        .Range(0, 1);

} // namespace post_material_cvars_detail

Result<void> RegisterPostMaterialCVars(config::ConfigContext& context) noexcept {
    namespace cvars = post_material_cvars_detail;
    return context.Register(cvars::EnabledVar, cvars::StencilTestVar, cvars::BlendModesVar);
}

void FillViewPostMaterialSettings(ViewPostMaterialSettings& out) noexcept {
    namespace cvars = post_material_cvars_detail;
    out.enabled = cvars::EnabledVar.Get() != 0;
    out.stencilTest = cvars::StencilTestVar.Get() != 0;
    out.blendModes = cvars::BlendModesVar.Get() != 0;
}

} // namespace rocks::render
