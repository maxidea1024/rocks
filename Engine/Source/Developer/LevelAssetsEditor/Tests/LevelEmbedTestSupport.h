#pragma once

#include "LevelStreamingTestSupport.h"

#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <World/Actor.generated.h>

// 레벨 인스턴스로 다른 레벨을 굽는 레벨의 시험 도구다(LevelEmbeddedLevelTests·LevelEmbedCookTests).
namespace rocks::level_embed_test {

using namespace level_streaming_test;

inline constexpr uint64 InnerId = 5701;
inline constexpr uint64 NestedId = 5702;
// Main은 OpenLevel이 영구 Level 옆에 여는 레벨이라 안쪽 레벨도 같은 World에 나란히 연다.
inline constexpr double InstanceX = 300.0;

// 안쪽 레벨 하나를 편집하는 자리다.
struct InnerLevel {
    uint64 id = 0;
    ObjectHandle level;
};

inline InnerLevel NewInner(DescriptorScene& scene, uint64 id, const char* path) noexcept {
    InnerLevel inner{id, {}};
    auto logical = ParseLogicalPath(scene.env.allocator, path);
    if (!logical || !NewLevelAsset(scene.env.allocator, scene.set, scene.env.types, logical.Value(),
                                   FixedId(id))) {
        return inner;
    }

    auto opened =
        OpenLevel(scene.env.allocator, scene.set, *scene.world, FixedId(id), nullptr, false);
    if (opened) {
        inner.level = opened.Value().level;
    }

    return inner;
}

inline bool SaveInner(DescriptorScene& scene, const InnerLevel& inner) noexcept {
    return SaveLevel(scene.env.allocator, scene.set, scene.lock, *scene.world, inner.level,
                     FixedId(inner.id))
        .IsOk();
}

template <class T>
ObjectHandle SpawnIn(DescriptorScene& scene, ObjectHandle level) noexcept {
    SpawnParams params;
    params.level = level;
    auto actor = scene.world->SpawnActor<T>(params);
    return actor ? actor.Value() : ObjectHandle{};
}

// level에 target을 가리키는 레벨 인스턴스를 둔다.
inline bool PlaceInstance(DescriptorScene& scene, ObjectHandle level, uint64 target,
                          LevelInstanceRuntimeBehavior behavior) noexcept {
    Transform at;
    at.translation = Vec3d(InstanceX, 0.0, 0.0);
    auto actor = scene.world->SpawnActor<LevelInstanceActor>(SpawnParams::At(at, level));
    return actor && Done(scene.world->With<LevelInstanceActor>(
                        actor.Value(), [&](LevelInstanceActor& value) noexcept {
                            value.runtimeBehavior = behavior;
                            return target == 0 || value.level.TryAssign(FixedId(target), "").IsOk();
                        }));
}

// level의 at에 target을 굽는 인스턴스를 두고 그 Actor를 준다(실패하면 빈 handle).
inline ObjectHandle EmbedAt(DescriptorScene& scene, ObjectHandle level, uint64 target,
                            const Transform& at) noexcept {
    auto actor = scene.world->SpawnActor<LevelInstanceActor>(SpawnParams::At(at, level));
    const bool placed = actor && Done(scene.world->With<LevelInstanceActor>(
                                     actor.Value(), [&](LevelInstanceActor& value) noexcept {
                                         return value.level.TryAssign(FixedId(target), "").IsOk();
                                     }));
    return placed ? actor.Value() : ObjectHandle{};
}

// level의 at에 target을 따로 읽는 인스턴스를 두고 그 Actor를 준다(실패하면 빈 handle).
inline ObjectHandle StandaloneAt(DescriptorScene& scene, ObjectHandle level, uint64 target,
                                 const Transform& at) noexcept {
    const ObjectHandle actor = EmbedAt(scene, level, target, at);
    return !actor.IsNull() && Done(scene.world->With<LevelInstanceActor>(
                                  actor,
                                  [](LevelInstanceActor& value) noexcept {
                                      value.runtimeBehavior =
                                          LevelInstanceRuntimeBehavior::Standalone;
                                      return true;
                                  }))
               ? actor
               : ObjectHandle{};
}

inline ObjectHandle RootOf(DescriptorScene& scene, ObjectHandle actor) noexcept {
    auto root = scene.world->With<Actor>(
        actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

inline bool Embed(DescriptorScene& scene, ObjectHandle level, uint64 target) noexcept {
    return PlaceInstance(scene, level, target, LevelInstanceRuntimeBehavior::Embedded);
}

} // namespace rocks::level_embed_test
