#pragma once

#include "SandboxSky.h"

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
// component가 있으면 메시 컴포넌트의 handle을 준다(성공했을 때만 쓴다).
// 오류: 스폰·컴포넌트 설정의 오류(실패하면 액터를 지운다).
rocks::Result<void> SpawnMesh(rocks::World& world, rocks::AssetId mesh, const rocks::Transform& at,
                              rocks::AssetId material = rocks::AssetId{},
                              rocks::ObjectHandle* component = nullptr) noexcept;

// 하늘 구성 sky를 둔다(`--sky` — Renderer 28.10.2절).
// - Atmosphere: 원점에 height fog·sky atmosphere·real-time capture sky light(28.6절 RS5e·30.2절
//   RS7a2 — 컴포넌트 기본 값)다. 해 directional은 호출자가 둔다.
// - Hdri: HDRI 돔(SM_ShowcaseSphere 반경 1 km, M_SkyHdri, 그림자·충돌 끔), 지정 cube sky
//   light(T_SkyHdriLight, 세기 HdriSkyScale), HDRI 해 방향 directional(기본 조도 10 lux)이다.
//   에셋은 쿠킹 매니페스트의 로직 경로(`/Game/Sky/...` — TestContent 쿠킹)로 찾는다.
// 오류: 스폰·설정의 오류, Hdri 에셋이나 AssetManager가 없으면 Error 로그와 NotFound(대기 하늘로
// 바꾸지 않는다).
rocks::Result<void> SpawnSkyEnvironment(rocks::World& world, SandboxSky sky) noexcept;

// 노출을 exposure(EV100)로 고정하고 bloom과 vignette를 끈 화면 설정을 둔다. 색을 견주는 시험 장면이
// 쓴다. 자동 노출이면 한 물체가 바뀔 때 다른 물체의 밝기도 바뀌고, vignette가 있으면 자리가 다른
// 물체의 색을 견줄 수 없다. 오류: 스폰·설정의 오류.
rocks::Result<void> SpawnFixedView(rocks::World& world, float exposure) noexcept;

// 하늘 구성이 해 directional을 스스로 두는지다(Hdri — HDRI의 해 방향).
inline bool SkySpawnsSun(SandboxSky sky) noexcept {
    return sky == SandboxSky::Hdri;
}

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
