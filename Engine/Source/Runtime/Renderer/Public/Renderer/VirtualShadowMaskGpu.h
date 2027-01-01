#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VirtualShadowSettings.h>

// 그림자 맵 안의 광선으로 가상 그림자의 화면 마스크를 만드는 pass다(Docs/Design/VirtualShadows
// 10장). 렌더 lane에서만 부른다.
//
// 사용 예(가상 그림자를 그린 뒤, Deferred 직접광 앞, 화면마다):
//   VirtualShadowMaskInputs inputs;
//   inputs.reads = virtualShadows;
//   inputs.directionalLights = lights; // SelectVirtualShadowMaskLights의 결과
//   ... // View 상수, GBuffer, 광원 데이터, 파란 잡음, 그리는 크기
//   auto targets = AddVirtualShadowMaskPasses(graph, cache, shaders, opened, inputs);
//   ... // FillEmptyVirtualShadowMasks로 만들지 않은 쪽을 채운다
//   lighting.virtualShadowDirectionalMask = targets.Value().directional;
//   lighting.virtualShadowLocalMask = targets.Value().local;
namespace rocks::render {

// 방향광 마스크의 형식이다. 값은 조명이 곱할 그림자다(1이면 막히지 않았다).
inline constexpr graphics::PixelFormat VirtualShadowDirectionalMaskFormat =
    graphics::PixelFormat::R16Float;
// 지역 광원 마스크의 형식이다. 화소마다 광원 열여섯의 값을 4 bit씩 담는다
// (Renderer/VirtualShadowMaskBits.h).
inline constexpr graphics::PixelFormat VirtualShadowLocalMaskFormat =
    graphics::PixelFormat::RGBA16Uint;

// 열린 CS와 그 공유 상수의 자리다. 이 장치에 없으면 IsOpen이 거짓이다.
struct VirtualShadowMaskShaders {
    PostShaderPass directional;
    SharedConstantSlotMap directionalSlots;
    PostShaderPass local;
    SharedConstantSlotMap localSlots;

    bool IsOpen() const noexcept {
        return directional.map != nullptr && local.map != nullptr;
    }
};

// 마스크의 층 하나를 쓰는 방향광이다.
struct VirtualShadowMaskLight {
    // 이 화면의 광원 데이터에서 센 번호다.
    uint32 light = 0;
    // 광원 데이터의 각반지름(sin)에 곱하는 배율이다(RenderLightDesc::shadowSourceAngleFactor).
    float sourceAngleScale = 1.0f;

    bool operator==(const VirtualShadowMaskLight&) const noexcept = default;
};

// 화면 하나의 입력이다(같은 그래프의 자원). 방향광과 지역 광원 가운데 하나는 있어야 한다.
struct VirtualShadowMaskInputs {
    VirtualShadowReads reads;
    // View가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    // 이 화면의 광원 데이터다. 가상 그림자를 쓰는 광원의 칸에는 ForwardLightVirtualShadowValue가
    // 들어 있다.
    GraphBufferView lightData;
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    // 투과하는 표면의 불투명도가 있는 배열이다. 그런 표면이 없는 화면은 null이다.
    GraphTexture gbufferD;
    // 시스템 텍스처 BlueNoise2D다.
    GraphTexture blueNoise;
    IntVec2 renderSize{0, 0};
    // 마스크를 만들 방향광이다. 배열의 자리가 층 번호다. 비어 있으면 방향광의 마스크를 만들지
    // 않는다.
    Span<const VirtualShadowMaskLight> directionalLights;
    // 광선과 표본의 수는 1 이상이고 VirtualShadowSettings.h의 한도 안이다.
    VirtualShadowRayCounts directional;
    // 이 화면의 light grid다. null이면 지역 광원의 마스크를 만들지 않는다.
    GraphBufferView lightGrid;
    VirtualShadowRayCounts local;
    // 화면의 깊이를 따라가 건너뛰는 거리를 화면의 세로 반폭으로 나눈 것이다. 0이면 건너뛰지 않는다.
    float screenRayLength = 0.015f;
    // 잡음을 시간으로 옮기는 수다. 시간 누적이 없는 화면은 0으로 두어 무늬가 떨리지 않게 한다.
    uint32 noiseFrame = 0;
};

// 화면 하나의 결과다.
struct VirtualShadowMaskTargets {
    // 방향광의 마스크다. 크기는 renderSize이고(화면 사각형의 왼쪽 위가 0), 층은 directionalLights의
    // 차례다. 가상 그림자를 받지 않는 화소는 0이다. 방향광을 주지 않았으면 null이다.
    GraphTexture directional;
    // 지역 광원의 마스크다. 크기는 renderSize다. light grid를 주지 않았으면 null이다. 광원의
    // 자리는 Renderer/VirtualShadowMaskBits.h의 규칙으로 센다.
    GraphTexture local;
};

// targets에 null인 마스크를 폭이 1인 빈 텍스처로 채운다. 직접광 셰이더는 폭이 1이면 마스크가 없는
// 것으로 보고, 그 종류의 광원은 그림자 맵을 한 번 읽는다. 직접광 pass는 null을 받지 않는다. 오류:
// 그래프 자원 생성 실패(targets는 일부만 채워졌을 수 있다).
//
// 사용 예(가상 그림자를 쓰지 않는 화면):
//   VirtualShadowMaskTargets masks;
//   if (auto filled = FillEmptyVirtualShadowMasks(graph, masks); !filled) {
//       return filled;
//   }
ROCKS_RENDERER_API Result<void>
FillEmptyVirtualShadowMasks(RenderGraph& graph, VirtualShadowMaskTargets& targets) noexcept;

// 셰이더를 연다. 오류: 이 장치의 셰이더 집합에 없으면 NotFound, 장치가 받지 않으면
// Unsupported(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenVirtualShadowMask(Allocator& allocator, ShaderSet& shaders,
                                                      const SharedConstantSlotTable& slots,
                                                      VirtualShadowMaskShaders& out) noexcept;

// 방향광마다 CS 하나와, 지역 광원을 모두 다루는 CS 하나를 넣는다. 오류: 빈 입력이나 한도를 넘는 수,
// 열지 않은 셰이더면 InvalidArgument, 그 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<VirtualShadowMaskTargets>
AddVirtualShadowMaskPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const VirtualShadowMaskShaders& opened,
                           const VirtualShadowMaskInputs& inputs) noexcept;

} // namespace rocks::render
