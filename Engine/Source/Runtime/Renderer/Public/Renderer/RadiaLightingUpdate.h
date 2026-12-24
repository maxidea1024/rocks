#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/RadiaLights.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RadiaShadowGrid.h>
#include <Renderer/RenderView.h>
#include <ShaderCore/ShaderParameterTypes.h>

// surface cache의 어느 페이지를 이번 프레임에 다시 비출지 정하는
// 식이다(Docs/Design/Renderer 37.5h절 4.2). GPU 쪽은 Radia/RadiaLightingPriority.rsh와
// RadiaLightingBucket.rsf다.
namespace rocks::render {

// 한 프레임에 다시 비추는 넓이를 정사각형으로 볼 때 한 변의 타일 수다(타일 = 8 × 8 texel).
// updateFactor는 atlas 넓이를 나누는 값(직접광이나 간접광의 설정), updateSpeed는 그 넓이에 곱하는
// 값(RadiaSceneQuality), atlasSize는 atlas 한 변의 texel 수다. 멈춘 surface cache(freeze)는 0이다.
ROCKS_RENDERER_API uint32 RadiaLightingUpdateSide(const RadiaSettings& settings, float updateFactor,
                                                  float updateSpeed, uint32 atlasSize) noexcept;

// 페이지가 갱신되는 속도(0–2)다. distance는 가장 가까운 카메라에서 페이지의 상자까지의 거리,
// firstClipmapExtent는 전역 거리장 첫 clipmap의 반 크기(cm)다.
ROCKS_RENDERER_API float RadiaUpdateSpeed(double distance, double firstClipmapExtent,
                                          bool nearFrustum) noexcept;

// 급한 순서의 칸(0이 가장 급하다)이다. frames는 마지막으로 비춘 뒤의 프레임 수(1 이상)다.
ROCKS_RENDERER_API uint32 RadiaUpdateBucket(uint32 frames, float speed) noexcept;

// 이번에 비추는 칸이다. lastBucket보다 급한 칸은 모두, lastBucket은 limit개까지 비춘다.
struct RadiaUpdateLimit {
    uint32 lastBucket = 0;
    uint32 limit = 0;

    bool operator==(const RadiaUpdateLimit&) const noexcept = default;
};

// tilesOfBucket은 RadiaLightingBucketCount개다. 모두 들어가면 lastBucket이 칸 수와 같다.
ROCKS_RENDERER_API RadiaUpdateLimit SelectRadiaUpdateLimit(Span<const uint32> tilesOfBucket,
                                                           uint32 budget) noexcept;

// view 하나를 셰이더가 읽는 행(RadiaLightingViewFloat4Count개)으로 쓴다. frustumDistance(cm)는
// 절두체의 여유이고, 음수면 절두체를 보지 않는다(어느 상자도 가깝지 않다).
ROCKS_RENDERER_API void PackRadiaLightingView(const RenderView& view, float frustumDistance,
                                              Span<shader::ShaderFloat4> out) noexcept;

// 렌더러가 이번 프레임에 정한 surface cache 조명의 입력이다. RendererGpu가 읽는다.
struct RadiaLightingFrame {
    explicit RadiaLightingFrame(Allocator& allocator) noexcept
        : views(allocator), lights(allocator) {
    }

    // Radia를 쓰는 view의 번호(Renderer::Views)다. 비어 있으면 비추지 않는다. 첫 view의 카메라가
    // 광원 위치의 기준이다.
    Array<uint32> views;
    RadiaLights lights;
    // 메시 거리장으로 추적하는 directional 광원의 격자다(37.5i절).
    RadiaShadowGrids shadows;
    // 전역 거리장 첫 clipmap의 반 크기(cm)다.
    double firstClipmapExtent = 0.0;
    // Radia를 쓰는 view들의 설정이다. 그런 view가 없는 프레임은 앞의 값을 그대로 둔다(조명 atlas를
    // 다시 만들지 않는다).
    RadiaSceneQuality quality;

    void Clear() noexcept {
        views.Clear();
        lights.Clear();
        shadows = RadiaShadowGrids{};
        firstClipmapExtent = 0.0;
    }
};

} // namespace rocks::render
