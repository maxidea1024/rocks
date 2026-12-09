#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/CookedShape.h>

// 단순 충돌(SimpleCollision)을 body 형상 원소로 바꾸는 공용 읽기다(Docs/Design/PhysicsModule
// 7.1.26·7.1.30절, 9.3절 — 정적 메시 로드 사본과 physics asset 로드 사본이 같이 쓴다).
namespace rocks {

// 형상 공통 값을 원소에 옮긴다(UE FKShapeElem — 7.1.26절).
template <class Shape>
BodyShapeElement WithShapeFlags(BodyShapeElement element, const Shape& shape) noexcept {
    element.collisionEnabled = shape.collisionEnabled;
    element.contributeToMass = shape.contributeToMass;
    return element;
}

// Release 구성(UE Shipping)은 실행 중 convex hull을 만들지 않는다(계획 16.4절 — 쿠킹 형상이 없는
// convex는 미룬다, 7.1.27·7.1.30절).
inline constexpr bool RuntimeConvexHulls = !ROCKS_BUILD_RELEASE;

// collision을 원소로 바꿔 out 뒤에 붙인다(UE CreateGeometry 순서 — 구·상자·캡슐·테이퍼드 캡슐·
// 원기둥·convex, ChaosInterfaceUtils.cpp:137–296). 원소는 collision 좌표계(메시·뼈 공간 cm,
// scale 전)다.
//
// cookedConvexes는 convex마다 쿠킹 형상이다(비면 쿠킹 형상 없음 — 크기는 0이거나 convex 수,
// null 원소는 그 convex에 쿠킹 형상이 없다는 뜻). 쿠킹 형상이 있는 convex는 형상을 붙이고(개발
// 구성은 점도 함께 — 불일치 대체 원천), 없는 convex는 개발 구성에서 package bulk의 점으로 만들고
// Release에서 미룬다(deferredConvexes에 센다).
//
// category·source는 Warning의 범주와 원천 표기("Static mesh"·"Physics asset")다.
//
// 오류: cookedConvexes 크기가 0도 convex 수도 아님(InvalidArgument), 점을 읽을 convex가 있는데
// package가 null(InvalidArgument), convex bulk 손상(LoadConvexGeometry의 오류 — Warning),
// 할당 실패. 실패하면 out에 일부 원소가 붙어 있을 수 있다(호출자가 사본을 버린다).
Result<void> ReadSimpleCollisionElements(const SimpleCollision& collision,
                                         Span<const SharedPtr<CookedShape>> cookedConvexes,
                                         const Package* package, const LogCategory& category,
                                         const char* source, Array<BodyShapeElement>& out,
                                         usize& deferredConvexes) noexcept;

} // namespace rocks
