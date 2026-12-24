#pragma once

#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks::detail {

// Level·Actor 소유 배열을 쿠킹 전처리가 고치는 모듈 내부 접근점이다(LevelStrip.h,
// LevelCellSplit.h, LevelEmbed.h).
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

    static Array<LevelEntityLink>& EntityLinks(Level& level) noexcept {
        return level.entityLinks_;
    }

    static Array<InstancedStruct<>>& Placements(Level& level) noexcept {
        return level.placements_;
    }

    static ObjectHandle AttachParent(const SceneComponent& component) noexcept {
        return component.attachParent_.Handle();
    }

    static const Transform& Relative(const SceneComponent& component) noexcept {
        return component.relative_;
    }

    static Transform& Relative(SceneComponent& component) noexcept {
        return component.relative_;
    }

    static bool AbsoluteLocation(const SceneComponent& component) noexcept {
        return component.absoluteLocation_;
    }

    static bool AbsoluteRotation(const SceneComponent& component) noexcept {
        return component.absoluteRotation_;
    }

    static bool AbsoluteScale(const SceneComponent& component) noexcept {
        return component.absoluteScale_;
    }

    static void Detach(SceneComponent& component) noexcept {
        component.attachParent_ = WeakObjectRef<SceneComponent>();
        component.attachSocket_.Clear();
    }
};

} // namespace rocks::detail
