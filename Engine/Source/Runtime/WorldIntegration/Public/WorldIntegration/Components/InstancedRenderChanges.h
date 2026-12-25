#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstancePayload.h>
#include <WorldIntegration/Components/InstancedRenderSource.h>

namespace rocks {

// 인스턴스 정적 메시가 렌더러에 아직 보내지 않은 변경을 자리(slot)마다 모은다
// (Docs/Design/EngineRuntime 43.12절). InstancedStaticMeshComponent가 하나를 갖고 인스턴스를 바꿀
// 때마다 적는다. packet을 만들 때 Build가 지금 값을 읽어 마지막 상태를 싣는다: 같은 자리를 여러 번
// 바꿔도 한 번 싣고, 지운 자리를 다시 줬으면 새 인스턴스로 싣는다.
//
// 사용 예:
//   changes.Start(slotCount);                       // 렌더 상태를 만들 때(모두 새 자리로 보낸다)
//   changes.NoteTransform(id.slot, false);          // 인스턴스를 옮겼다
//   auto built = changes.Build(arena, source, update);
//   if (built && built.Value()) { updates.Add(update); }
//   changes.Commit(accepted);                       // 받아들여졌을 때만 지운다
//
// 추적하지 않는 동안(Start 전, Stop 뒤)의 Note는 아무것도 적지 않는다. Note는 실패하지 않는다:
// 자리 배열은 TryReserve가 미리 잡는다. 잡지 못한 채 바뀌면 모든 자리를 새 자리로 다시 보내고,
// Build가 배열을 다시 잡아 본다.
//
// 스레드: 한 스레드 전용이다. allocator는 여러 스레드에서 쓸 수 있고 렌더러보다 오래 살아야 한다:
// 모든 자리를 담은 배열은 렌더 lane이 돌려준다.
class ROCKS_WORLDINTEGRATION_API InstancedRenderChanges {
public:
    explicit InstancedRenderChanges(Allocator& allocator) noexcept;

    bool IsTracking() const noexcept {
        return tracking_;
    }

    // 추적을 시작하고 모든 자리를 새 자리로 보낼 것으로 적는다. SetPrepared가 둔 배열은 남는다.
    void Start(uint32 slotCount) noexcept;

    // 추적을 그만두고 적을 배열을 놓는다. SetPrepared가 둔, 아직 보내지 않은 배열은 남는다(메시를
    // 다시 읽어 렌더 상태를 다시 만들어도 워커가 만든 것을 쓴다).
    void Stop() noexcept;

    // 자리 slotCount개를 적을 배열을 잡는다. 추적하지 않으면 무동작이다. 오류: 할당 실패(바뀌지
    // 않는다).
    Result<void> TryReserve(uint32 slotCount) noexcept;

    // 끝 번호 index에 새 인스턴스가 생겨 slot을 받았다.
    void NoteAdded(uint32 slot, int32 index) noexcept;
    // slot을 비웠다. shiftedFrom부터의 번호가 하나씩 당겨졌다(당기지 않았으면 NoIndex).
    void NoteRemoved(uint32 slot, int32 shiftedFrom) noexcept;
    // slot의 인스턴스가 다른 번호로 옮겨 random이 바뀌었다.
    void NoteRenumbered(uint32 slot) noexcept;
    void NoteTransform(uint32 slot, bool teleport) noexcept;
    void NoteCustomData(uint32 slot) noexcept;
    // 그리기 거리가 바뀌었다.
    void NoteValues() noexcept;
    // random seed가 바뀌었다(모든 random이 바뀐다).
    void NoteRandomSeed() noexcept;
    // custom float 수가 바뀌었다. 모두 다시 보내지만 이전 변환은 이어진다.
    void NoteLayout() noexcept;
    // 인스턴스 전체를 다시 만들었다. 모두 새 자리로 보낸다. 할당에 실패해도 된다.
    void NoteRebuilt(uint32 slotCount) noexcept;
    // 방금 다시 만든 인스턴스의 배열을 워커가 미리 만들었다(NoteRebuilt 바로 뒤에 부른다). 다음
    // 변경이 오면 버린다. 추적하지 않는 동안(보이지 않는 컴포넌트)에는 추적을 시작할 때 쓰려고 쥐고
    // 있는다.
    void SetPrepared(const SharedPtr<const render::RenderInstancePayload>& payload,
                     int32 randomSeed) noexcept;

    // 보낼 것이 있는지다.
    bool HasChanges() const noexcept;

    // 적은 변경을 out에 싣는다. 앞의 내용은 지운다(out.id는 부른 쪽이 뒤에 채운다). 보낼 것이
    // 없으면 거짓이다. source.randomSeed가 마지막으로 받아들여진 것과 다르면 모든 random도 싣는다
    // (seed는 컴포넌트 이름에서 나오기도 해서 알림 없이 바뀔 수 있다). 오류: 할당 실패(적은 것은
    // 그대로다).
    Result<bool> Build(FrameArena& arena, const InstancedRenderSource& source,
                       render::RenderInstanceGroupUpdate& out) noexcept;

    // 마지막 Build의 결과를 렌더러가 받아들였으면 적은 것을 지운다. Build 뒤에 더 바뀌었거나
    // 받아들여지지 않았으면 다음 Build가 모두 합쳐 다시 싣는다(표시도 남는다).
    void Commit(bool accepted) noexcept;

    static constexpr int32 NoIndex = NumericLimits<int32>::Max();
    // 이보다 작은 묶음은 많이 움직여도 바뀐 자리만 frame arena에 싣는다(공유 객체를 만드는 비용이
    // 더 크다).
    static constexpr uint32 MinPayloadSlots = 1024;

private:
    static constexpr uint64 NotBuilt = NumericLimits<uint64>::Max();

    // 자리 하나를 적는다. 배열이 모자라면 모두 다시 보낸다.
    void Touch(uint32 slot, uint8 add, uint8 keep) noexcept;
    void Changed() noexcept;
    void ClearPending() noexcept;
    Result<void> BuildLists(FrameArena& arena, const InstancedRenderSource& source,
                            render::RenderInstanceGroupUpdate& out) const noexcept;
    Result<void> BuildAll(const InstancedRenderSource& source,
                          render::RenderInstanceGroupUpdate& out) const noexcept;

    bool tracking_ = false;
    // 모든 자리를 싣는다. rebuilt_이면 모두 새 자리이고 아니면 자리마다의 표시를 싣는다.
    bool all_ = false;
    bool rebuilt_ = false;
    bool values_ = false;
    // 이 번호부터 끝까지 random이 바뀌었다.
    int32 randomFrom_ = NoIndex;
    // 적을 때마다 커진다. Build 뒤에 더 바뀌었는지를 Commit이 안다.
    uint64 serial_ = 0;
    uint64 builtSerial_ = NotBuilt;
    // 자리 → 적은 것(비트)과, 적은 자리의 목록(겹치지 않는다). 용량이 늘 marks_의 길이 이상이다.
    Array<uint8> marks_;
    Array<uint32> touched_;
    SharedPtr<const render::RenderInstancePayload> prepared_;
    int32 preparedSeed_ = 0;
    // 렌더러가 가진 random의 seed와, 마지막 Build의 seed다.
    int32 sentSeed_ = 0;
    int32 builtSeed_ = 0;
};

} // namespace rocks
