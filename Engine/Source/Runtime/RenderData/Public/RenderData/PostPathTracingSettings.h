#pragma once

#include <Base/Types.h>

// view 하나의 경로 추적 설정이다(Docs/Design/RayScene 10.9·11.2절 — UE 5.8 FPostProcessSettings
// PathTracing*, 기본값은 Engine/Private/Scene.cpp). RenderMode::PathTracing인 view만 쓰고, 바뀌면
// 누적을 다시 시작한다.
//
// 사용 예(반사만 본다):
//   render::PostPathTracingParts& parts = desc.post.pathTracing.parts;
//   parts = render::PostPathTracingParts{};
//   parts.emissive = parts.diffuse = parts.indirectDiffuse = false;
namespace rocks::render {

// 그림에 더하는 빛의 몫이다. 앞의 넷은 카메라에 바로 보이는 표면(유리 너머의 것도)과 매질의
// 자체발광과 직접광이고, indirect*는 거기서 처음 튕긴 lobe가 그것인 빛이다.
struct PostPathTracingParts {
    bool emissive = true;
    bool diffuse = true;
    bool specular = true;
    bool volume = true;
    bool indirectDiffuse = true;
    bool indirectSpecular = true;
    bool indirectVolume = true;

    bool operator==(const PostPathTracingParts&) const noexcept = default;
};

struct PostPathTracingSettings {
    // 누적의 목표 표본 수(1 이상)와 가장 많은 튕김 수다.
    uint32 samplesPerPixel = 2048;
    uint32 maxBounces = 32;
    // 튕긴 광선 하나가 가져오는 빛의 상한(노출을 곱한 값)이다. 낮추면 흰 점이 줄고 그만큼
    // 어두워진다. 0이면 자르지 않는다.
    float maxPathIntensity = 24.0f;
    // 튕긴 광선이 만난 표면의 자체발광을 더한다. 거짓이어도 바로 보이는 자체발광은 남는다.
    bool emissiveMaterials = true;
    // 후처리로 흐리는 대신 렌즈에서 광선을 쏜다. 피사계 심도를 켠 원근 view에서만 뜻이 있다.
    bool referenceDepthOfField = false;
    // 대기를 하늘 pass로 그리는 대신 경로가 지나며 산란하게 한다. 그 view는 sky light를 쓰지
    // 않는다.
    bool referenceAtmosphere = false;
    // 다 쌓은 그림의 잡음을 지운다. 잡음 제거 공급자가 없으면 뜻이 없다.
    bool denoiser = true;
    PostPathTracingParts parts;

    bool operator==(const PostPathTracingSettings&) const noexcept = default;
};

} // namespace rocks::render
