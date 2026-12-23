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

// custom stencil을 머티리얼이 읽는 자원으로 바꾼다(Docs/Design/Renderer 51.9.5절 PP6b). 대부분의
// 장치는 깊이 텍스처의 스텐실 plane view를 그대로 읽는다. texture view가 없는 GLES 장치는 한
// 그리기에서 깊이와 스텐실을 같이 읽지 못해 엔진 셰이더 CustomStencilCopyPixel로 RG8Uint에
// 옮긴다(값은 두 채널 — 읽는 쪽은 어디서나 G 채널이다).
//
// 사용 예(RendererGpu):
//   auto view = render::CreateCustomStencilView(graph, customDepth);
//   if (!device.Caps().features.textureViewRanges) {
//       view = render::AddCustomStencilCopyPass(graph, cache, engineSet, copy, view.Value(), size);
//   }
namespace rocks::render {

// 열린 복사 셰이더다(texture view가 없는 장치만 쓴다).
struct CustomStencilCopyShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader pixel;
};

// 엔진 집합에서 복사 셰이더를 연다. 실패: CustomStencilCopyPixel·FullscreenTriangleVertex가
// 없음(엔진 셰이더 쿠킹이 오래됨) NotFound(로그 없음 — 쓰는 장치만 알린다), 지도를 만들 수 없음
// 그 오류(Log Error)다.
ROCKS_RENDERER_API Result<void> OpenCustomStencilCopy(Allocator& allocator, ShaderSet& shaders,
                                                      const SharedConstantSlotTable& slots,
                                                      CustomStencilCopyShaders& out) noexcept;

// custom depth 텍스처의 스텐실 plane 읽기 view다. 실패: 그래프 오류.
ROCKS_RENDERER_API Result<GraphTextureView>
CreateCustomStencilView(RenderGraph& graph, GraphTexture customDepth) noexcept;

// 스텐실 plane을 옮기는 pass를 넣고 사본의 읽기 view를 돌려준다. bufferSize는 대상 크기다. 실패:
// 셰이더가 열리지 않음 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTextureView>
AddCustomStencilCopyPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const CustomStencilCopyShaders& opened, GraphTextureView stencil,
                         IntVec2 bufferSize) noexcept;

// custom depth가 없는 자리의 스텐실(1×1, 값 0)이다. 실패: 그래프 자원·업로드 오류.
ROCKS_RENDERER_API Result<GraphTextureView> CreateEmptyCustomStencil(RenderGraph& graph) noexcept;

} // namespace rocks::render
