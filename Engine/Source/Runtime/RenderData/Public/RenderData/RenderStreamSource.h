#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>

// 렌더러가 스트리밍하는 에셋 byte를 읽는 경계다(Docs/Design/Renderer 48.9절 1, 37.5b절 RDD12).
// 렌더러는 AssetRuntime에 의존하지 않으므로 추상 소스로 읽는다. 다리 층이 에셋
// bulk(StreamedBulk)로, 시험과 도구는 메모리로 구현한다. sparse volume texture(part = 프레임)와
// 메시 거리장(part = mip), 텍스처 스트리밍(part = mip)이 쓴다.
//
// 사용 예(다리 층 소스):
//   class BulkSource final : public render::RenderStreamSource {
//       Result<void> Read(render::RenderStreamRead& read,
//                         render::RenderStreamPriority priority) noexcept override {
//           ... 끝나면 read.complete(read, error)
//       }
//       void Cancel(render::RenderStreamRead& read) noexcept override { ... }
//       void OnRendererReleased() noexcept override { ... lease를 놓는다 }
//   };
//   add.desc.streamSource = &source;   // 렌더러가 OnRendererReleased를 부를 때까지 산다
namespace rocks::render {

// 읽기가 얼마나 급한지다. 같은 저장소를 쓰는 다른 읽기(소리, 레벨)와도 이 순서로 겨룬다.
enum class RenderStreamPriority : uint8 {
    // 늦어도 화면이 조금 흐릴 뿐이거나, 아직 보이지 않는다.
    Low,
    // 지금 보이는데 많이 모자란다. 끊기면 바로 드러나는 소리보다는 뒤다.
    Normal,
    // 부른 쪽이 끝날 때까지 기다린다.
    Critical
};

// 읽기 하나다. 렌더러가 만들고 complete가 불릴 때까지 산다(주소가 바뀌지 않는다).
struct RenderStreamRead {
    // 소스 안의 조각 번호와 그 조각 byte 안의 시작이다. 조각의 뜻은 쓰는 쪽이 정한다.
    uint32 part = 0;
    uint64 offset = 0;
    // 읽어 넣을 곳이다(크기만큼 읽는다).
    Span<uint8> destination;
    // 완료 통지다(렌더러가 채운다). 소스는 Read가 성공한 읽기마다 아무 스레드에서 정확히 한 번
    // 부르고(Read가 반환하기 전이어도 된다), 그 뒤로 read를 건드리지 않는다(sourceState 정리는
    // 부르기 전에 한다). error는 None(destination 전부를 읽었다)·Cancelled·CorruptData(검증
    // 실패)·그 밖 IO 오류다. 짧고 막히지 않는다.
    void (*complete)(RenderStreamRead& read, ErrorCode error) noexcept = nullptr;
    void* owner = nullptr;
    // 소스가 읽기마다 쓰는 자리다.
    void* sourceState = nullptr;
};

// byte 소스다(스레드 안전 — complete는 아무 스레드). Read·Cancel·OnRendererReleased를 부르는
// 스레드는 쓰는 쪽이 정한다: 렌더러의 스트리밍(sparse volume, 거리장)은 렌더 lane, 텍스처 전송
// (streaming::MipTransferQueue)은 게임 lane이다. 한 소스는 한쪽만 쓴다.
//
// 수명: 렌더러에 넘긴 소스(추가가 거부된 경우 포함)는 렌더러가 OnRendererReleased를 부를 때까지
// 살아야 한다. 렌더러는 자원이 제거되고 진행 읽기가 모두 complete된 뒤 위의 스레드에서 한 번
// 부른다.
class RenderStreamSource {
public:
    // 읽기를 시작한다. 즉시 실패는 그 오류이고 complete를 부르지 않는다.
    virtual Result<void> Read(RenderStreamRead& read, RenderStreamPriority priority) noexcept = 0;

    // 진행 중 읽기의 취소를 요청한다(최선 노력 — complete는 Cancelled 또는 원래 결과로 한 번이고,
    // 아직 IO를 내지 않은 읽기면 이 호출 안에서 부를 수 있다 — StreamedBulk 취소). 렌더러는
    // complete를 보기 전까지 부르므로 complete와 겹치거나 그 뒤에 올 수 있다: 이미 complete한
    // 읽기면 무동작이다(소스가 스스로 동기화한다).
    virtual void Cancel(RenderStreamRead& read) noexcept = 0;

    // 렌더러가 이 소스를 더 쓰지 않는다(위 수명).
    virtual void OnRendererReleased() noexcept = 0;

protected:
    ~RenderStreamSource() = default;
};

} // namespace rocks::render
