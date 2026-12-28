#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/RenderView.h>

// 구운 조명에 화면 AO를 곱하는 pass다(Docs/Design/Renderer 30.6.8절 RS7e3 — UE
// DiffuseIndirectComposite의 AmbientOcclusionStaticFraction). 라이트맵은 base pass에서 이미 장면
// 색에 들어갔으므로, Deferred view는 AO를 만든 뒤 직접광을 더하기 전에 전체 화면으로 한 번 곱한다.
// 자체 발광도 함께 어두워진다(UE와 같다). Forward+는 라이트맵에 AO를 이미 곱해 이 pass가 없다.
//
// 사용 예:
//   render::StaticAmbientOcclusionShaders shaders;
//   render::OpenStaticAmbientOcclusion(allocator, engineSet, slots, shaders);
//   if (render::StaticAmbientOcclusionNeeded(view, bakedLighting, hasScreenAo, resolution)) {
//       render::AddStaticAmbientOcclusionPass(
//           graph, cache, engineSet, shaders,
//           {sceneColor, gbufferB, screenAo, view.viewRectMin, view.renderSize,
//            view.post.ambientOcclusionStaticFraction});
//   }
namespace rocks::render {

// 열린 pass 셰이더다.
struct StaticAmbientOcclusionShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader pixel;

    bool IsOpen() const noexcept {
        return pixel.IsOpen();
    }
};

// view 하나의 입력이다. 장면 색에 곱해 쓰고 나머지는 읽는다.
struct StaticAmbientOcclusionInputs {
    GraphTexture sceneColor;
    GraphTexture gbufferB;
    // 조명 pass가 읽는 것과 같은 화면 AO(r)다. 크기가 장면 색과 같아야 한다.
    GraphTexture screenAmbientOcclusion;
    IntVec2 viewRectMin;
    IntVec2 viewRectSize;
    float fraction = 1.0f;
};

// 이 view에 pass가 필요한가다. bakedLighting은 View ViewFlagBakedLighting, screenOcclusion은 화면
// AO 텍스처가 만들어졌는가다. 비율이 0이거나, 조명을 그리지 않는 보기 모드이거나, 라이트맵 확산을
// 대신하는 동적 GI가 켜졌거나, Deferred가 아니면 필요 없다.
ROCKS_RENDERER_API bool
StaticAmbientOcclusionNeeded(const RenderView& view, bool bakedLighting, bool screenOcclusion,
                             const IndirectLightingResolution& resolution) noexcept;

// 엔진 집합에서 셰이더를 연다. 실패: StaticAmbientOcclusionPixel이 없음(Deferred를 쿠킹하지 않음)
// NotFound — 로그 없음, 그 밖은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenStaticAmbientOcclusion(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots,
                           StaticAmbientOcclusionShaders& out) noexcept;

// pass를 넣는다. 실패: 열지 않은 셰이더·빈 텍스처 InvalidArgument, 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddStaticAmbientOcclusionPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const StaticAmbientOcclusionShaders& opened,
                              const StaticAmbientOcclusionInputs& inputs) noexcept;

} // namespace rocks::render
