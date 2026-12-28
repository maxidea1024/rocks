#pragma once

#include <Collision/CollisionTypes.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/CookedShape.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/PreparedShape.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/TriangleUvData.h>
#include <World/Physics/BodyGeometryKind.h>

namespace rocks {

// body 형상 원소 수 상한이다(메시 단순 충돌 CollisionMaxElements와 같은 값 — 7.1.21절).
inline constexpr usize BodyGeometryMaxElements = 65535;

// 원소 역할이 body 운동에 따라 바뀌는 규칙이다(Docs/Design/PhysicsModule 7.1.29절 PH6d1b — UE
// ComplexAsSimple 메시). Physics가 body 운동(weld면 루트 body)으로 형상을 만들 때 적용하고 운동이
// Dynamic과 그 밖 사이에서 바뀌면 형상을 다시 만든다.
enum class BodyElementMotionRule : uint8 {
    // 운동과 관계없이 원소 값 그대로다.
    None = 0,
    // Dynamic body에서만 쓴다. 그 밖에서는 질의·시뮬레이션·질량에 들지 않는다(ComplexAsSimple
    // 메시의 단순 형상 — Jolt 메시를 동적 body에서 시뮬레이션하지 않으므로 대신 시뮬레이션한다).
    DynamicOnly = 1,
    // Dynamic body에서는 단순 역할이 없다(ComplexAsSimple 삼각형 메시).
    NoSimpleWhenDynamic = 2
};

// body 형상 원소 하나다(UE FKShapeElem — Docs/Design/PhysicsModule 7.1.21절). 값은 scale 전 cm이고
// 컴포넌트 공간이다. scale은 Physics가 UE GetFinalScaled 규칙으로 원소마다 굽는다.
// - Box: halfExtent(원소 축별 반폭).
// - Sphere: radius.
// - Capsule: radius와 halfHeight(**반구 포함** — UE CapsuleHalfHeight, FKSphylElem은 Length/2 +
//   Radius), 축은 원소 +Z.
// - TaperedCapsule: radius(+Z 끝 — UE Radius0), radius1(−Z 끝 — UE Radius1), halfHeight((Length +
//   Radius0 + Radius1)/2 — 반구 포함), 축은 원소 +Z.
// - Cylinder: radius와 halfHeight(끝면 중심 사이 거리의 절반 — 반구 없음), 축은 원소 +Z. Rocks
//   추가다(CylinderShape 4.5절 CY2).
// - Convex: convex(원소 공간 점 — 7.1.27절). center·rotation은 점에 먼저 적용한다(메시 경로는
//   0·단위 — 점이 이미 메시 공간이다).
// - TriangleMesh: triangles(원소 공간 정점·삼각형 — 7.1.29절). center·rotation은 점에 먼저
//   적용한다.
// - Heightfield: heightfield(PhysicsModule 12장 PH13 — 정사각 높이 격자, 칸 재질·구멍). center는
//   원소 원점이고 rotation은 단위여야 한다. Static body만 받는다. 질량에 들지 않고 양면이다.
// - Convex·TriangleMesh·Heightfield는 cooked(쿠킹 형상 — 7.1.30절 PH6e3a·12.5절 PH13d)를 함께
//   또는 홀로 가질 수 있다. 형식이 장면 값과 맞으면 물리가 복원해 쓰고(점·삼각형·표본은 보지
//   않는다), 다르면 원인 Warning 뒤 개발 구성은 소스로 만들고 Release·소스 없음은 거부한다. 쿠킹
//   원소는 center 0·rotation 단위여야 한다(메시 경로).
//
// 질의 역할(simpleQuery·complexQuery — 7.1.29절, UE 형상 SimpleCollision·ComplexCollision 마커):
// 단순 질의(traceComplex 거짓)는 simpleQuery, complex 질의는 complexQuery인 원소만 맞는다. 기본은
// 둘 다 참이다(UE Shape 컴포넌트의 SimpleAsComplex). 메시 컴포넌트가 complexity로 정한다.
// motionRule이 None이 아니면 body 운동에 따라 역할이 바뀐다(BodyElementMotionRule).
//
// 사용 예:
//   BodyShapeElement box = BodyShapeElement::Box(Vec3d(50.0, 50.0, 10.0));
//   box.center = Vec3d(0.0, 0.0, 20.0);
//   box.collisionEnabled = CollisionEnabled::QueryOnly;
struct BodyShapeElement {
    BodyGeometryKind kind = BodyGeometryKind::None;
    Vec3d center = Vec3d::Zero();
    Quatd rotation = Quatd::Identity();
    Vec3d halfExtent = Vec3d::Zero();
    double radius = 0.0;
    double radius1 = 0.0;
    double halfHeight = 0.0;
    // 원소의 충돌 켬이다(body 값과 교집합 — UE FKShapeElem::CollisionEnabled).
    CollisionEnabled collisionEnabled = CollisionEnabled::QueryAndPhysics;
    // 질량에 넣을지다(UE FKShapeElem::bContributeToMass).
    bool contributeToMass = true;
    // Convex의 점이다(공유 — 바꾸지 않는다). 다른 종류는 비어 있다.
    SharedPtr<ConvexHullPoints> convex;
    // TriangleMesh의 정점·삼각형이다(공유 — 바꾸지 않는다). 다른 종류는 비어 있다.
    SharedPtr<TriangleMeshData> triangles;
    // TriangleMesh의 모서리 UV다(공유 — 바꾸지 않는다, PhysicsModule 14.6절). 메시가 물리 재질
    // 마스크를 쓰지 않고 물리 설정 supportUvFromHitResults도 꺼져 있으면 비어 있다. 형상을 바꾸지
    // 않으므로 공유 형상을 나누는 데는 쓰지 않는다.
    SharedPtr<const TriangleUvData> triangleUvs;
    // Heightfield의 표본·칸 재질이다(공유 — 바꾸지 않는다). 다른 종류는 비어 있다.
    SharedPtr<HeightfieldData> heightfield;
    // Convex·TriangleMesh·Heightfield의 쿠킹 형상이다(공유 — 바꾸지 않는다, 위 설명). 없으면 비어
    // 있다.
    SharedPtr<CookedShape> cooked;
    // 질의 역할이다(위 설명).
    bool simpleQuery = true;
    bool complexQuery = true;
    // 운동에 따른 역할 규칙이다(위 설명).
    BodyElementMotionRule motionRule = BodyElementMotionRule::None;
    // 삼각형 메시를 양면으로 다룬다(UE BodySetup bDoubleSidedGeometry — 7.1.29절 PH6d2). 거짓이면
    // ray와 길이 있는 sweep이 뒷면 삼각형을 건너뛴다. 다른 종류는 뜻이 없다.
    bool doubleSided = false;
    // 정점이 실행 중 바뀌는 삼각형 메시다(PhysicsModule 9.9.1절 PH9e2b1 — 스킨 메시 per-poly 충돌,
    // UE UpdateTriMeshVertices). TriangleMesh·쿠킹 없음만 받는다(아니면 body 거부·Warning).
    // Release에서도 실행 중 만들고, 공유 형상 캐시에 넣지 않는다. 삼각형 집합은 원소 값 그대로이고
    // 정점은 PhysicsScene::ReplaceDeformableVertices로 바꾼다. 퇴화·거부 Warning은 처음 만들 때만
    // 낸다(다시 만들 때 그 자세에서 퇴화한 삼각형은 조용히 빠진다 — Jolt 메시는 퇴화 삼각형을
    // 받지 않는다).
    bool deformable = false;
    // Convex의 점을 실행 중에 만들었다(DynamicMesh 2.2절 — 절차 메시의 볼록 충돌). 쿠킹할 기회가
    // 없었으므로 Release에서도 hull을 만든다. 쿠킹 형상이 없는 Convex만 받는다(아니면 body
    // 거부·Warning). 에셋에서 읽은 점에는 켜지 않는다: Release에서 쿠킹이 빠진 것이 드러나야 한다.
    bool runtimeSource = false;
    // PrepareBodyShape가 미리 만든 형상이다. runtimeSource나 deformable 원소만 받는다(아니면 body
    // 거부·Warning). 원소의 소스·변환과 body의 scale이 만들 때와 같으면 그대로 쓰고, 다르면 소스로
    // 다시 만든다. 결과 형상은 어느 쪽이든 같다.
    SharedPtr<PreparedShape> prepared;

