#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/TriangleUvData.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
#include <WorldIntegration/Physics/ClothEnvironmentGeometry.h>

// 메시의 충돌 형상을 곡선을 따라 휘는 함수들이다(Docs/Design/EngineRuntime 46.5절 — UE
// USplineMeshComponent::RecreateCollision). 컴포넌트와 쿠커가 같이 쓴다.
namespace rocks {

// 휜 충돌 형상이 가질 수 있는 가장 큰 자리와 크기다(cm, 메시 공간 — 1,000 km). 물리는 형상의
// 부피와 관성을 float로 계산하므로(길이의 다섯제곱) 더 큰 형상은 무한대가 된다.
inline constexpr double MaxBentCollisionCoordinate = 1.0e8;

// elements를 휘어 out 끝에 같은 차례로 더한다. 구와 캡슐은 종류를 지키고 중심·축·크기만 바뀐다.
// 상자와 원기둥은 꼭짓점의 convex가 되고 convex는 점마다 휜다. allowHulls가 거짓이면(실행 중 껍질을
// 만들지 않는 구성) convex가 될 원소를, 점이 없는 convex와 휜 값이 MaxBentCollisionCoordinate를
// 넘는 원소는 언제나 빼고 skipped에 센다. 오류: 할당 실패(out에 일부가 남을 수 있다).
ROCKS_WORLDINTEGRATION_API Result<void>
BendCollisionElements(const SplineMeshCurve& curve, Span<const BodyShapeElement> elements,
                      bool allowHulls, Array<BodyShapeElement>& out, usize& skipped) noexcept;

// 삼각형 메시의 정점을 휜 사본이다. 거울상이 되는 자리(IsMirroredAt)의 삼각형은 순서를 바꿔
// 바깥이 앞면으로 남는다. 자리는 삼각형 중심으로 정한다. 휜 정점이 하나라도
// MaxBentCollisionCoordinate를 넘으면 빈 포인터다. 오류: 할당 실패.
ROCKS_WORLDINTEGRATION_API Result<SharedPtr<TriangleMeshData>>
BendTriangleMesh(const SplineMeshCurve& curve, const TriangleMeshData& mesh,
                 Allocator& allocator) noexcept;

// BendTriangleMesh가 모서리의 차례를 바꾸는 삼각형의 번호를 작은 것부터 out 끝에 더한다. 쿠킹
// 형상만 남는 배포 빌드가 모서리 UV를 맞추는 데 쓴다(Docs/Design/PhysicsModule 14.6절). 오류: 할당
// 실패(out에 일부가 남을 수 있다).
ROCKS_WORLDINTEGRATION_API Result<void> FindMirroredTriangles(const SplineMeshCurve& curve,
                                                              const TriangleMeshData& mesh,
                                                              Array<uint32>& out) noexcept;

// 휜 삼각형 메시의 모서리 UV다. mirrored(FindMirroredTriangles의 번호)의 두 모서리를 바꾼 사본이고,
// mirrored가 비면 source를 나눈다. source가 비면 빈 포인터다. 오류: 번호가 삼각형 수 이상이면
// CorruptData, 할당 실패.
ROCKS_WORLDINTEGRATION_API Result<SharedPtr<const TriangleUvData>>
BendTriangleUvs(const SharedPtr<const TriangleUvData>& source, Span<const uint32> mirrored,
                Allocator& allocator) noexcept;

// 천 환경 형상을 휜 사본이다. 상자는 convex가 되어 원래 convex 뒤에 붙는다. 원기둥은 천 환경 충돌이
// 쓰지 않아 그대로 옮긴다. 휜 값이 MaxBentCollisionCoordinate를 넘는 형상은 뺀다. 오류: 할당 실패.
ROCKS_WORLDINTEGRATION_API Result<SharedPtr<ClothEnvironmentGeometry>>
BendClothEnvironment(const SplineMeshCurve& curve, const ClothEnvironmentGeometry& source,
                     Allocator& allocator) noexcept;

} // namespace rocks
