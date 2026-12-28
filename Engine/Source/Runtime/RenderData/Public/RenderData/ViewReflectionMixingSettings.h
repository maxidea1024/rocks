#pragma once

#include <Base/Types.h>

// view 하나가 반사 capture를 구운 조명과 섞는 설정이다(Docs/Design/Renderer 30.6.8절 RS7e3 — CVar
// render.reflection_capture.lightmap_* 값, UE r.ReflectionEnvironmentLightmapMixing 등 다섯).
// 렌더러는 view를 만들 때 CVar를 읽지 않으므로 호스트가 render::FillViewReflectionMixingSettings로
// 채운다. 기본값은 UE 기본이고 유한하지 않은 값은 ValidateViewDesc가 거부한다.
//
// 사용 예:
//   render::ViewDesc desc;
//   render::FillViewReflectionMixingSettings(desc.reflectionMixingSettings);
namespace rocks::render {

struct ViewReflectionMixingSettings {
    // 거짓이면 섞지 않는다(capture 밝기 그대로).
    bool enabled = true;
    // 참이면 beginRoughness부터 endRoughness까지 섞기를 서서히 켜고, 거짓이면 모든 roughness에서
    // 섞는다.
    bool basedOnRoughness = true;
    float beginRoughness = 0.1f;
    float endRoughness = 0.3f;
    // 구운 조명이 capture보다 밝을 때 반사에 곱하는 배율의 상한이다.
    float largestWeight = 10000.0f;

    bool operator==(const ViewReflectionMixingSettings&) const noexcept = default;
};

} // namespace rocks::render
