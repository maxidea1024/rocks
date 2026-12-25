#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <RenderGraph/RenderGraph.h>

// MSAA resolve·표본 펼치기의 그래프 쪽이다(Docs/Design/Renderer 31.4절 RS8a). 엔진 셰이더
// FullscreenTriangleVertex와 MsaaResolve.rsf·MsaaUnpack.rsf PS(퍼뮤테이션 MSAA_SAMPLE_COUNT 2·4)로
// 그린다. 식은 CPU 참조 Renderer/MsaaResolve.h와 같다.
//
// - AddMsaaResolvePasses: 깊이(·velocity) resolve pass(깊이 최댓값 표본 — SV_Depth, 같은 표본의
//   velocity)와 색 resolve pass(휘도 가중)를 넣는다. 원본이 빈 갈래는 넣지 않는다.
// - AddMsaaUnpackPass: MSAA 텍스처의 표본 i를 폭 N배 1표본 텍스처의 (x·N + i, y)로 옮긴다(진단·
//   시험 — D3D12·Vulkan은 MSAA 텍스처를 버퍼로 바로 복사할 수 없다).
//
// 사용 예(엔진 집합을 열 때 한 번, MSAA view마다):
//   render::MsaaResolveShaders shaders;
//   render::OpenMsaaResolve(engineSet, shaders);
//   render::MsaaResolveInputs inputs;
//   inputs.sampleCount = 4;
//   inputs.depthSource = depthMsaa;          // MSAA 깊이(DepthStencil, 4표본)
//   inputs.depthTarget = depth;              // 1표본 깊이(DepthStencil)
//   inputs.depthFormat = sceneDepthFormat;
//   render::AddMsaaResolvePasses(graph, cache, engineSet, shaders, inputs);
namespace rocks::render {

// 열린 MSAA resolve·펼치기 PS 항목이다(퍼뮤테이션 번호 — MsaaSampleCountPermutation — 순).
struct MsaaResolveShaders {
    uint32 colorPixel[MsaaShaderSampleCountCount] = {NoShaderSetEntry, NoShaderSetEntry};
    uint32 depthPixel[MsaaShaderSampleCountCount] = {NoShaderSetEntry, NoShaderSetEntry};
    uint32 depthVelocityPixel[MsaaShaderSampleCountCount] = {NoShaderSetEntry, NoShaderSetEntry};
    uint32 unpackColorPixel[MsaaShaderSampleCountCount] = {NoShaderSetEntry, NoShaderSetEntry};
    uint32 unpackDepthPixel[MsaaShaderSampleCountCount] = {NoShaderSetEntry, NoShaderSetEntry};
    // 1표본 깊이 → R32Float 색 복사 PS(엔진 CopyDepthToColorPixel — 물 없는 장면 깊이, Renderer
    // 32.13절 RS9d3a)다.
    uint32 copyDepthToColorPixel = NoShaderSetEntry;
    // 1표본 깊이 → 깊이 PS(엔진 CopyDepthPixel — 37.5r절 앞층의 깊이)다.
    uint32 copyDepthPixel = NoShaderSetEntry;
};

// resolve 입력이다(같은 그래프의 자원). 대상은 이 pass가 처음부터 쓴다(load Clear — 사각형 밖은
// clear 값: 색·깊이·스텐실 0, velocity (RendererVelocityNotWrittenMarker, 0)).
struct MsaaResolveInputs {
    // 원본 표본 수다(2·4).
    uint32 sampleCount = 0;
    // resolve할 사각형(픽셀)이다. 원본·대상은 같은 크기다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // 색 갈래(원본이 null이면 없음): MSAA 색 → 1표본 색(colorFormat RenderTarget)이다.
    GraphTexture colorSource{};
    GraphTexture colorTarget{};
    graphics::PixelFormat colorFormat = graphics::PixelFormat::RGBA16Float;
    // 색 대상의 clear 값(사각형 밖)이다. 렌더러는 장면 색 clear(RendererSceneColorClear)를 준다.
    graphics::ClearColor colorClear{};
    // 깊이 갈래(원본이 null이면 없음): MSAA 깊이 → 1표본 깊이(depthFormat DepthStencil)다.
    GraphTexture depthSource{};
    GraphTexture depthTarget{};
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
    // velocity(깊이 갈래가 있을 때만, 원본이 null이면 없음): 깊이와 같은 표본의 velocity →
    // 1표본 velocity(velocityFormat RenderTarget)다.
    GraphTexture velocitySource{};
    GraphTexture velocityTarget{};
    graphics::PixelFormat velocityFormat = graphics::PixelFormat::RG16Float;
};

// 표본 펼치기 입력이다.
struct MsaaUnpackInputs {
    GraphTexture source;
    // 원본 표본 수(2·4)와 크기다.
    uint32 sampleCount = 0;
    IntVec2 size;
    // 깊이 원본인가다(대상 R32Float (d, 0, 0, 1)). 아니면 색이고 대상 형식은 targetFormat이다.
    bool depth = false;
    graphics::PixelFormat targetFormat = graphics::PixelFormat::RGBA16Float;
};

// 엔진 집합에서 1표본 깊이를 옮기는 PS 둘(copyDepthToColorPixel·copyDepthPixel)과, 그것에 더해 MSAA
// resolve·펼치기 PS를 연다. 실패: 항목이 없음(엔진 셰이더 쿠킹이 오래됨)
// NotFound, 집합이 Ready가 아님 NotReady — Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenDepthCopies(ShaderSet& shaders,
                                                MsaaResolveShaders& out) noexcept;
