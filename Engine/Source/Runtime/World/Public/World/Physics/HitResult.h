#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/PhysicsBodyHandle.h>

namespace rocks {

// complex 형상 삼각형 번호가 없음이다(UE INDEX_NONE).
inline constexpr int32 NoHitFaceIndex = -1;

// physics asset body 번호가 없음이다(UE INDEX_NONE — 컴포넌트 body, PhysicsModule 9.4절).
inline constexpr int32 NoBodyIndex = -1;

// 장면 질의 hit 하나다(Docs/Design/PhysicsModule 4.5절 — UE FHitResult). 위치는 월드 좌표 cm다.
// item·boneName은 번호 body(뼈 body·인스턴스 body — 9.4절·13.2절)의 body 번호·뼈 이름이다. 리플렉션
// struct다(이벤트 인자 — 7.1.14절). component·actor는 ObjectHandle이라 NATIVE다(스크립트는 이벤트의
// otherActor·otherComponent 인자로 받는다). 이벤트를 발행하는 파일은
// World/Physics/HitResult.generated.h를 include한다.
//
// Sparks에는 `HitResult`로 읽기 전용 노출한다(ScriptRuntime 15장 19.9절 f3-D2 — 물리 hook
// `on CollisionEnter(other: Actor, hit: HitResult)`). 물리 재질(AssetId)과 뼈 이름(Name)은 Sparks
// 대응이 생길 때 노출한다.
ROCKS_STRUCT(ScriptType)
struct HitResult {
    ROCKS_GENERATED_BODY()

