#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>

// 반투명 pass scene 공급의 장면 색 복사다(Docs/Design/Renderer 28.7절 RS5f — UE
// AddCopySceneColorPass의 부호화 판). 안개·하늘 뒤, 첫 투명 pass 앞에서 view마다 한 번, 엔진 셰이더
// FullscreenTriangleVertex·SceneColorCopyPixel(MSAA view는 SceneColorCopyMsaaPixel — 표본별 resolve
// 뒤 부호화)이 장면 색을 RGBA8 복사본(장면 extent, view 사각형만)에 쓴다. 투명 pass의 머티리얼 공급
// 함수가 bilinear clamp로 읽는다.
//
// 사용 예(엔진 집합을 열 때 한 번, scene을 읽는 투명 머티리얼이 있는 view마다 한 번):
//   render::SceneColorCopyShaders shaders;
//   render::OpenSceneColorCopy(allocator, engineSet, slots, shaders);
//   render::SceneColorCopyInputs inputs{...};
//   auto copy = render::AddSceneColorCopyPass(graph, cache, engineSet, shaders, inputs);
namespace rocks::render {

// 복사본 형식이다(UE PF_B8G8R8A8 — 채널 순서만 다르다).
inline constexpr graphics::PixelFormat SceneColorCopyFormat = graphics::PixelFormat::RGBA8Unorm;

// 열린 장면 색 복사 셰이더다(1표본 PS와 MSAA 판).
struct SceneColorCopyShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    SampledFullscreenPixelShaders pixel;
};

// view 하나의 복사 입력이다(같은 그래프의 자원).
struct SceneColorCopyInputs {
    // 안개·하늘까지 그린 장면 색(RGBA16Float, sampleCount 표본)이다.
    GraphTexture sceneColor;
    // 장면 색의 표본 수(1·2·4)다.
    uint32 sampleCount = 1;
    // 장면 extent(복사본 크기)와 view 사각형(픽셀)이다.
    IntVec2 bufferSize;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
};

// 엔진 집합에서 복사 셰이더를 연다(MSAA 판은 형식이 쓰지 않으면 비워 둔다 —
// OpenSampledFullscreenPixelShaders). 실패: SceneColorCopyPixel·FullscreenTriangleVertex가
// 없음(엔진 셰이더 쿠킹이 오래됨) NotFound, 지도를 만들 수 없음 — 모두 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSceneColorCopy(Allocator& allocator, ShaderSet& shaders,
                                                   const SharedConstantSlotTable& slots,
                                                   SceneColorCopyShaders& out) noexcept;

// 복사 pass를 넣고 복사본(SceneColorCopyFormat, bufferSize)을 돌려준다. 실패: 셰이더가 열리지
// 않음(호출 계약 위반) InvalidArgument, 그 표본 수의 셰이더가 없음 Unsupported — 둘 다 Log Error,
// 그래프 arena·자원·파이프라인 오류(그래프 오류로도 남는다).
ROCKS_RENDERER_API Result<GraphTexture>
AddSceneColorCopyPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                      const SceneColorCopyShaders& opened,
                      const SceneColorCopyInputs& inputs) noexcept;

// 투명 pass가 복사본을 읽는 짝 샘플러다(bilinear clamp — UE SceneColorCopySampler).
ROCKS_RENDERER_API graphics::SamplerDesc SceneColorCopySampler() noexcept;

// 복사가 없는 자리의 1×1 검정(RGBA8 0 — UE SystemTextures.Black)이다. 굴절 누적 pass(SceneColor
// 0)가 묶는다. 실패: 그래프 자원·업로드 오류.
ROCKS_RENDERER_API Result<GraphTexture>
CreateSceneColorCopyBlackTexture(RenderGraph& graph) noexcept;

} // namespace rocks::render
