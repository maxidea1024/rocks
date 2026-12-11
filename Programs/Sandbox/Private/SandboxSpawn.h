#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Object/AssetId.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace sandbox {

// Sandbox 맵(기본 맵 "Main"·쇼케이스 — Docs/Design/MaterialSystem 20장)이 함께 쓰는 스폰 도우미다.
// 모두 게임 스레드에서 populate 중에 부른다.

// 정적 메시 액터 하나를 at에 둔다. material이 null이 아니면 슬롯 0을 그 머티리얼로 덮는다.
// Static mobility라 메시·머티리얼은 지연 스폰 안에서 넣는다(초기화 뒤에는 바꿀 수 없다).
// 오류: 스폰·컴포넌트 설정의 오류(실패하면 액터를 지운다).
rocks::Result<void> SpawnMesh(rocks::World& world, rocks::AssetId mesh, const rocks::Transform& at,
                              rocks::AssetId material = rocks::AssetId{}) noexcept;

// 원점에 height fog·sky atmosphere·real-time capture sky light(Renderer 28.6절 RS5e·30.2절 RS7a2
// — 컴포넌트 기본 값)를 둔다. 오류: 스폰·설정의 오류.
rocks::Result<void> SpawnSkyEnvironment(rocks::World& world) noexcept;

// 광원 액터 T(DirectionalLight·PointLight·SpotLight) 하나를 둔다(Renderer 24.3절 RS1b). 스폰
// transform은 루트 상대 회전과 합쳐진다(world = RootRelative × Spawn — directional 액터 기본
// pitch는 −46°). 광원 Actor 기본은 Stationary다(UE). 정적 조명 bake가 없는 장면이라 Movable로 둔다
// — Stationary directional은 동적 CSM이 없다(Renderer 26.2절). 오류: 스폰·설정의 오류.
template <class T>
rocks::Result<void> SpawnLight(rocks::World& world, const rocks::Vec3d& location,
                               const rocks::Rotator<double>& rotation) noexcept {
    rocks::Transform at = rocks::Transform::Identity();
    at.translation = location;
    at.rotation = rotation.ToQuaternion();
    auto spawned = world.SpawnActorDeferred<T>(rocks::SpawnParams::At(at));
    if (!spawned) {
        return rocks::Result<void>::Failure(spawned.Error());
    }

    rocks::ObjectHandle root;
    if (auto found = world.With<rocks::Actor>(
            spawned.Value(),
            [&root](rocks::Actor& actor) noexcept { root = actor.RootComponent(); });
        !found) {
        return rocks::Result<void>::Failure(found.Error());
    }

    if (auto moved = world.With<rocks::SceneComponent>(
            root,
            [](rocks::SceneComponent& component) noexcept {
                component.SetMobility(rocks::ComponentMobility::Movable);
            });
        !moved) {
        return rocks::Result<void>::Failure(moved.Error());
    }

    return world.FinishSpawning(spawned.Value());
}

} // namespace sandbox
