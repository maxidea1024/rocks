#pragma once

#include <Base/Compiler.h>
#include <World/World.h>

// 레벨에 놓은 prefab 인스턴스 흉내다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절). 편집기는
// World 장부의 칸으로 인스턴스를 알아보므로, prefab을 펼치지 않고 칸만 채운다. 실제로 펼친 것은
// prefab 시험이 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::placed_prefab_test {

inline constexpr uint32 PlacedLedgerEntry = 3;
inline constexpr uint32 PlacedLedgerInstance = 1;

// 예:
//   PlacedPrefabMark mark(world);
//   REQUIRE(mark.Place(actor));
//
// 수명: world는 이 객체보다 오래 산다. World에 다른 장부가 없어야 한다.
class PlacedPrefabMark {
public:
    explicit PlacedPrefabMark(World& world) noexcept : world_(world) {
        bound_ = world.BindActorLedger(&IgnoreRelease, nullptr).IsOk();
    }

    ~PlacedPrefabMark() {
        if (bound_) {
            world_.UnbindActorLedger();
        }
    }

    PlacedPrefabMark(const PlacedPrefabMark&) = delete;
    PlacedPrefabMark& operator=(const PlacedPrefabMark&) = delete;

    // actor를 인스턴스의 것으로 만든다.
    bool Place(ObjectHandle actor) noexcept {
        const ObjectHandle one[] = {actor};
        return bound_ && world_
                             .MoveActorsToList(one, ActorAdoptList::Spawned, PlacedLedgerEntry,
                                               PlacedLedgerInstance)
                             .IsOk();
    }

    // actor를 보통 Actor로 되돌린다.
    bool Release(ObjectHandle actor) noexcept {
        const ObjectHandle one[] = {actor};
        return world_.MoveActorsToList(one, ActorAdoptList::Placed).IsOk();
    }

private:
    static void IgnoreRelease(ObjectHandle, uint32, uint32, void*) noexcept {
    }

    World& world_;
    bool bound_ = false;
};

} // namespace rocks::placed_prefab_test

#endif
