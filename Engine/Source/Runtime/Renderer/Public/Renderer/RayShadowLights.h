#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>

namespace rocks::render {

class RenderLightTable;
struct RayShadowSettings;
struct RenderView;
struct ViewLightGrid;
struct ViewLights;

// 그림자를 광선으로 구하는 광원 하나다. 배열의 자리가 마스크의 층 번호다(Docs/Design/RayScene
// 7.1절). 모양과 자리는 GPU 광원 데이터(ViewLightGrid::forwardLightData)에서 읽는다.
struct RayShadowLight {
    // 지난 프레임의 층을 찾는 열쇠다.
    RenderLightId id;
    // forwardLightData의 광원 번호다.
    uint32 lightIndex = 0;
    RenderLightKind kind = RenderLightKind::Point;
    // 픽셀마다의 광선 수(1 이상)다.
    uint32 samples = 1;
    // 투과를 켠 광원인가다(ForwardLightFlagTransmission).
    bool transmission = false;
    // 광원의 sourceRadius에 곱하는 값이다. 방향광의 shadowSourceAngleFactor이고 나머지는 1이다.
    float sourceScale = 1.0f;
    // 광원에 크기가 있어 잡음을 없앨 층인가다(7.5절).
    bool denoise = false;

    bool operator==(const RayShadowLight&) const noexcept = default;
};

// 광원 데이터 칸 9의 w다: contact shadow 대상(bit 0) + 2 × (층 + 1). 셰이더가 정수로 읽는다.
constexpr float PackRayShadowCell(bool contactShadowEligible, uint32 layerPlusOne) noexcept {
    return static_cast<float>((contactShadowEligible ? 1u : 0u) + layerPlusOne * 2u);
}

// 광원 하나가 광선 추적 그림자를 쓰는가다. castShadows는 그림자 규칙(Renderer 30.6.6절)을 적용한
// 값이다. view와 장치의 조건은 보지 않는다.
ROCKS_RENDERER_API bool LightTracesRayShadow(const RenderLightDesc& light, bool castShadows,
                                             const RayShadowSettings& settings) noexcept;

// 그림자의 가장자리가 번지는 광원인가다. 방향광은 shadowSourceAngleFactor를 곱한 뒤의 크기를 본다.
ROCKS_RENDERER_API bool RayShadowLightHasSize(const RenderLightDesc& light) noexcept;

// view가 광선 추적 그림자를 쓸 수 있는가다. Deferred이고 직접광을 그리는 view만 쓴다. capture
// view와 장치의 능력은 부르는 쪽이 본다.
ROCKS_RENDERER_API bool ViewReadsRayShadows(const RenderView& view) noexcept;

// view의 광원 가운데 광선을 쓸 것을 골라 out에 담고, 그 광원의 데이터 칸 9에 층 번호를 적는다.
// 방향광이 먼저이고 지역 광원은 카메라에서 크게 보이는 것부터다. grid는 같은 view와 lights로 만든
// 것이다. dropped는 상한(settings.maxLights)을 넘어 그림자 맵을 쓰는 광원 수다. 오류: 할당 실패.
//
// 사용 예(Renderer::AddViewResult — BuildViewLightGrid 뒤):
//   uint32 dropped = 0;
//   SelectRayShadowLights(view, result.lights, scene.Lights(), settings, result.lightGrid,
//                         result.rayShadows, dropped);
ROCKS_RENDERER_API Result<void>
SelectRayShadowLights(const RenderView& view, const ViewLights& lights,
                      const RenderLightTable& table, const RayShadowSettings& settings,
                      ViewLightGrid& grid, Array<RayShadowLight>& out, uint32& dropped) noexcept;

} // namespace rocks::render
