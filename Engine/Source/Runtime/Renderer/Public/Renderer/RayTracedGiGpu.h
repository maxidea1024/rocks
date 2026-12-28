#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RayTracedGiSettings.h>

// 광선 추적 GI의 pass들이다(Docs/Design/RayScene 9.3절, UE LumenReSTIRGather). 픽셀마다 광선을
// 쏘고, 맞은 자리의 빛을 지난 프레임, 이웃 픽셀과 나눠 써서 Radia 화면 probe와 같은 확산 간접광
// 텍스처를 만든다. 렌더 lane에서만 부른다.
//
// 사용 예(장면 깊이와 HZB를 만든 뒤):
//   RayTracedGiInputs inputs;
//   inputs.trace = &trace;   // RadiaProbeInputs — rayScene, hitLighting, FillEmptyRadiaScene
//   inputs.settings = renderer.RayTracedGi();
//   inputs.bounces = RayTracedGiBouncesOf(inputs.settings, view.post.rayTracedGiMaxBounces);
//   auto lit = AddRayTracedGiPasses(frame, shaders, probeShaders, inputs);
//   // lit.Value().surface.irradiance를 조명 pass에 넘긴다
namespace rocks::render {

struct SceneGpuFrame;

// 열린 CS들이다. 엔진 집합에 없거나 장치가 받지 않으면 IsOpen이 거짓이다.
struct RayTracedGiShaders {
    RadiaProbeShaderPass rays;
    RadiaProbeShaderPass temporal;
    RadiaProbeShaderPass spatial;
    RadiaProbeShaderPass integrate;
    RadiaProbeShaderPass filter;

    bool IsOpen() const noexcept {
        return rays.shader.map != nullptr && temporal.shader.map != nullptr &&
               spatial.shader.map != nullptr && integrate.shader.map != nullptr &&
               filter.shader.map != nullptr;
    }
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct RayTracedGiInputs {
    // 화면의 텍스처와 설정, 광선 추적 장면, 히트의 조명이다. scene, surface, lighting은 카드가 없는
    // 장면이어도 된다. 거리장은 읽지 않는다. previous에서는 gather와 sceneDepth만 읽는다.
    const RadiaProbeInputs* trace = nullptr;
    RayTracedGiSettings settings;
    // RayTracedGiBouncesOf의 결과다.
    uint32 bounces = 1;
    // 지난 프레임의 표본(RayTracedGiTargets::samples·radiance)과, 그 빛을 이번 노출로 바꾸는
    // 배율, 그 표본을 만든 프레임의 번호다. 없으면 null이다.
    GraphTexture previousSamples;
    GraphTexture previousRadiance;
    float previousScale = 1.0f;
    uint64 previousFrameNumber = 0;
};

// 표면 하나의 확산 간접광이다.
struct RayTracedGiSurface {
    // 다음 프레임에 넘기는, 마지막 섞기 전의 결과다(gather와 sceneDepth, occlusion,
    // roughReflection만 있다).
    RadiaProbeTargets targets;
    // 조명 pass가 읽는 결과다. 배치는 RadiaProbeTargets::gather와 같다.
    GraphTexture irradiance;
};

struct RayTracedGiTargets {
    RayTracedGiSurface surface;
    // 광선마다 다음 프레임에 넘기는 표본이다(RayTracing/RayTracedGiReservoir.rsh).
    GraphTexture samples;
    GraphTexture radiance;
    // 이웃과 겨룬 표본이다. 이 그래프에서 다른 closure가 읽는다.
    GraphTexture chosenSamples;
    GraphTexture chosenRadiance;
};

// 셰이더를 연다. 집합에 없거나 장치가 받지 않으면 out을 닫힌 채 두고 성공이다. 오류: 자원 map 오류.
ROCKS_RENDERER_API Result<void> OpenRayTracedGi(Allocator& allocator, ShaderSet& shaders,
                                                const SharedConstantSlotTable& slots,
                                                RayTracedGiShaders& out) noexcept;

// 이 크기의 view가 쏘는 광선을 장치의 버퍼에 담을 수 있는가다.
ROCKS_RENDERER_API bool RayTracedGiFits(const SceneGpuFrame& frame,
                                        const RayTracedGiSettings& settings,
                                        IntVec2 renderSize) noexcept;

// 광선과 표본, 조도, 짧은 거리 AO, 시간 누적의 pass를 넣는다. probes는 짧은 거리 AO와 시간 누적의
// 셰이더다. 오류: 입력이 비었거나 열지 않은 셰이더, 담지 못하는 크기면 InvalidArgument, 그 밖에는
// 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<RayTracedGiTargets>
AddRayTracedGiPasses(const SceneGpuFrame& frame, const RayTracedGiShaders& shaders,
                     const RadiaProbeShaders& probes, const RayTracedGiInputs& inputs) noexcept;

// 이미 구한 표본으로 다른 표면의 확산 간접광을 하나 더 구한다(LayeredSurface 14.2절). inputs는
// AddRayTracedGiPasses의 것에서 trace의 gbufferA, gbufferB, gbufferD와 previous.gather만 그 표면의
// 것으로 바꾼 것이고, first는 그 결과다. 오류는 위와 같다.
ROCKS_RENDERER_API Result<RayTracedGiSurface>
AddRayTracedGiSurfacePasses(const SceneGpuFrame& frame, const RayTracedGiShaders& shaders,
                            const RadiaProbeShaders& probes, const RayTracedGiInputs& inputs,
                            const RayTracedGiTargets& first) noexcept;

} // namespace rocks::render
