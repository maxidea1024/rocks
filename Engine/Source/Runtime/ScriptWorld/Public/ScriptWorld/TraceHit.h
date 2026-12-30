#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Physics/HitResult.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

// Sparks 장면 질의 hit 하나다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.1절 i-D2 — Sparks
// 이름 `TraceHit`). `World.Physics.Raycast`가 돌려준다. HitResult의 맞은 Actor·컴포넌트는
// ObjectHandle(스크립트에 보이지 않는다)이라 형식 있는 약한 참조로 곁에 둔다(UE BreakHitResult의
// HitActor·HitComponent와 같은 정보 — Sparks 이름도 같다, `Actor`는 예약 타입 이름이다). 물리
// 접촉 hook `(other: Actor, hit: HitResult)`와 같은 짝이다.
//
// 사용 예(Sparks — channel은 CollisionChannel.Visibility 등):
//   if (let found = World.Physics.Raycast(eye, eye + forward * 1000.0, channel)) {
//       if (let target = found.HitActor) { ... }   // 맞은 Actor(파괴되면 null)
//       let point = found.Hit.ImpactPoint;          // 월드 좌표 cm
//   }
//
// 값은 질의 때의 사본이다(질의 뒤 Actor가 파괴되면 HitActor는 null로 읽힌다).
ROCKS_STRUCT(ScriptType)
struct TraceHit {
    ROCKS_GENERATED_BODY()

    // 장면 질의 결과(거리·접점·법선 등 — HitResult의 Sparks 노출 필드)다.
    ROCKS_PROPERTY(ScriptReadOnly) HitResult hit;
    // 맞은 컴포넌트의 소유 Actor다.
    ROCKS_PROPERTY(ScriptReadOnly, ScriptName = "HitActor") WeakObjectRef<Actor> actor;
    // 맞은 컴포넌트다.
    ROCKS_PROPERTY(ScriptReadOnly, ScriptName = "HitComponent")
    WeakObjectRef<PrimitiveComponent> component;
};

} // namespace rocks
