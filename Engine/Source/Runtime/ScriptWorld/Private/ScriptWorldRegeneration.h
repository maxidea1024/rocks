#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <ScriptRuntime/ScriptRegeneration.h>
#include <World/ActorRegeneration.h>

// World의 R3 재생성 처리기다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.42절 c4b-D5·32.54절
// c5c-D3): World 재생성 도우미(32.38절 c3·32.55절)로 옛 Actor 또는 실행 중 더한 component를
// 기록·즉시 종료하고 같은 Entity(component면 같은 소유 Actor)에 새 객체를 만들어 기록을 되쓴다.
// ScriptSession이 쥐고 runtime을 World에 묶는 동안 둔다. 공개 API가 아니다.
namespace rocks {

class World;

namespace detail {

class ScriptWorldRegeneration final : public ScriptRegenerationHandler {
public:
    explicit ScriptWorldRegeneration(Allocator& allocator) noexcept;

    // 기록할 World다(null이면 묶이지 않았다 — 모든 호출이 WrongContext).
    void SetWorld(World* world) noexcept;

    Result<void> Capture(Span<const ObjectHandle> objects) noexcept override;
    Result<void> End(Span<const ObjectHandle> objects) noexcept override;
    Result<ObjectHandle> Spawn(ObjectHandle old) noexcept override;
    Result<void> Restore(ObjectHandle old, ObjectHandle fresh,
                         Span<const ScriptRegenerationPair> pairs,
                         ScriptRegenerationRestoreReport& report) noexcept override;
    Result<void> Finish(ObjectHandle fresh) noexcept override;
    bool FinishesLast(ObjectHandle fresh) noexcept override;
    void Discard(ObjectHandle fresh) noexcept override;
    void Reset() noexcept override;
    Result<void> ListRuntimeParts(ObjectHandle root, Array<ObjectHandle>& parts) noexcept override;
    ObjectHandle FreshRuntimePart(ObjectHandle oldPart) noexcept override;
    ObjectHandle MakerOf(ObjectHandle object) noexcept override;
    void ReplaceHandles(Span<const ScriptRegenerationPair> pairs) noexcept override;

private:
    // component 하나의 기록과 만든 새 component다(만들기 전엔 null). owner가 null이면 단독
    // 재생성(32.54절 c5c-D1)이고, 아니면 재생성하는 옛 Actor owner의 실행 중 부분이다(32.62절
    // c5c3-D3 — 그 Actor의 Spawn·Restore가 함께 다룬다).
    struct ComponentEntry {
        explicit ComponentEntry(Allocator& allocator) noexcept : record(allocator) {
        }

        ComponentRegenerationRecord record;
        ObjectHandle owner;
        ObjectHandle fresh;
    };

    // 옛 Actor의 기록이다(없으면 null).
    ActorRegenerationRecord* FindActor(ObjectHandle old) noexcept;

    // 단독 재생성하는 옛 component의 기록이다(없으면 null — 실행 중 부분은 찾지 않는다).
    ComponentEntry* FindComponent(ObjectHandle old) noexcept;

    // 단독 재생성한 새 component의 기록이다(없으면 null — 새 Actor다).
    ComponentEntry* FindFreshComponent(ObjectHandle fresh) noexcept;

    // object 하나를 기록한다: Actor면 Actor 기록과 그 실행 중 component 기록, 이 World 장부의
    // component면 component 기록이다.
    Result<void> CaptureOne(ObjectHandle object) noexcept;

    // actor의 실행 중 component(소유 목록에서 선언 subobject·파괴 대기를 뺀 것, 목록 순서)를
    // parts에 더한다. actor가 이 World의 Actor가 아니면 아무것도 더하지 않는다.
    Result<void> ListRuntimeComponents(ObjectHandle actor, Array<ObjectHandle>& parts) noexcept;

    // 옮김 표(쌍 + 짝 없는 옛 Actor root → 새 root)를 만든다(Restore·ReplaceHandles가 함께 쓴다 —
    // 31장 32.65절 c5d2-D4). probe가 있으면(Restore) 같은 버퍼·수이고 probe 쌍이 표에 맞을 때 다시
    // 만들지 않는다. probe가 없으면(ReplaceHandles) 늘 다시 만든다(32.69절 c5d4-D1).
    Result<void> BuildMoves(Span<const ScriptRegenerationPair> pairs,
                            const ScriptRegenerationPair* probe) noexcept;

    Allocator* allocator_;
    World* world_ = nullptr;
    Array<ActorRegenerationRecord> actors_;
    Array<ComponentEntry> components_;
    HashMap<ObjectHandle, ObjectHandle> moves_;
    // moves_를 만든 쌍 목록이다(movesReady_가 거짓이면 없다).
    const ScriptRegenerationPair* movesFrom_ = nullptr;
    usize movesCount_ = 0;
    bool movesReady_ = false;
    // 디버그 빌드가 이 표를 쌍마다 확인했는지다(만든 뒤 첫 재사용에서 한 번 — 32.71절 c5e4-D2).
    bool movesVerified_ = false;
};

} // namespace detail

} // namespace rocks
