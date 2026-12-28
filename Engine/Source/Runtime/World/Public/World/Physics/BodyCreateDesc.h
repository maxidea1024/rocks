#pragma once

#include <Collision/BodySettings.h>
#include <Collision/CollisionProfileTable.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/BodyGeometry.h>
#include <Collision/BodyMaterial.h>
#include <World/Physics/BodyMotion.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/TriangleMaterialMask.h>

namespace rocks {

// body 하나를 만드는 값이다(Docs/Design/PhysicsModule 2.3절, 7.1.3절). PrimitiveComponent가
// CreateSystemState(Physics)에서 채운다. 포인터(settings)는 CreateBody 호출 동안만 읽는다.
struct BodyCreateDesc {
    // body를 가진 컴포넌트다(결과 반영이 이 컴포넌트에 쓴다 — 3.4절).
    ObjectHandle component;
    // 그 컴포넌트의 소유 Actor다(질의 hit의 actor·무시 목록 — 7.1.7절).
    ObjectHandle actor;
    // scale 전 형상 원소(cm — 7.1.21절)다. CreateBody 호출 동안만 읽는다. 비어 있으면 body를 만들지
    // 않는다(InvalidArgument).
    Span<const BodyShapeElement> geometry;
    // 월드 transform(cm·scale 포함)이다. scale은 형상 크기에 굽는다.
    Transform worldTransform;
    BodyMotion motion = BodyMotion::Static;
    // 실효 충돌 값(실효 충돌 켬·object type·응답)이다.
    ResolvedCollision collision;
    // body 값(중력·감쇠 등 — PH2b는 일부만 쓴다)이다. nullptr이면 기본값이다.
    const BodySettings* settings = nullptr;
    // 깨어서 시작할지다(Dynamic만 의미가 있다 — 2.3절 시작 잠듦).
    bool startAwake = true;
    // 물리 재질 값이다(PhysicsModule 7.1.31절 PH7a1 — 밀도·질량 거듭제곱·접촉 결합).
    BodyMaterial material;
    // 삼각형 메시 원소의 슬롯별 재질 표다(PhysicsModule 7.1.32절 PH7b2 — UE
    // GetComplexPhysicalMaterials: body override면 비우고(모든 삼각형이 material), 아니면 컴포넌트
    // 머티리얼 슬롯마다). 삼각형의 슬롯 번호(TriangleMeshData::materialSlots)로 고르고, 비었거나
    // 범위 밖이면 material이다. 장면이 복사한다.
    Span<const BodyMaterial> triangleMaterials;
    // 슬롯별 물리 재질 마스크 표다(PhysicsModule 14.8절). 칸이 null이거나 표가 짧으면 그 슬롯은
    // 마스크가 없다. UV가 있는 삼각형 메시 원소(BodyShapeElement::triangleUvs)에 맞은 질의가 hit의
    // 물리 재질을 고르는 데 쓴다. 장면이 복사한다.
    Span<const SharedPtr<const TriangleMaterialMask>> triangleMasks;
    // body 번호다(UE InstanceBodyIndex — PhysicsModule 9.4절·13.2절). NoBodyIndex면 컴포넌트
    // body이고, 0 이상이면 번호 body(physics asset 뼈 body·ISM 인스턴스 body)다: 결과 반영이
    // 컴포넌트에 쓰지 않고(뼈 body는 컴포넌트가 end physics에서 읽는다) 질의·접촉 hit의 item이
    // 된다. 만든 뒤에는 PhysicsScene::SetBodyIndex로 바꾼다. NoBodyIndex보다 작으면
    // InvalidArgument다.
    int32 bodyIndex = NoBodyIndex;
    // 그 body의 뼈 이름이다(hit의 boneName — 뼈 body가 아니면 None).
    Name boneName;
    // overlap 결과를 번호 body마다 낼지다(PrimitiveComponent::multiBodyOverlap — UE
    // bMultiBodyOverlap). CreateBody 때 값을 쓴다.
    bool multiBodyOverlap = false;
};

} // namespace rocks
