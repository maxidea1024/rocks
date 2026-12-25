#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaSettings.h>
#include <ShaderCore/ShaderParameterTypes.h>

// Radia 카드 배치 시각화 pass다(Docs/Design/Renderer 37.5f절 4.3 — UE
// r.Lumen.Visualize.CardPlacement). 카드마다 상자의 모서리와 반투명한 앞면을 장면 색에 그린다. 렌더
// lane에서만 부른다.
//
// 사용 예(반투명을 다 합성한 뒤, 후처리 앞):
//   (void)SelectRadiaPlacementCards(radiaScene, settings.placement, cameraLocation, cards);
//   RadiaCardPlacementInputs inputs;
//   inputs.radiaCards = binding.cards;
//   inputs.cards = cards.View();
//   ... // 행렬·장면 색·깊이
//   AddRadiaCardPlacementPass(graph, cache, shaders, opened, inputs);
namespace rocks::render {

class RadiaScene;

// 열린 VS·PS다(자원 지도는 PS의 것과 같다). 엔진 집합에 없으면 IsOpen이 거짓이다.
struct RadiaCardPlacementShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    PostShaderPass pixel;

    bool IsOpen() const noexcept {
        return pixel.map != nullptr;
    }
};

struct RadiaCardPlacementInputs {
    // 장면의 카드 표와, 그릴 카드 번호다.
    GraphBufferView radiaCards;
    Span<const uint32> cards;
    // 장면을 그린 행렬(translated world → clip, jitter 포함)과 translated world의 원점이다.
    shader::ShaderFloat4x4 translatedWorldToClip{};
    Vec3d translatedOrigin;
    // RGB만 섞는 장면 색(1표본)과, 읽기만 하는 장면 깊이다.
    GraphTexture sceneColor;
    GraphTexture sceneDepth;
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
};

// 엔진 집합에서 VS·PS를 연다. 집합에 없으면 NotFound(호출자가 알린다)다.
ROCKS_RENDERER_API Result<void> OpenRadiaCardPlacement(Allocator& allocator, ShaderSet& shaders,
                                                       RadiaCardPlacementShaders& out) noexcept;

// 설정의 거리·번호·방향에 맞는 카드 번호를 out에 쓴다(오름차순이 아니다). 거리는 인스턴스의
// 경계까지다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> SelectRadiaPlacementCards(const RadiaScene& scene,
                                                          const RadiaPlacementSettings& settings,
                                                          const Vec3d& cameraLocation,
                                                          Array<uint32>& out) noexcept;

// 카드가 없으면 아무것도 넣지 않는다. 오류: 열리지 않음·null 자원 InvalidArgument,
// 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddRadiaCardPlacementPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const RadiaCardPlacementShaders& opened,
                          const RadiaCardPlacementInputs& inputs) noexcept;

} // namespace rocks::render
