#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <World/Terrain/SceneTerrainGrassMap.h>

namespace rocks {

// 장면 하나의 grass map 요청이 어디까지 갔는지 갖는다(Docs/Design/Renderer 55.7절 TNR10). 무엇을
// 언제 그릴지는 RenderSceneSubsystem이 정한다. 취소하지 않은 요청에는 결과가 꼭 하나 나온다.
//
// 사용 예(RenderSceneSubsystem):
//   auto added = queue.Add({.request = number, .component = component, .wanted = wanted, ...});
//   // BuildFrame: 기다리는 요청을 packet에 싣거나 끝낸다.
//   for (TerrainGrassMapQueue::Entry& entry : queue.Entries()) {
//       if (entry.state == TerrainGrassMapQueue::State::Waiting) { queue.Load(entry); }
//   }
//   queue.Commit(accepted);
//   // 렌더 lane의 결과 통지:
//   queue.Deliver(number, ErrorCode::None, pixels);
//   while (queue.Take(result)) { ... }
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API TerrainGrassMapQueue {
public:
    enum class State : uint8 {
        // 다음 packet을 기다린다.
        Waiting,
        // 만드는 중인 packet에 실었다(Commit 전).
        Loaded,
        // 렌더러가 받았다. 결과 통지를 기다린다.
        Sent,
        // 결과가 있다. Take를 기다린다.
        Finished
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : result(allocator) {
        }

        State state = State::Waiting;
        SlotHandle component;
        SceneTerrainGrassMapRequest wanted;
        // component 한 변의 정점 수다.
        uint32 verts = 0;
        // 요청한 때의 번호다. packet에 실을 때 하나라도 다르면 요청한 데이터가 아니다.
        uint64 valueSerial = 0;
        uint64 textureSerial = 0;
        // 머티리얼 에셋의 값(MaterialRenderInfo::revision)과 런타임 머티리얼의 값이다.
        uint64 materialRevision = 0;
        uint64 materialVersion = 0;
        // 요청 번호는 result.request다.
        SceneTerrainGrassMap result;
    };

    explicit TerrainGrassMapQueue(Allocator& allocator) noexcept;

    TerrainGrassMapQueue(const TerrainGrassMapQueue&) = delete;
    TerrainGrassMapQueue& operator=(const TerrainGrassMapQueue&) = delete;

    // 기다리는 요청을 하나 더한다. 오류: 할당 실패.
    Result<void> Add(Entry&& entry) noexcept;
    // 요청을 버린다(결과가 나오지 않는다). 모르는 번호면 무동작이다.
    void Cancel(uint32 request) noexcept;

    Span<Entry> Entries() noexcept {
        return entries_.View();
    }

    // 이번 packet에 실었다.
    static void Load(Entry& entry) noexcept;
    // 그림 없이 끝낸다. error는 None이 아니다.
    static void Finish(Entry& entry, ErrorCode error) noexcept;
    // 실은 packet이 받아들여졌는지다. 아니면 다음 packet에 다시 싣는다.
    void Commit(bool accepted) noexcept;
    // 렌더러의 결과 하나를 받는다. pixels는 error가 None일 때의 그림이다(DecodeTerrainGrassMap).
    // 이 장면의 보낸 요청이 아니면 거짓이다(취소했거나 다른 장면의 것).
    bool Deliver(uint32 request, ErrorCode error, Span<const uint8> pixels) noexcept;
    // 렌더러에 보낸 요청을 모두 끝낸다(통지를 잃었다).
    void FinishSent(ErrorCode error) noexcept;
    // 끝나지 않은 요청을 모두 끝낸다(연결이 떨어졌다).
    void FinishAll(ErrorCode error) noexcept;

    // 먼저 요청한 것부터 끝난 결과 하나를 옮기고 참을 준다. 없으면 거짓이다.
    bool Take(SceneTerrainGrassMap& out) noexcept;

    // 아직 packet에 싣지 못한 요청 수다(프레임을 만들어야 한다).
    uint32 WaitingCount() const noexcept;

private:
    Array<Entry> entries_;
};

} // namespace rocks
