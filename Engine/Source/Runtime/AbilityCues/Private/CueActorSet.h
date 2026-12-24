#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>
#include <World/WorldTypes.h>

namespace rocks {

class World;
struct AbilityCueParameters;
struct CueActorSettings;
struct CuePlace;

namespace detail {

struct QueuedAbilityCue;

// 연출 Actor가 켜졌고 보이고 부딪치는지다. 클래스가 정한 것을 적어 두고 다시 쓸 때 되돌린다.
struct CueActorState {
    bool enabled = true;
    bool hidden = false;
    bool collides = true;
};

// World 하나의 연출 Actor를 만들고, 신호를 건네고, 끝난 것을 모아 다시 쓴다(Docs/Design/Abilities
// 8.7절). 연출을 내는 자리에서만 부른다. World의 게임 스레드 전용이다.
class CueActorSet {
public:
    explicit CueActorSet(Allocator& allocator) noexcept;

    CueActorSet(const CueActorSet&) = delete;
    CueActorSet& operator=(const CueActorSet&) = delete;

    // Started, Active, Executed를 이미 있는 Actor에 건넨다. asset은 연출 에셋의 번호다. 받을
    // Actor가 없으면 거짓이다.
    bool Deliver(World& world, usize asset, const CueActorSettings& settings,
                 const QueuedAbilityCue& cue) noexcept;

    // place에 Actor를 새로 두고 cue를 건넨다. cue의 몸 Actor가 살아 있어야 한다. 오류: 클래스를
    // 만들지 못함, 자리를 잡지 못함, 할당 실패. 실패하면 아무것도 남지 않는다.
    Result<void> Make(World& world, usize asset, const CueActorSettings& settings,
                      const QueuedAbilityCue& cue, const CuePlace& place) noexcept;

    // cue가 켠 Actor를 모두 끈다. cue는 Removed다. target이 null이면 대상 없이 끈다.
    void Remove(World& world, const QueuedAbilityCue& cue, ObjectHandle target) noexcept;

    // Removed를 잃은 신호의 Actor를 다음 Sweep에서 끝낸다.
    void Lose(ObjectHandle component, tags::TagId tag) noexcept;

    // actor를 다음 Sweep에서 끝낸다. 쓰는 중인 것이 아니면 아무 일도 없다.
    void RequestFinish(ObjectHandle actor) noexcept;

    // 때가 됐거나, 대상을 잃었거나, 스스로 끝낸 Actor를 거둔다.
    void Sweep(World& world) noexcept;

    // type을 count개까지 미리 만들어 둔다. MakeSpare가 하나씩 만든다.
    Result<void> Preallocate(TypeId type, uint32 count) noexcept;
    void MakeSpare(World& world) noexcept;

    uint32 RemapHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // 모두 잊는다. Actor는 World가 없앤다.
    void Clear() noexcept;

private:
    struct UsedActor {
        ObjectHandle actor{};
        TypeId type{};
        CueActorState state{};

        usize asset = 0;
        ObjectHandle component{};
        ObjectHandle target{};
        tags::TagId tag{};
        ObjectHandle instigator{};
        ObjectHandle sourceObject{};

        bool tookStarted = false;
        bool tookActive = false;
        // Removed를 받아야 하는지다.
        bool held = false;
        // 끝나 간다. 새 신호를 받지 않는다.
        bool ending = false;
        // 다음 Sweep에서 끝낸다.
        bool finished = false;
        // Removed 뒤 끝날 때까지의 시간(초)과 끝낼 때(World의 게임 시각, 초)다. 스스로 끝내는 것은
        // 무한대다.
        double finishDelay = 0.0;
        double finishAt = 0.0;
    };

    struct SpareActor {
        ObjectHandle actor{};
        TypeId type{};
        CueActorState state{};
    };

    struct SpareGoal {
        TypeId type{};
        uint32 count = 0;
    };

    Result<void> Obtain(World& world, usize index, const QueuedAbilityCue& cue,
                        const CuePlace& place) noexcept;
    bool TakeSpare(World& world, TypeId type, SpareActor& out) noexcept;
    void Call(World& world, usize index, const CueActorSettings& settings,
              const QueuedAbilityCue& cue) noexcept;
    void Recycle(World& world, const UsedActor& used) noexcept;
    bool Rest(World& world, ObjectHandle actor) noexcept;
    bool Store(const SpareActor& spare) noexcept;
    Result<void> SpawnSpare(World& world, TypeId type) noexcept;
    usize CountOf(TypeId type) const noexcept;

    Array<UsedActor> used_;
    Array<SpareActor> spares_;
    Array<SpareGoal> goals_;
};

} // namespace detail
} // namespace rocks
