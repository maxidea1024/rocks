#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Navigation/NavGeometry.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

class World;
struct PhysicsSettings;

// navmesh 입력 형상 수집이다(Docs/Design/Navigation 4.6절 NV2d — UE ExportRigidBodySetup,
// RecastNavMeshGenerator.cpp:787–1021). 결과는 1.3절 입력 규약(월드 cm, 대수 cross(v1 − v0,
// v2 − v0)가 바깥)의 삼각형이다.

// 구·캡슐 분할 수다(UE NumSides 16, NumRings = NumSides / 2 + 1). 원소 하나가 288삼각형이다(극의
// 퇴화 삼각형 포함 — UE와 같다).
inline constexpr uint32 NavExportRoundSides = 16;
inline constexpr uint32 NavExportRoundRings = NavExportRoundSides / 2 + 1;
inline constexpr uint32 NavExportRoundTriangles = NavExportRoundSides * NavExportRoundRings * 2;
// 상자 삼각형 수다(면 6 × 2).
inline constexpr uint32 NavExportBoxTriangles = 12;
// 원기둥 삼각형 수다(Rocks 추가 — 옆면 16 × 2와 두 뚜껑 16 × 2).
inline constexpr uint32 NavExportCylinderTriangles = NavExportRoundSides * 4;

// body 원소 하나를 toWorld(컴포넌트 월드 transform — scale 포함, UE ToMatrixWithScale)로 옮겨
// out 뒤에 삼각형으로 더한다. Box·Sphere·Capsule은 UE 정점 배치·분할 수 그대로이고(감김만 1.3절
// 규약으로 뒤집는다), Cylinder는 16변 옆면과 두 뚜껑, Convex·TriangleMesh는 물리 표면 꺼내기
// (ExtractBodyElementSurface — physics의 쿠킹 형식 규칙)다. toWorld의 scale 곱이 음수(거울)면
// 감김을 한 번 더 뒤집어 바깥을 유지한다.
//
// 더하지 않고 성공하는 원소(UE와 같다): 질의가 없는 collisionEnabled, simpleQuery 거짓
// TriangleMesh(UE는 ComplexAsSimple 메시만 낸다), TaperedCapsule(physics asset 전용), 종류 없음.
//
// 크기는 절댓값이고 캡슐 반경은 반높이를 넘지 않는다(물리 body와 같다).
//
// 오류(Warning을 남긴다 — out은 부르기 전 크기로 돌아간다): 비유한 크기·center·rotation, 월드 점이
// 비유한(비유한 toWorld), index가 uint32를 넘음(InvalidArgument), 표면 꺼내기 오류(그 오류 그대로),
// 할당 실패(OutOfMemory).
//
// 사용 예:
//   NavGeometry geometry;
//   (void)AppendBodyElementTriangles(BodyShapeElement::Box({100.0, 100.0, 10.0}), Transform(),
//                                    physicsSettings, geometry);
ROCKS_NAVIGATION_API Result<void> AppendBodyElementTriangles(const BodyShapeElement& element,
                                                             const Transform& toWorld,
                                                             const PhysicsSettings& physics,
                                                             NavGeometry& out) noexcept;

// World의 등록된 PrimitiveComponent 가운데 내비 관여(IsNavigationRelevant)인 것의 body 형상
// (파괴 요청된 Actor·컴포넌트는 뺀다)
// (BuildBodyGeometry)을 월드 삼각형으로 out 뒤에 더한다. ShapeComponent `dynamicObstacle`은
// 형상을 내지 않는다(UE ShapeComponent.cpp:168–171 — NV3이 area modifier로 낸다). 원소 하나의
// 오류는 Warning 뒤 그 원소만 뺀다(다른 원소·컴포넌트는 계속). 오류: 할당 실패(OutOfMemory — out은
// 더하던 중일 수 있다).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_NAVIGATION_API Result<void> CollectNavGeometry(World& world, const PhysicsSettings& physics,
                                                     NavGeometry& out) noexcept;

// World의 NavMeshBoundsVolume마다 선언 상자의 월드 AABB를 out 뒤에 더한다(UE
// NavigationSystem의 InclusionBounds). 등록되지 않은 상자는 뺀다. 오류: 할당 실패(OutOfMemory).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_NAVIGATION_API Result<void> CollectNavBounds(World& world, Array<Box<double>>& out) noexcept;

} // namespace rocks