ROCKS_RENDERER_API Result<void> OpenMsaaResolve(ShaderSet& shaders,
                                                MsaaResolveShaders& out) noexcept;

// 깊이(·velocity) resolve pass와 색 resolve pass를 넣는다(있는 갈래만). 실패: 표본 수가 2·4가
// 아님·velocity만 있음·대상 없음·깊이 형식 Unknown·열지 않은 집합 InvalidArgument, 그래프
// arena·파이프라인 오류(그래프 오류로도 남는다).
ROCKS_RENDERER_API Result<void> AddMsaaResolvePasses(RenderGraph& graph, PipelineCache& cache,
                                                     ShaderSet& shaders,
                                                     const MsaaResolveShaders& opened,
                                                     const MsaaResolveInputs& inputs) noexcept;

// 표본 펼치기 pass를 넣고 대상((size.x·N) × size.y 1표본 텍스처)을 돌려준다. 실패: 표본 수가
// 2·4가 아님·0 크기·열지 않은 집합 InvalidArgument, 그래프 자원·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture> AddMsaaUnpackPass(RenderGraph& graph, PipelineCache& cache,
                                                          ShaderSet& shaders,
                                                          const MsaaResolveShaders& opened,
                                                          const MsaaUnpackInputs& inputs) noexcept;

// 1표본 깊이(깊이·스텐실 형식 — CopyTexture가 받지 않는 2-plane 포함)를 같은 크기 R32Float 색
// ((d, 0, 0, 1))으로 옮기는 pass를 넣고 대상을 돌려준다(Renderer 32.13절 RS9d3a — UE
// AddCopySceneWithoutWaterPass의 깊이 갈래). 실패: 0 크기·원본 없음·열지 않은 집합 InvalidArgument,
// 그래프 자원·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddDepthToColorCopyPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const MsaaResolveShaders& opened, GraphTexture source, IntVec2 size,
                        const char* name) noexcept;

// 1표본 깊이를 같은 크기의 깊이(format DepthStencil)로 옮기는 pass를 넣고 대상을 돌려준다. 스텐실은
// 0이다. usage에는 DepthStencil이 있어야 한다. 실패: 위와 같다.
ROCKS_RENDERER_API Result<GraphTexture>
AddDepthCopyPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                 const MsaaResolveShaders& opened, GraphTexture source,
                 const graphics::TextureDesc& desc, const char* name) noexcept;

} // namespace rocks::render
