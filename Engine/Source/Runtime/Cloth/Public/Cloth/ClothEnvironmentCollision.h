#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothEnvironmentBody.h>
#include <Cloth/ClothEnvironmentConvex.h>
#include <Cloth/ClothEnvironmentSettings.h>

// 환경 충돌이다(UE FEnvironmentalCollisions::AppendCollisionDataFromEnvironment의 overlap 뒤 부분 —
// Docs/Design/ClothSimulation 11.7.7절). 질의로 찾은 WorldStatic body의 단순 충돌을 UE Chaos
// implicit과 같은 값으로 바꿔 천 외부 충돌 공간의 외부 목록(ClothSolverFrame::externalCollisions)에
// 붙인다. 질의(천 bounds + padding 상자, WorldStatic)와 body 모으기·정렬은 컴포넌트(CX7) 일이다.
//
// 사용 예:
//   // 형상 원천(메시 자산)마다 한 번: convex 원소마다 캐시
//   ConvexGeometry points(allocator);
//   (void)LoadConvexGeometry(element, package, points);
//   (void)BuildClothEnvironmentConvex(element, points, caches[i]);
//   // 프레임마다 body마다(원천·환경 차례 — 원천 뒤)
//   ClothEnvironmentBody body;
//   body.geometry = &mesh.simpleCollision;
//   body.convexes = Span<const ClothEnvironmentConvex>(caches.Data(), caches.Size());
//   body.complexity = mesh.complexity;
//   body.componentToWorld = staticMeshToWorld;
//   if (auto added = AppendClothEnvironmentCollision(body, clothToWorld, settings, external);
//       !added) { ... }
namespace rocks {

struct CollisionConvex;
struct ConvexGeometry;

// convex 원소 하나의 캐시를 만든다(UE 쿠킹 FConvex). geometry의 점을 element transform으로 굽고
// (transform이 무효면 Warning과 단위 — UE GetCookInfoConvex) float로 좁혀 Chaos convex 면
// (면 합치기·일직선 정점 지우기)을 만든다. hull을 만들 수 없으면 빈 캐시다(Warning). out은 이전
// 내용을 버린다.
//
// 인자:
// - element: body 단순 충돌의 convex 원소다(transform을 읽는다).
// - geometry: 그 원소의 점·index다(LoadConvexGeometry가 검사한 값).
// - out: 캐시다.
//
// 오류: 할당 실패(OutOfMemory)뿐이다. 실패하면 out은 일부만 찬 상태다.
ROCKS_CLOTH_API Result<void> BuildClothEnvironmentConvex(const CollisionConvex& element,
                                                         const ConvexGeometry& geometry,
                                                         ClothEnvironmentConvex& out) noexcept;

// body 하나를 외부 목록 out 끝에 붙인다(11.7.7절). 형상 수(단순 = 원소 수, 복잡 = 삼각형 메시 수,
// complexity 규칙)가 0이거나 settings.maxShapes를 넘으면 아무것도 붙이지 않는다. 원소 차례는 구 →
// 상자 → 캡슐 → 테이퍼드 캡슐(평균 반경 직선 캡슐) → convex이고 실린더·삼각형 메시는 쓰지 않는다.
// 크기는 UE GetFinalScaled로 body scale을 굽고, 구·상자·캡슐 위치는 scale 없는 body transform,
// convex는 scale 있는 body 행렬로 천 외부 충돌 공간(천 컴포넌트에서 scale을 뺀 공간)에 옮긴다. 상자
// 반폭과 convex 평면에는 settings.thickness를 더한다. 붙인 원소의 뼈는 −1이고 연결 번호에는 붙이기
// 전 out의 구 수를 더한다.
//
// 인자:
// - body: 질의 결과 body다.
// - clothComponentToWorld: 천 컴포넌트 → 월드다(scale은 쓰지 않는다).
// - settings: 두께·형상 수 상한이다.
// - out: 외부 목록이다. 구·연결·상자·convex만 늘리고 다른 칸은 건드리지 않는다.
//
// 오류: 두 transform이 IsValid가 아님, convex 캐시 수가 geometry와 다름, 캐시 면 정점 번호가 범위
// 밖, settings.thickness 비유한, settings.maxShapes < 0이면 InvalidArgument, 할당 실패는
// OutOfMemory다. 실패하면 out은 그대로다.
ROCKS_CLOTH_API Result<void> AppendClothEnvironmentCollision(
    const ClothEnvironmentBody& body, const Transform& clothComponentToWorld,
    const ClothEnvironmentSettings& settings, ClothCollisionData& out) noexcept;

// 여러 부분으로 된 body 하나를 out 끝에 붙인다(weld body — UE는 weld 뿌리 actor의 모든 형상을
// 읽는다, 11.7.7절·13.4.8절). 형상 수는 부분마다 센 수(부분마다 자기 complexity 규칙)의 합이고,
// 합이 0이거나 settings.maxShapes를 넘으면 아무것도 붙이지 않는다. 그 밖에는 부분 차례로 body 하나
// 판과 같은 식으로 붙인다(부분마다 자기 componentToWorld). body 하나 판은 부분 하나로 이것과 같다.
//
// 사용 예:
//   ClothEnvironmentBody parts[2];   // 뿌리 원소, weld 자식 원소
//   ...
//   (void)AppendClothEnvironmentCollision(Span<const ClothEnvironmentBody>(parts, 2), clothToWorld,
//                                         settings, external);
//
// 인자: parts는 한 body의 부분들이다(빈 목록이면 아무것도 붙이지 않고 성공). 나머지는 body 하나
// 판과 같다.
//
// 오류: 부분 하나라도 body 하나 판의 검사에 걸리면 InvalidArgument, 할당 실패는 OutOfMemory다.
// 실패하면 out은 그대로다(모든 부분 몫을 되돌린다).
ROCKS_CLOTH_API Result<void> AppendClothEnvironmentCollision(
    Span<const ClothEnvironmentBody> parts, const Transform& clothComponentToWorld,
    const ClothEnvironmentSettings& settings, ClothCollisionData& out) noexcept;

} // namespace rocks
