#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>

// 볼륨 구름 엔진 PS 셋(1/2 깊이·재구성·합성)이다(Docs/Design/Renderer 44.5b절 VC2·44.5c절 VC3 — UE
// DownsampleDepthPixelShader CBMINMAX, ReconstructVolumetricRenderTargetPS,
// ComposeVolumetricRTOverScenePS UpsamplingMode 4). 머티리얼 추적 PS는
// RendererGpu(RendererVolumetricCloud.cpp)가 그린다.
//
// 사용 예(렌더러 — view마다, bindings에 View·VolumetricCloud가 묶였다):
//   auto depth = AddVolumetricCloudDepthDownsamplePass(graph, cache, engineSet, opened, inputs);
//   // … 추적 pass가 depth를 읽고 color·cloudDepth를 쓴다 …
//   AddVolumetricCloudComposePass(graph, cache, engineSet, opened, inputs, color, cloudDepth);
namespace rocks::render {

// 추적 결과 형식이다: (휘도, 투과율) RGBA16Float, (앞 깊이 km, 추적 깊이 km) RG16Float, 1/2 깊이
// R32Float(UE 형식 — 형식 넷 렌더 타깃).
inline constexpr graphics::PixelFormat VolumetricCloudColorFormat =
    graphics::PixelFormat::RGBA16Float;
inline constexpr graphics::PixelFormat VolumetricCloudDepthFormat =
    graphics::PixelFormat::RG16Float;
inline constexpr graphics::PixelFormat VolumetricCloudHalfDepthFormat =
    graphics::PixelFormat::R32Float;

// 열린 구름 엔진 셰이더다.
struct VolumetricCloudShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader depthDownsample;
    FullscreenPixelShader compose;
    FullscreenPixelShader reconstruct;

    bool IsOpen() const noexcept {
        return compose.IsOpen() && depthDownsample.IsOpen() && reconstruct.IsOpen();
    }
};

// 추적 결과의 짝 샘플러다(bilinear, clamp — UE 합성의 bilinear 표본).
ROCKS_RENDERER_API graphics::SamplerDesc VolumetricCloudSampler() noexcept;

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct VolumetricCloudPassInputs {
    // 1표본 장면 깊이(reversed-Z)와 장면 색(합성 대상)이다.
    GraphTexture sceneDepth;
    GraphTexture sceneColor;
    // 장면 view 사각형, 1/2 크기(1/2 깊이·재구성·합성 원본 — view의 1/2 올림)와 추적 텍스처
    // 크기(Mode 0은 1/2 크기의 1/2 올림, Mode 1은 1/2 크기)다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    IntVec2 halfSize;
    IntVec2 traceSize;
    // View·VolumetricCloud 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
};

// 머티리얼 추적 pass 입력이다: 추적 크기, 1/2 깊이, 먼 하늘빛 LUT(대기가 없으면 1×1 검정), sky
// light 조도 SH(7×1), 파란 잡음 시스템 텍스처(RenderBase 11.6절 — jitter)다.
struct VolumetricCloudTraceInputs {
    IntVec2 traceSize;
    GraphTexture halfDepth;
    GraphTexture distantSkyLightLut;
    GraphTexture skyIrradiance;
    GraphTexture blueNoise;
};

// 재구성 pass 입력이다(44.5c절 VC3): 이번 추적 결과 둘, 직전 재구성 결과 둘(history가 없으면 null —
// 상수 history 칸이 0이라 읽지 않는다), 1/2 깊이다.
struct VolumetricCloudReconstructSources {
    GraphTexture traceColor;
    GraphTexture traceDepth;
    GraphTexture historyColor;
    GraphTexture historyDepth;
    GraphTexture halfDepth;
};

// 추적 결과다((휘도, 투과율)·(앞 깊이, 추적 깊이)). 그리지 못했으면 비어 있다.
struct VolumetricCloudTraceTargets {
    GraphTexture color;
    GraphTexture depth;
};

// 엔진 집합에서 구름 셰이더를 연다. 실패: 타입이 없음(옛 쿠킹 — NotFound, Log 없음 — 쓰려는 view가
// Error 한 번), 지도를 만들 수 없음(Log Error).
ROCKS_RENDERER_API Result<void> OpenVolumetricCloud(Allocator& allocator, ShaderSet& shaders,
                                                    const SharedConstantSlotTable& slots,
                                                    VolumetricCloudShaders& out) noexcept;

// 1/2 깊이 pass를 넣고 R32Float 텍스처(1/2 크기)를 돌려준다.
ROCKS_RENDERER_API Result<GraphTexture>
AddVolumetricCloudDepthDownsamplePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const VolumetricCloudShaders& opened,
                                      const VolumetricCloudPassInputs& inputs) noexcept;

// 재구성 pass를 넣고 (휘도, 투과율)·(앞 깊이, 깊이 버퍼 거리) 텍스처(1/2 크기)를 돌려준다(44.5c절 —
// Mode 0).
ROCKS_RENDERER_API Result<VolumetricCloudTraceTargets>
AddVolumetricCloudReconstructPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const VolumetricCloudShaders& opened,
                                  const VolumetricCloudPassInputs& inputs,
                                  const VolumetricCloudReconstructSources& sources) noexcept;

// 합성 pass를 넣는다: 장면 색 = 장면 색 × 투과율 + 휘도(One·SrcAlpha, rgb만). 원본은 1/2 크기다.
ROCKS_RENDERER_API Result<void>
AddVolumetricCloudComposePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const VolumetricCloudShaders& opened,
                              const VolumetricCloudPassInputs& inputs, GraphTexture cloudColor,
                              GraphTexture cloudDepth) noexcept;

} // namespace rocks::render
