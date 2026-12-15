#pragma once

#include <Core/Containers/Array.h>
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
    void Discard(ObjectHandle fresh) noexcept override;
    void Reset() noexcept override;

private:
    // 단독 재생성하는 component의 기록과 만든 새 component다(만들기 전엔 null).
    struct ComponentEntry {
        explicit ComponentEntry(Allocator& allocator) noexcept : record(allocator) {
        }

        ComponentRegenerationRecord record;
        ObjectHandle fresh;
    };

    // 옛 Actor의 기록이다(없으면 null).
    ActorRegenerationRecord* FindActor(ObjectHandle old) noexcept;

    // 옛 component의 기록이다(없으면 null).
    ComponentEntry* FindComponent(ObjectHandle old) noexcept;

    // 새 component의 기록이다(없으면 null — 새 Actor다).
    ComponentEntry* FindFreshComponent(ObjectHandle fresh) noexcept;

    // object 하나를 기록한다: Actor면 Actor 기록, 이 World 장부의 component면 component 기록이다.
    Result<void> CaptureOne(ObjectHandle object) noexcept;

    Allocator* allocator_;
    World* world_ = nullptr;
    Array<ActorRegenerationRecord> actors_;
    Array<ComponentEntry> components_;
};

} // namespace detail

} // namespace rocks