    // 시작 → 끝 비율(0–1)이다. hit가 없으면 1이다(UE 기본값). Sparks 이름은
    // TraceFraction이다(`Time`은 Sparks 문맥 이름이라 예약).
    ROCKS_PROPERTY(ScriptReadOnly, ScriptName = "TraceFraction") double time = 1.0;
    // 시작점에서 location까지 거리(cm)다. 시작 겹침이면 0이다.
    ROCKS_PROPERTY(ScriptReadOnly) double distance = 0.0;
    // 형상 중심이 닿은 위치다(시작 + time·(끝 − 시작), double 계산). line은 impactPoint와 같은
    // 점이다 (impactPoint는 Jolt float 점이라 반올림만큼 다를 수 있다 — UE도 둘을 따로 계산한다).
    ROCKS_PROPERTY(ScriptReadOnly) Vec3d location;
    // 실제 접촉점이다. 시작 겹침이면 shape trace는 가장 깊이 겹친 접촉점, line은 시작점이다.
    ROCKS_PROPERTY(ScriptReadOnly) Vec3d impactPoint;
    // 쓸고 간 형상 쪽 법선이다(line은 impactNormal과 같다).
    ROCKS_PROPERTY(ScriptReadOnly) Vec3d normal;
    // 맞은 표면의 바깥 법선이다. 구·캡슐 sweep이 모서리에 닿으면 접촉점의 면 가운데 sweep에 가장
    // 맞서는 면의 법선이다(normal은 모서리에서 형상 쪽으로 기운다 — PhysicsModule 4.5.1절).
    ROCKS_PROPERTY(ScriptReadOnly) Vec3d impactNormal;
    // 시작·시도한 끝이다.
    ROCKS_PROPERTY(ScriptReadOnly) Vec3d traceStart;
    ROCKS_PROPERTY(ScriptReadOnly) Vec3d traceEnd;
    // 시작 겹침의 MTD 깊이(normal 방향, cm)다. line trace는 0이다.
    ROCKS_PROPERTY(ScriptReadOnly) double penetrationDepth = 0.0;
    // 맞은 삼각형의 번호다(QueryParams::returnFaceIndex일 때만). 삼각형 메시는 원소의 삼각형
    // 번호(렌더 메시에서 옮긴 충돌이면 LOD의 삼각형 순서), heightfield는 칸 번호 × 2 + 칸 안
    // 삼각형이다. 다른 형상이면 NoHitFaceIndex다.
    ROCKS_PROPERTY(ScriptReadOnly) int32 faceIndex = NoHitFaceIndex;
    // 맞은 형상 원소 번호다(BodyGeometry 원소 순서 — UE ElementIndex, 7.1.21절). 시뮬레이션 접촉
    // hit는 채우지 않는다(0 — UE와 같다).
    ROCKS_PROPERTY(ScriptReadOnly) int32 elementIndex = 0;
    // 맞은 표면의 물리 재질이다(PhysicsModule 7.1.32절 PH7b3 — UE FHitResult::PhysMaterial, World는
    // 에셋 객체를 쥐지 않아 에셋 id다). QueryParams::returnPhysicalMaterial일 때만
    // 채우고(삼각형이면 그 슬롯 재질, 아니면 맞은 부분 재질), 기본 재질이면 null이다. 접촉 hit는
    // 상대 재질이다.
    ROCKS_PROPERTY() AssetId physicalMaterial {};
    // 그 재질의 표면 종류다(Rocks 추가 — UE는 GetSurfaceType(Hit)로 재질에서 읽는다, 0 = Default).
    ROCKS_PROPERTY(ScriptReadOnly) uint8 surfaceType = 0;
    // 맞은 body의 번호와 뼈 이름이다(UE Item·BoneName — PhysicsModule 9.4절·13.2절: 뼈 body는
    // physics asset body 번호·뼈 이름, 인스턴스 body는 인스턴스 번호·None). 번호 body가 아니면
    // NoBodyIndex·None이다.
    ROCKS_PROPERTY(ScriptReadOnly) int32 item = NoBodyIndex;
    ROCKS_PROPERTY() Name boneName;
    // 시뮬레이션 접촉 hit의 자기 쪽 body 번호와 뼈 이름이다(UE MyItem·MyBoneName). 질의 hit는
    // NoBodyIndex·None이다.
    ROCKS_PROPERTY(ScriptReadOnly) int32 myItem = NoBodyIndex;
    ROCKS_PROPERTY() Name myBoneName;
    // 막음 여부·시작 겹침 여부다.
    ROCKS_PROPERTY(ScriptReadOnly) bool blockingHit = false;
    ROCKS_PROPERTY(ScriptReadOnly) bool startPenetrating = false;
    // 맞은 컴포넌트와 그 소유 Actor다.
    ROCKS_NATIVE() ObjectHandle component;
    ROCKS_NATIVE() ObjectHandle actor;
    // 맞은 body다(UE PhysicsObject — weld한 컴포넌트면 루트의 body). 접촉 hit는 비어 있다.
    ROCKS_NATIVE() PhysicsBodyHandle body;
    // 맞은 점의 삼각형 안 자리다(세 모서리의 비율, 합 1). QueryParams::returnFaceIndex이고 맞은
    // 삼각형 메시가 UV를 가질 때만 채운다. 아니면 0이다. FindCollisionUv가 읽는다.
    ROCKS_NATIVE() Vec3 triangleWeights = Vec3::Zero();
    // 맞은 표면 재질의 마찰·반발 계수다(접촉 결합 전 재질 자체 값 — UE PhysMaterial->Friction·
    // Restitution, PhysicsModule 7.1.32절 PH7b3). physicalMaterial과 같은 때(QueryParams::
    // returnPhysicalMaterial, 접촉 hit는 상대 재질) 채운다. 기본 재질이면
    // DefaultPhysicalMaterialFriction·DefaultPhysicalMaterialRestitution이다. 채우지 않으면 0이다.
    // 리플렉션 칸이 아니라서 리플렉션으로 복사하거나 복제한 hit(InstancedStruct·스크립트 속성)에는
    // 실리지 않는다(0이다).
    ROCKS_NATIVE() double friction = 0.0;
    ROCKS_NATIVE() double restitution = 0.0;

    // 시작 겹침이 아닌 막는 hit인지다(UE IsValidBlockingHit).
    bool IsValidBlockingHit() const noexcept {
        return blockingHit && !startPenetrating;
    }
};

} // namespace rocks
