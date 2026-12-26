#pragma once

#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 받는 쪽이 World의 장면 계층을 읽는 짧은 함수다. 없는 객체면 null이다.
namespace rocks::net {

inline ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

inline ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

inline void DetachInPlace(World& world, ObjectHandle component) noexcept {
    (void)world.With<SceneComponent>(component,
                                     [](SceneComponent& scene) noexcept { scene.DetachInPlace(); });
}

} // namespace rocks::net
