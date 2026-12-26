#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/PostRadiaSettings.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/RadiaSettings.h>

// view의 설정(PostSettings::radia)에서 정한, 장면에 하나인 surface cache 조명의
// 값이다(Docs/Design/Renderer 37.5m절 7).
namespace rocks::render {

struct RadiaSceneQuality {
    float lightingQuality = 1.0f;
    float updateSpeed = 1.0f;
    // 광선이 가는 가장 먼 거리(cm)다.
    float maxTraceDistance = 20000.0f;
    float diffuseColorBoost = 1.0f;

    bool operator==(const RadiaSceneQuality&) const noexcept = default;
};

// 광선이 가는 가장 먼 거리(cm)다. view의 값에 설정의 배율을 곱하고 범위 안으로 자른다.
ROCKS_RENDERER_API float RadiaMaxTraceDistanceOf(const RadiaSettings& settings,
                                                 const PostRadiaSettings& view) noexcept;

// 표면의 확산색을 밝게 하는 값(1 이상)이다. view의 값을 범위 안으로 자른다.
ROCKS_RENDERER_API float RadiaColorBoostOf(const PostRadiaSettings& view) noexcept;

// 갱신 속도는 가장 큰 것을, 나머지는 첫 view의 것을 범위 안으로 잘라 쓴다. views가 비면 기본값이다.
ROCKS_RENDERER_API RadiaSceneQuality
RadiaSceneQualityOf(const RadiaSettings& settings, Span<const PostRadiaSettings> views) noexcept;

// 이 view의 맨 앞 반투명 표면에 반사를 추적하는가다(37.5r절 5). methods는 view가 쓰기로 정해진
// 방식(RenderView::indirectLighting)이다. 결과를 Radia의 반투명 조명 텍스처에 담으므로 간접광이
// Radia가 아니거나 그것이 꺼지면 거짓이다.
ROCKS_RENDERER_API bool WantsRadiaFrontLayer(const RadiaSettings& settings,
                                             const PostRadiaSettings& view,
                                             const IndirectLightingResolution& methods) noexcept;

} // namespace rocks::render
