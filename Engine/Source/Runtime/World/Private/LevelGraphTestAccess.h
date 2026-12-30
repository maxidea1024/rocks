#pragma once

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <World/Actor.h>
#include <World/Level.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 시험이 편입 전(장부 밖) Level 그래프를 손상시키는 모듈 내부 접근점이다(Docs/Design/EngineRuntime
// 29.3절 — null 원소·중복 Actor·root 밖·잘못된 부착·잘못된 Transform). 공개 API로는 이런 그래프를
// 만들 수 없으므로 Tests/ 소스만 include한다(정책 검사 test-access-include).
namespace rocks::detail {

struct LevelGraphTestAccess {
    // Level actors 끝에 actor(null이면 null 원소)를 더한다.
    static Result<void> AppendActor(World& world, ObjectHandle level, ObjectHandle actor) noexcept {
        return world.With<Level>(level, [&](Level& value) noexcept {
            return world.Objects().AddReference(world.Access(), level, value.actors_, actor);
        });
    }

    // Actor components 끝에 component(null이면 null 원소)를 더한다.
    static Result<void> AppendComponent(World& world, ObjectHandle actor,
                                        ObjectHandle component) noexcept {
        return world.With<Actor>(actor, [&](Actor& value) noexcept {
            return world.Objects().AddReference(world.Access(), actor, value.components_,
                                                component);
        });
    }

    // Actor Tick 간격을 검사 없이 정한다(음수면 FinishSpawning이 InvalidArgument로 실패한다).
    static Result<void> SetTickInterval(World& world, ObjectHandle actor, double seconds) noexcept {
        return world.With<Actor>(actor, [seconds](Actor& value) noexcept {
            value.tickSettings_.intervalSeconds = seconds;
        });
    }

    // 저장된 영속 Entity ID를 검사 없이 정한다(옛 데이터·중복 편입 시험 — WorldEditing 2.3절).
    static Result<void> SetEntityGuid(World& world, ObjectHandle actor, Guid value) noexcept {
        return world.With<Actor>(
            actor, [value](Actor& actorValue) noexcept { actorValue.entityGuid_ = value; });
    }

    // 저장된 enabled 값을 hook 없이 정한다(저장 때 꺼진 Actor — 편입은 OnAwake만 부른다).
    static Result<void> SetSavedEnabled(World& world, ObjectHandle actor, bool enabled) noexcept {
        return world.With<Actor>(
            actor, [enabled](Actor& actorValue) noexcept { actorValue.enabled_ = enabled; });
    }

    // rootComponent를 검사 없이 정한다(components 밖도).
    static Result<void> SetRoot(World& world, ObjectHandle actor, ObjectHandle component) noexcept {
        return world.With<Actor>(actor, [&](Actor& value) noexcept {
            return world.Objects().SetReference(world.Access(), actor, value.rootComponent_,
                                                component);
        });
    }

    // 영속 부착 부모·socket을 검사 없이 정한다.
    static Result<void> SetAttachParent(World& world, ObjectHandle component, ObjectHandle parent,
                                        StringView socket) noexcept {
        return world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            value.attachParent_ = WeakObjectRef<SceneComponent>(parent);
            return value.attachSocket_.TryAssign(socket);
        });
    }

    // Level 펼친 노드 참조 행을 검사 없이 rows로 바꾼다(되살리기·Strip 시험 — Docs/Design/Prefab/
    // 11-Pf5Placement.ko.md 14.8절. 행 배열은 rows의 allocator째 옮긴다).
    static Result<void> SetExpandedReferences(World& world, ObjectHandle level,
                                              Array<LevelExpandedReference>&& rows) noexcept {
        return world.With<Level>(
            level, [&](Level& value) noexcept { value.expandedReferences_ = Move(rows); });
    }

    // Level의 levelScript를 검사 없이 정한다(편입 거부 시험 — Docs/Design/LevelScript 11.5절).
    static Result<void> SetLevelScript(World& world, ObjectHandle level,
                                       ObjectHandle actor) noexcept {
        return world.With<Level>(level, [&](Level& value) noexcept {
            return world.Objects().SetReference(world.Access(), level, value.levelScript_, actor);
        });
    }

    // 상대 Transform을 검사 없이 정한다.
    static Result<void> SetRelative(World& world, ObjectHandle component,
                                    const Transform& relative) noexcept {
        return world.With<SceneComponent>(
            component, [&](SceneComponent& value) noexcept { value.relative_ = relative; });
    }
};

} // namespace rocks::detail
