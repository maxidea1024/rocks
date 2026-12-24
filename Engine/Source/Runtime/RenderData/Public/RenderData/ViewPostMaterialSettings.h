#pragma once

// view 하나의 후처리 머티리얼 설정이다(Docs/Design/Renderer 51.9.6절 PP6c — CVar
// render.post_materials* 값, UE r.PostProcessing.DisableMaterials·r.PostProcessAllowStencilTest·
// r.PostProcessAllowBlendModes). 렌더러는 view를 만들 때 CVar를 읽지 않으므로 호스트가
// render::FillViewPostMaterialSettings로 채운다. 기본값은 UE 기본이다.
//
// 사용 예:
//   render::ViewDesc desc;
//   render::FillViewPostMaterialSettings(desc.postMaterialSettings);
namespace rocks::render {

struct ViewPostMaterialSettings {
    // 거짓이면 후처리 머티리얼을 하나도 그리지 않는다.
    bool enabled = true;
    // 거짓이면 스텐실 시험을 하지 않는다(모든 픽셀을 바꾼다).
    bool stencilTest = true;
    // 거짓이면 blend mode와 상관없이 덮어쓴다.
    bool blendModes = true;

    bool operator==(const ViewPostMaterialSettings&) const noexcept = default;
};

} // namespace rocks::render
