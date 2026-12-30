#pragma once

#include <Core/Diagnostics/LogCategory.h>
#include <Core/Result.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <WorldIntegration/Physics/ClothEnvironmentGeometry.h>

// 천 환경 몫 읽기·복사 공용 함수다(Docs/Design/ClothSimulation 13.4.7절·13.4.9절 — CXD43·CXD45).
// 정적 메시 로드 사본과 physics asset 로드 사본이 같이 쓴다.
namespace rocks {

class Package;

// source를 out.geometry에 붙이고 convex마다 캐시를 만들어 out.convexes에 붙인다. out은 비어 있어야
// 하고 triangleMeshCount는 호출자가 정한다. package가 있으면 구성과 상관없이 convex 점을 읽어
// 캐시를 만들고(Release 물리는 쿠킹 형상만 쓰지만 천은 점이 필요하다), 없으면 present 거짓
// 캐시다. Release에서 점을 못 읽으면 물리는 그 convex를 쓰므로 실패시키지 않고 Warning("{Source}
// convex element {Index} is not used for cloth: {Error}") 뒤 present 거짓이다.
//
// category·source는 Warning의 범주와 원천 표기("Static mesh"·"Physics asset")다.
//
// 오류: 개발 구성의 convex bulk 손상(LoadConvexGeometry의 오류), 캐시 만들기 오류, 할당 실패.
// 실패하면 out은 채우던 중일 수 있다.
Result<void> ReadClothEnvironmentGeometry(const SimpleCollision& source, const Package* package,
                                          const LogCategory& category, const char* sourceName,
                                          ClothEnvironmentGeometry& out) noexcept;

// source를 target에 깊게 복사한다(형상 사본·convex 캐시·triangleMeshCount — target 할당기로).
// target은 비어 있어야 한다. 오류: 할당 실패(target은 채우던 중일 수 있다).
Result<void> CopyClothEnvironmentGeometry(const ClothEnvironmentGeometry& source,
                                          ClothEnvironmentGeometry& target) noexcept;

} // namespace rocks
