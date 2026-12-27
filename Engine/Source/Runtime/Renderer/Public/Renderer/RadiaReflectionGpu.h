#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaLightingGpu.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RadiaReflectionLayout.h>

// 매끈한 표면의 반사를 픽셀마다 추적하고 잡음을 지우는 pass들이다(Docs/Design/Renderer 37.5o절 5·6,
// UE LumenReflections). GBuffer가 있는 view만이다. 렌더 lane에서만 부른다.
//
// 사용 예(화면 probe의 pass를 넣은 뒤, 조명 pass 앞):
//   RadiaReflectionInputs inputs;
//   inputs.trace = &probeInputs;              // AddRadiaProbePasses에 넘긴 것
//   inputs.bufferSize = view.bufferSize;
//   ... // 지난 프레임의 반사
//   auto reflections = AddRadiaReflectionPasses(frame, reflectionShaders, lightingShaders, inputs);
//   lighting.screenSpaceReflections = reflections.Value().layer;
namespace rocks::render {

struct SceneGpuFrame;

// 열린 CS들이다. 엔진 집합에 없으면 IsOpen이 거짓이다.
struct RadiaReflectionShaders {
    RadiaProbeShaderPass tiles;
    RadiaProbeShaderPass rays;
    RadiaProbeShaderPass screenTrace;
    RadiaProbeShaderPass compact;
    RadiaProbeShaderPass fieldTrace;
    // 하드웨어 광선 추적이다(RadiaProbeShaders::rayTrace와 같다).
    RadiaRayTracePasses rayTrace;
    RadiaProbeShaderPass resolve;
    RadiaProbeShaderPass temporal;
    RadiaProbeShaderPass spatial;
    // 화면 probe가 없는 view의 선형 깊이다(RayScene 9.2.4절).
    RadiaProbeShaderPass sceneDepth;

    bool IsOpen() const noexcept {
        return sceneDepth.shader.map != nullptr;
    }
};

// 앞층의 법선 대상의 형식이다. 거울 같은 표면이 많아 GBuffer A보다 곱다.
inline constexpr graphics::PixelFormat RadiaFrontLayerNormalFormat =
    graphics::PixelFormat::RGBA16Unorm;

// 불투명한 장면 대신 반사를 받는 표면이다(37.5r절의 앞층). 장면 버퍼와 같은 크기이고 GBuffer와 같은
// 꼴이다. gbufferB의 셰이딩 모델이 0인 픽셀에는 표면이 없다.
struct RadiaReflectionSurface {
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;

    bool IsNull() const noexcept {
        return depth.IsNull();
    }
};

struct RadiaReflectionInputs {
    // 화면의 표면과 거리장, surface cache, 지난 장면이다. gbufferA와 gbufferB가 있어야 하고, clear
    // coat 픽셀이 있으면 gbufferD도 있어야 한다. 하드웨어 광선을 쏘면 거리장은 없어도 된다. pass를
    // 넣는 동안만 읽는다.
    const RadiaProbeInputs* trace = nullptr;
    // 장면 버퍼의 크기다. 반사 층이 이 크기다.
    IntVec2 bufferSize{0, 0};
    // null이 아니면 이 표면의 반사를, 거칠기와 상관없이 모두 추적한다. 광선이 지나는 장면은
    // 그대로다. 표면의 움직임은 보지 않고 카메라의 움직임만 본다.
    RadiaReflectionSurface surface;
    // 지난 프레임의 accumulated와 frames, 그것을 받은 표면의 선형 깊이다. 셋은 같은 프레임의
    // 것이어야 한다. null이면 이력이 없다. previousScale은 지난 빛을 이번 노출로 바꾸는 배율이다.
    GraphTexture previousReflection;
    GraphTexture previousFrames;
    GraphTexture previousDepth;
    float previousScale = 1.0f;
};

// 결과다. 그것을 만든 그래프에서만 쓴다.
struct RadiaReflectionTargets {
    RadiaReflectionLayout layout;
    // 조명 pass가 screenSpaceReflections로 읽는 층이다. rgb는 노출을 곱한 빛 × 옅어짐, a는
    // 옅어짐이다. view 사각형 밖은 쓰지 않는다.
    GraphTexture layer;
    // 다음 프레임이 읽는, 누적한 빛(잡음을 지우는 공간)과 밝기의 제곱, 센 프레임 수다.
    GraphTexture accumulated;
    GraphTexture frames;
    // 시험이 읽는, 광선마다의 쏜 픽셀의 깊이(0은 쏘지 않음)와 맞은 거리다.
    GraphTexture rayDepth;
    GraphTexture hits;
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRadiaReflections(Allocator& allocator, ShaderSet& shaders,
                                                     const SharedConstantSlotTable& slots,
                                                     RadiaReflectionShaders& out) noexcept;

// 타일 고르기, 추적, 잡음 지우기의 pass를 넣는다. 오류: 입력이 비었거나 열지 않은 셰이더면
// InvalidArgument, 그 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<RadiaReflectionTargets>
AddRadiaReflectionPasses(const SceneGpuFrame& frame, const RadiaReflectionShaders& shaders,
                         const RadiaLightingShaders& lighting,
                         const RadiaReflectionInputs& inputs) noexcept;

// 다음 프레임의 반사가 previousDepth로 읽는 선형 깊이(cm, 하늘은 0, R32Float)를 view 사각형 크기로
// 쓴다. inputs는 sceneDepth와 renderSize, bindings만 본다. 확산 간접광을 Radia가 구하는 view는
// RadiaProbeTargets::sceneDepth를 쓴다. 오류: 열지 않은 셰이더면 InvalidArgument, 그 밖에는
// 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<GraphTexture>
AddRadiaSceneDepthPass(const SceneGpuFrame& frame, const RadiaReflectionShaders& shaders,
                       const RadiaProbeInputs& inputs) noexcept;

} // namespace rocks::render