    static BodyShapeElement Box(const Vec3d& halfExtent) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::Box;
        element.halfExtent = halfExtent;
        return element;
    }

    static BodyShapeElement Sphere(double radius) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::Sphere;
        element.radius = radius;
        return element;
    }

    static BodyShapeElement Capsule(double radius, double halfHeight) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::Capsule;
        element.radius = radius;
        element.halfHeight = halfHeight;
        return element;
    }

    static BodyShapeElement TaperedCapsule(double radius0, double radius1,
                                           double halfHeight) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::TaperedCapsule;
        element.radius = radius0;
        element.radius1 = radius1;
        element.halfHeight = halfHeight;
        return element;
    }

    static BodyShapeElement Cylinder(double radius, double halfHeight) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::Cylinder;
        element.radius = radius;
        element.halfHeight = halfHeight;
        return element;
    }

    static BodyShapeElement Convex(SharedPtr<ConvexHullPoints> points) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::Convex;
        element.convex = Move(points);
        return element;
    }

    // 실행 중에 만든 점의 hull 원소다(runtimeSource 설명).
    static BodyShapeElement RuntimeConvex(SharedPtr<ConvexHullPoints> points) noexcept {
        BodyShapeElement element = Convex(Move(points));
        element.runtimeSource = true;
        return element;
    }

    static BodyShapeElement TriangleMesh(SharedPtr<TriangleMeshData> mesh) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::TriangleMesh;
        element.triangles = Move(mesh);
        return element;
    }

    static BodyShapeElement Heightfield(SharedPtr<HeightfieldData> data) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::Heightfield;
        element.heightfield = Move(data);
        return element;
    }

    // 정점이 바뀌는 삼각형 메시 원소다(deformable 설명).
    static BodyShapeElement DeformableTriangleMesh(SharedPtr<TriangleMeshData> mesh) noexcept {
        BodyShapeElement element = TriangleMesh(Move(mesh));
        element.deformable = true;
        return element;
    }

    // 쿠킹 형상만 가진 hull·삼각형 메시·heightfield 원소다(7.1.30절 PH6e3a·12.5절 PH13d — Release
    // 로드 경로).
    static BodyShapeElement CookedConvex(SharedPtr<CookedShape> shape) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::Convex;
        element.cooked = Move(shape);
        return element;
    }

    static BodyShapeElement CookedTriangleMesh(SharedPtr<CookedShape> shape) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::TriangleMesh;
        element.cooked = Move(shape);
        return element;
    }

    static BodyShapeElement CookedHeightfield(SharedPtr<CookedShape> shape) noexcept {
        BodyShapeElement element;
        element.kind = BodyGeometryKind::Heightfield;
        element.cooked = Move(shape);
        return element;
    }
};

} // namespace rocks
