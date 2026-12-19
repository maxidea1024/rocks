#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

// sparse volume texture 스트리밍의 IO 경계와 요청이다(Docs/Design/Renderer 48.9절 1·2 — UE
// FStreamingManager의 bulk 읽기와 Request_GameThread). 렌더러는 AssetRuntime에 의존하지 않으므로
// root 밖 tile 바이트(streamable)를 추상 소스로 읽는다. 다리 층이 에셋 bulk(StreamedBulk)로, 시험과
// 도구는 메모리로 구현한다.
//
// 사용 예(다리 층 소스):
//   class BulkSource final : public render::RenderSparseVolumeTextureStreamSource {
//       Result<void> Read(render::RenderSparseVolumeTextureStreamRead& read,
//                         bool critical) noexcept override { ... 끝나면 read.complete(read, error)
//                         }
//       void Cancel(render::RenderSparseVolumeTextureStreamRead& read) noexcept override { ... }
//       void OnRendererReleased() noexcept override { ... lease를 놓는다 }
//   };
//   add.desc.streamSource = &source;   // 렌더러가 OnRendererReleased를 부를 때까지 산다
namespace rocks::render {

// 읽기 하나다. 렌더러가 만들고 complete가 불릴 때까지 산다(주소가 바뀌지 않는다).
struct RenderSparseVolumeTextureStreamRead {
    // 프레임 index와 그 프레임 streamable 바이트 안의 시작(0 = 첫 streaming tile)이다.
    uint32 frame = 0;
    uint64 offset = 0;
    // 읽어 넣을 곳이다(크기만큼 읽는다).
    Span<uint8> destination;
    // 완료 통지다(렌더러가 채운다). 소스는 Read가 성공한 읽기마다 아무 스레드에서 정확히 한 번
    // 부르고(Read가 반환하기 전이어도 된다), 그 뒤로 read를 건드리지 않는다(sourceState 정리는
    // 부르기 전에 한다). error는 None(destination 전부를 읽었다)·Cancelled·CorruptData(검증
    // 실패)·그 밖 IO 오류다. 짧고 막히지 않는다.
    void (*complete)(RenderSparseVolumeTextureStreamRead& read, ErrorCode error) noexcept = nullptr;
    void* owner = nullptr;
    // 소스가 읽기마다 쓰는 자리다.
    void* sourceState = nullptr;
};

// streamable 바이트 소스다(스레드 안전 — Read·Cancel은 렌더 lane, complete는 아무 스레드).
//
// 수명: 렌더러에 넘긴 소스(추가가 거부된 경우 포함)는 렌더러가 OnRendererReleased를 부를 때까지
// 살아야 한다. 렌더러는 SVT가 제거되고 진행 읽기가 모두 complete된 뒤 렌더 lane에서 한 번 부른다.
class RenderSparseVolumeTextureStreamSource {
public:
    // 읽기를 시작한다. critical은 blocking 요청이다(IO 우선순위를 높인다). 즉시 실패는 그 오류이고
    // complete를 부르지 않는다.
    virtual Result<void> Read(RenderSparseVolumeTextureStreamRead& read,
                              bool critical) noexcept = 0;

    // 진행 중 읽기의 취소를 요청한다(최선 노력 — complete는 Cancelled 또는 원래 결과로 한 번이고,
    // 아직 IO를 내지 않은 읽기면 이 호출 안에서 부를 수 있다 — StreamedBulk 취소). 렌더러는
    // complete를 보기 전까지 부르므로 complete와 겹치거나 그 뒤에 올 수 있다: 이미 complete한
    // 읽기면 무동작이다(소스가 스스로 동기화한다).
    virtual void Cancel(RenderSparseVolumeTextureStreamRead& read) noexcept = 0;

    // 렌더러가 이 소스를 더 쓰지 않는다(위 수명).
    virtual void OnRendererReleased() noexcept = 0;

protected:
    ~RenderSparseVolumeTextureStreamSource() = default;
};

// 요청 flag다(UE EStreamingRequestFlags).
inline constexpr uint8 RenderSparseVolumeTextureRequestBlocking = 1u << 0;
inline constexpr uint8 RenderSparseVolumeTextureRequestHasFrameRate = 1u << 1;

// 스트리밍 요청 하나다(UE Request_GameThread — 48.9절 2). 프레임 packet마다 새로 보낸다.
struct RenderSparseVolumeTextureRequest {
    RenderSparseVolumeTextureId id;
    // 재생 맥락(컴포넌트 등)의 열쇠다. 같은 열쇠·가까운 프레임의 요청이 instance 하나를 이룬다.
    uint32 instanceKey = 0;
    // 재생 속도(프레임/초 — HasFrameRate일 때)다.
    float frameRate = 0.0f;
    // 요청 프레임(실수 — 내림이 프레임 index)과 mip(실수 — 소수부는 그 mip page의 일부)이다.
    float frame = 0.0f;
    float mip = 0.0f;
    // 게임 lane 시각(초)이다. 프레임 속도를 추정할 때 쓴다(벽시계 대신 — 48.9절 2).
    double time = 0.0;
    uint8 flags = 0;
};

} // namespace rocks::render
