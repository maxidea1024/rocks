#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Collision/CookedShapeFormat.h>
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

// 쿠킹 형상 bulk 하나를 읽어 CookedShape(형식 = format, byte 사본, 해시 = ref 해시)로 만든다
// (Docs/Design/PhysicsModule 7.1.30절 PH6e3b·9.9.3절 PH9e4). what·index는 Warning 표기("convex"·
// "triangle mesh"와 번호)이고 materialSlots는 쿠킹 삼각형 메시의 슬롯 표다(7.1.32절). 오류: bulk
// 읽기 실패(그 오류 — Warning), 할당 실패.
Result<SharedPtr<CookedShape>>
ReadCookedShapeBulk(const CookedShapeFormat& format, const BulkDataRef& ref, const Package& package,
                    Allocator& allocator, const LogCategory& category, const char* source,
                    const char* what, usize index, Span<const uint16> materialSlots = {}) noexcept;

// convex마다 쿠킹 hull을 읽어 out을 refs 크기로 채운다(빈 ref는 null —
// ReadSimpleCollisionElements의 cookedConvexes 인자). 호출자가 형식이 있고 refs 수가 convex 수와
// 같음을 확인한 뒤 부른다(정적 메시 로드·physics asset 검증). 오류: 읽을 ref가 있는데 package가
// null(InvalidArgument), ReadCookedShapeBulk의 오류. 실패하면 out은 채우던 중일 수 있다.
Result<void> ReadCookedConvexShapes(const CookedShapeFormat& format, Span<const BulkDataRef> refs,
                                    const Package* package, Allocator& allocator,
                                    const LogCategory& category, const char* source,
                                    Array<SharedPtr<CookedShape>>& out) noexcept;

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
