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

// 받은 배치를 쓸 루트다. 없애기로 한 루트는 정리될 때까지 남아 있지만 곧 비므로 null로 본다.
// Actor가 함께 없어지는 중이면 그대로 준다.
inline ObjectHandle LastingRootOf(World& world, ObjectHandle actor) noexcept {
    const ObjectHandle root = RootOf(world, actor);
    return world.IsDestroyRequested(root) && !world.IsDestroyRequested(actor) ? ObjectHandle{}
                                                                              : root;
}

inline void DetachInPlace(World& world, ObjectHandle component) noexcept {
    (void)world.With<SceneComponent>(component,
                                     [](SceneComponent& scene) noexcept { scene.DetachInPlace(); });
}

} // namespace rocks::net
