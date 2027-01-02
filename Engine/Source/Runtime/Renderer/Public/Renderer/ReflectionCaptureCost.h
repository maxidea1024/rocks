#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/InstanceBatches.h>

// 장면을 cube의 여섯 면에 찍는 view(반사 캡처와 하늘빛 캡처)가 무엇으로 그리고 얼마나 드는지를
// 정하는 식이다(Docs/Design/Renderer 30.3절 "캡처가 쓰는 렌더 경로").
namespace rocks::render {

class RenderMeshTable;
struct RenderViewResult;

// 한 프레임의 캡처가 보통 메시로 그리는 삼각형이 이보다 많으면 알린다. 이만큼이면 빠른 GPU도 수백
// ms가 들고, 몇 배만 더 많으면 운영체제가 GPU가 멈춘 것으로 보고 장치를 되돌린다.
inline constexpr uint64 ReflectionCaptureTriangleLimit = 1'000'000'000;

// 캡처의 면을 그릴 경로다. 화면을 Polyte로 그리면 캡처도 Polyte로 그리도록 Deferred를 고른다.
// Forward+ view는 Polyte를 쓰지 않고, 수백만 삼각형일 수 있는 대체 메시를 그리기 때문이다.
//   packetViews: 이 프레임의 화면 view다. 비어 있으면 화면도 Polyte를 쓴다고 본다.
//   drawsPolyte: 장치와 설정이 이 장면의 Polyte를 그릴 수 있는가다(PolyteRowSource::IsActive).
ROCKS_RENDERER_API RenderPath ReflectionCaptureRenderPath(Span<const RenderViewResult> packetViews,
                                                          bool drawsPolyte) noexcept;

// 묶음들이 보통 메시로 그리는 삼각형 수다. 화면 밖이어서 GPU가 나중에 버릴 인스턴스도 센다. 지형과
// 입자 묶음은 세지 않는다. 렌더러는 base pass의 묶음만 넘기므로 그림자와 prepass가 같은 메시를 다시
// 그리는 몫은 경고의 수에 들지 않는다.
ROCKS_RENDERER_API uint64 CountBatchTriangles(Span<const InstanceBatch> batches,
                                              const RenderMeshTable& meshes) noexcept;

} // namespace rocks::render
