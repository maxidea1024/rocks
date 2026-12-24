#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/PostRadiaSettings.h>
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

// 갱신 속도는 가장 큰 것을, 나머지는 첫 view의 것을 범위 안으로 잘라 쓴다. views가 비면 기본값이다.
ROCKS_RENDERER_API RadiaSceneQuality
RadiaSceneQualityOf(const RadiaSettings& settings, Span<const PostRadiaSettings> views) noexcept;

} // namespace rocks::render
