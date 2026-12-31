#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavGeometry.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

class NavCollectWarnings;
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

// components(부른 쪽이 정한 순서 — 색인 질의는 handle 순서)의 navigation 입력을 out 뒤에 더한다
// (CollectNavGeometry와 같은 규칙: NavModifierVolume의 선언 root 상자는 volume modifier, 동적
// 장애물 Shape는 장애물 modifier, 나머지 관여 Primitive는 형상, 등록·관여인 NavRelevantComponent는
// AppendNavigationModifiers가 낸 modifier — 거부되면 낸 것을 되돌리고 Warning 뒤 뺀다, Navigation
// 2.7.1절. 파괴 요청·장부 밖 handle은 건너뛴다). 오류: 할당 실패(OutOfMemory).
//
// 수집 Warning(원소 형상 거부·modifier 거부·모르는 area 이름·32-bit index 초과)은 대상 컴포넌트
// `#slot`을 밝힌다. warnings가 있으면 대상마다 처음 한 번만 남긴다(4.10절 NV4a3b — 증분 빌드는
// 같은 대상을 자주 다시 모은다). warnings는 부른 동안만 빌린다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_NAVIGATION_API Result<void>
CollectNavElements(World& world, const PhysicsSettings& physics, const NavAreaTable& areas,
                   Span<const ObjectHandle> components, NavGeometry& out,
                   NavCollectWarnings* warnings = nullptr) noexcept;

// body 원소 하나를 동적 장애물 area modifier로 out 뒤에 더한다(UE FCompositeNavModifier::
// CreateAreaModifiers — NavigationModifier.cpp:971–1035, Docs/Design/Navigation 4.8절 NV3c).
// toWorld는 컴포넌트 월드 transform이다.
// - Box: 원소 center·rotation을 적용한 컴포넌트 공간 AABB를 toWorld로(UE CalcAABB(Identity)).
// - Capsule: 원기둥(반경 r, 높이 2 × halfHeight — Rocks halfHeight는 반구 포함), transform은
//   아래로 halfHeight · 원소 · 컴포넌트.
// - Sphere: 원기둥(반경 r, 높이 2r), 원소 center 아래로 r · 컴포넌트(UE는 center를 빠뜨린다 — 차이
//   16).
// - Cylinder(Rocks — center가 가운데): 원기둥, 아래로 halfHeight · 원소 · 컴포넌트.
// - Convex: 점(원소 · 컴포넌트). 점 없는 쿠킹 convex는 물리 표면 정점(ExtractBodyElementSurface).
// - TriangleMesh·TaperedCapsule·종류 없음: 더하지 않고 성공(UE와 같다). 질의 충돌 없는 원소도 낸다.
// transform 합성은 UE FTransform 곱(shear 버림)이다. 크기는 절댓값이고 캡슐 반경은 반높이를
// 넘지 않는다. 오류(Warning을 남긴다): 비유한 크기·center·rotation, 모양 도우미 거부
// (InvalidArgument — 3점 미만 Convex·비유한 transform 등), 표면 꺼내기 오류, 할당
// 실패(OutOfMemory).
ROCKS_NAVIGATION_API Result<void> AppendBodyElementModifier(const BodyShapeElement& element,
                                                            const Transform& toWorld,
                                                            const PhysicsSettings& physics,
                                                            uint8 area, NavGeometry& out) noexcept;

// World의 등록된 PrimitiveComponent 가운데 내비 관여(IsNavigationRelevant)인 것의 body 형상
// (BuildBodyGeometry)을 월드 삼각형으로, 동적 장애물 ShapeComponent와 NavModifierVolume을 area
// modifier로 out 뒤에 더한다(파괴 요청된 Actor·컴포넌트는 뺀다).
// - ShapeComponent `dynamicObstacle`은 형상 대신 원소마다 modifier다(UE ShapeComponent.cpp:168–171,
//   AppendBodyElementModifier). area는 `dynamicObstacleArea`(비면 Obstacle).
// - NavModifierVolume은 상자 꼭짓점 8개의 Convex다(area 비면 Null, Default이고 바꾸기 없으면 없음).
// 빌드는 잘못된 modifier 하나로 전체를 거부하므로 빌드 검사 조건을 여기서 먼저 거른다: 모르는
// area 이름(areas에 없음)·Null 바꾸기·LowHeight 바꾸기(효과 없음)·모양 도우미 거부는 Warning 뒤 그
// modifier만 뺀다. 원소 하나의 형상 오류도 Warning 뒤 그 원소만 뺀다. 오류: 할당 실패(OutOfMemory —
// out은 더하던 중일 수 있다).
//
// 요소(컴포넌트)는 handle 순서(ObjectHandleLess)로 낸다(4.10절 NV4a2 — 차이 15).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_NAVIGATION_API Result<void> CollectNavGeometry(World& world, const PhysicsSettings& physics,
                                                     const NavAreaTable& areas,
                                                     NavGeometry& out) noexcept;

// 파괴 요청 아닌 Actor의 컴포넌트 handle을 ObjectHandleLess 순서로 out 뒤에 더한다(4.10절 NV4a2
// 수집 순서 — CollectNavGeometry와 색인 채우기가 같은 목록을 쓴다). skippedLevels에 든 레벨의
// Actor는 뺀다(null이면 모두 더한다). 오류: 할당 실패(OutOfMemory).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_NAVIGATION_API Result<void>
CollectNavComponentHandles(World& world, Array<ObjectHandle>& out,
                           const HashSet<ObjectHandle>* skippedLevels = nullptr) noexcept;

// World의 NavMeshBoundsVolume마다 선언 상자의 월드 AABB를 out 뒤에 더한다(UE
// NavigationSystem의 InclusionBounds). 등록되지 않은 상자와 skippedLevels에 든 레벨의 상자는
// 뺀다. 오류: 할당 실패(OutOfMemory).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_NAVIGATION_API Result<void>
CollectNavBounds(World& world, Array<Box<double>>& out,
                 const HashSet<ObjectHandle>* skippedLevels = nullptr) noexcept;

// level의 Level::actors(배치 펼침 포함 — 실행 중 생성은 뺀다)에 있는 NavMeshBoundsVolume마다 선언
// 상자의 월드 AABB를 out 뒤에 더한다(Docs/Design/Navigation 5.2절 ND16 — 레벨 데이터의 tile
// 고르기). 오류: 이 World의 Level이 아님 StaleHandle, 할당 실패 OutOfMemory.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_NAVIGATION_API Result<void> CollectLevelNavBounds(World& world, ObjectHandle level,
                                                        Array<Box<double>>& out) noexcept;

} // namespace rocks
