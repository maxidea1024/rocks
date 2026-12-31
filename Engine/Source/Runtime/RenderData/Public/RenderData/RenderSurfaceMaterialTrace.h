#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

// 광선이 맞은 메시 표면에서 머티리얼의 물리 재질 출력을 읽어 달라는 요청과 그 결과다
// (Docs/Design/MaterialSystem 21.6절 — UE RenderTrace). 호스트가 프레임
// packet(RendererFramePacket::surfaceMaterialTraces)에 싣고, 렌더러가 draws를 광선 방향의 1 × 1
// 픽셀 view로 그려 가장 가까운 표면의 답을 readback한다. 요청 하나에 ReadbackReady 통지가 꼭 하나
// 오고, 통지의 value(tag)가 요청 번호와 오류를 담는다.
//
// 사용 예(게임 lane):
//   const RenderSurfaceTraceDraw draws[] = {{instance, 0}, {instance, 1}};
//   RenderSurfaceMaterialTraceRequest wanted{++nextRequest, start, direction, 500.0, draws};
//   wanted.time = view.time;
//   packet.surfaceMaterialTraces = Span<const RenderSurfaceMaterialTraceRequest>(&wanted, 1);
//   ...
//   SurfaceMaterialTraceTag tag;
//   if (notice.kind == RenderNoticeKind::ReadbackReady &&
//       DecodeSurfaceMaterialTraceTag(notice.value, tag)) {
//       auto blob = lane.TakeReadback(notice.frame);
//       if (tag.error == ErrorCode::None && notice.error == ErrorCode::None && blob) {
//           auto answer = DecodeSurfaceMaterialTrace(blob.Value().View());
//           // answer.Value().hit이면 draws[answer.Value().draw]의 표면이다.
//       }
//   }
namespace rocks::render {

// 요청 하나가 그리는 섹션 수의 상한이다(그리기 번호가 16 bit다).
inline constexpr uint32 SurfaceMaterialTraceMaxDraws = 1u << 16;

// 그릴 섹션 하나다. 답의 그리기 번호는 요청의 draws 안 자리다.
struct RenderSurfaceTraceDraw {
    // 같은 packet의 장면에 있는 메시다. 지금 그리는 LOD의 메시를 쓴다(Polyte 메시는 대체 메시).
    RenderInstanceId instance;
    uint32 section = 0;
};

struct RenderSurfaceMaterialTraceRequest {
    // 부르는 쪽이 정하는 번호다(결과의 tag에 그대로 돌아온다). lane 하나에서 겹치지 않아야 한다.
    uint32 request = 0;
    // 광선의 시작점이다(월드 cm). 시작점 뒤 1 cm 안의 표면도 답이 될 수 있다.
    Vec3d start;
    // 광선의 방향이다(단위 벡터).
    Vec3d direction;
    // 답을 찾는 거리다(cm, 0보다 크다).
    double maxDistance = 0.0;
    // 1–SurfaceMaterialTraceMaxDraws개다. 하나라도 그릴 수 없으면 요청 전체가 실패한다.
    Span<const RenderSurfaceTraceDraw> draws;
    // 머티리얼이 읽는 장면의 시간이다(초 — ViewDesc와 같다). view가 없는 장면도 그리므로 요청이
    // 가져온다.
    float time = 0.0f;
    float realTime = 0.0f;
    float deltaTime = 0.0f;
    float realDeltaTime = 0.0f;
};

// 통지 tag의 내용이다.
struct SurfaceMaterialTraceTag {
    uint32 request = 0;
    // None이면 blob이 답이다. 아니면 그리지 못한 까닭이고 blob은 비어 있다. NotReady는 다시
    // 요청하면 될 수 있다(메시, 텍스처, 셰이더가 아직 없다). NotFound는 행이나 섹션이 없고,
    // Unsupported는 머티리얼에 이 출력이 없다는 뜻이다.
    ErrorCode error = ErrorCode::None;
};

struct SurfaceMaterialTraceAnswer {
    // 거짓이면 광선이 draws에 맞지 않았고 나머지는 0이다.
    bool hit = false;
    // 맞은 표면의 draws 안 자리다.
    uint32 draw = 0;
    // 가장 큰 물리 재질 출력의 번호 + 1이다. 모든 출력이 0 이하면 0이다.
    uint32 output = 0;
};

ROCKS_RENDERDATA_API uint64
EncodeSurfaceMaterialTraceTag(const SurfaceMaterialTraceTag& tag) noexcept;

// 이 요청의 tag가 아니면 거짓이고 out은 그대로다.
ROCKS_RENDERDATA_API bool DecodeSurfaceMaterialTraceTag(uint64 value,
                                                        SurfaceMaterialTraceTag& out) noexcept;

// 결과 픽셀(RGBA8 하나)을 푼다. R과 G는 그리기 번호의 하위와 상위 byte, B는 출력 번호 + 1, A는
// 맞았으면 255고 아니면 0이다.
//
// 오류: byte 수가 4가 아니거나, A가 0도 255도 아니거나, 출력 번호가 물리 재질 출력의
// 상한(MaterialSchema MaxPhysicalMaterialOutputs)을 넘거나, 맞지 않은 픽셀에 값이 있으면
// CorruptData다.
ROCKS_RENDERDATA_API Result<SurfaceMaterialTraceAnswer>
DecodeSurfaceMaterialTrace(Span<const uint8> pixel) noexcept;

} // namespace rocks::render
