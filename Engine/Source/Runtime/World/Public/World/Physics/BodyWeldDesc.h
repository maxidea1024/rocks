#pragma once

#include <Collision/BodySettings.h>
#include <Collision/CollisionResponses.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>
#include <Collision/BodyMaterial.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/TriangleMaterialMask.h>

namespace rocks {

// 한 body의 부분(루트 + weld 자식) 수 상한이다(잎 형상 user data의 부분 번호 16 bit — 7.1.22절).
inline constexpr usize BodyWeldMaxParts = 65535;

// 루트 body에 합칠(weld) 자식 하나다(UE FBodyInstance::Weld — Docs/Design/PhysicsModule 7.1.22절).
// geometry는 자식 컴포넌트 공간의 scale 전 원소이고 WeldBody 호출 동안만 읽는다.
//
// 사용 예:
//   BodyWeldDesc weld;
//   weld.component = child.Handle();
//   weld.actor = child.GetOwner();
//   weld.geometry = childGeometry.View();
//   weld.relative = childWorld.GetRelativeTransform(rootWorld);   // scale 포함
//   weld.collisionEnabled = CollisionEnabled::QueryAndPhysics;
//   scene.WeldBody(rootBody, weld);
struct BodyWeldDesc {
    ObjectHandle component;
    ObjectHandle actor;
    Span<const BodyShapeElement> geometry;
    // 자식 월드 transform의 루트 월드 기준 상대 transform이다(scale 포함 — UE
    // TheirTM.GetRelativeTransform(MyTM)).
    Transform relative;
    // 자식의 실효 충돌이다(UE가 원래 body 값으로 형상 filter data를 만든다 — 7.1.24절): 충돌
    // 켬(원소 값과 교집합), object type, 응답.
    CollisionEnabled collisionEnabled = CollisionEnabled::QueryAndPhysics;
    CollisionChannel objectType = CollisionChannel::WorldStatic;
    CollisionResponses responses;
    // 자식 body 값이다(질량 칸 — UE는 weld body의 질량을 원래 body별로 계산해 합친다 — 와 접촉 알림
    // 표지). nullptr이면 기본값이다. WeldBody 호출 동안만 읽는다.
    const BodySettings* settings = nullptr;
    // 자식 물리 재질 값이다(7.1.31절 PH7a1 — 부분 재질: 밀도·질량 거듭제곱·접촉).
    BodyMaterial material;
    // 이 부분 삼각형 메시 원소의 슬롯별 재질 표다(BodyCreateDesc::triangleMaterials와 같다).
    Span<const BodyMaterial> triangleMaterials;
    // 이 부분의 슬롯별 물리 재질 마스크 표다(BodyCreateDesc::triangleMasks와 같다).
    Span<const SharedPtr<const TriangleMaterialMask>> triangleMasks;
};

} // namespace rocks
