#pragma once

#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>

namespace rocks::detail {

// Level·Actor 소유 배열을 쿠킹 전처리가 고치는 모듈 내부 접근점이다(LevelStrip.h,
// LevelCellSplit.h).
struct LevelStripAccess {
    static ObjectRefArray<Actor>& Actors(Level& level) noexcept {
        return level.actors_;
    }

    static ObjectRefArray<Component>& Components(Actor& actor) noexcept {
        return actor.components_;
    }

    static ObjectHandle Root(const Actor& actor) noexcept {
        return actor.rootComponent_.Handle();
    }

    static Array<LevelExpandedReference>& References(Level& level) noexcept {
        return level.expandedReferences_;
    }

    static Array<InstancedStruct<>>& Placements(Level& level) noexcept {
        return level.placements_;
    }
};

} // namespace rocks::detail
