// Physics 모듈 PH12a 장면 시험이다(Docs/Design/PhysicsModule 11.2.7절 1–6): 대상 body 질의
// TraceAgainstBody(line·sweep)·ComputePenetration(부분)·DistanceToBody의 결과 값, 응답 무시, weld
// 부분, 원소 역할, 오류 경로. Jolt 장면을 직접 만들므로 Monolithic 시험(EngineTests)에서만 돈다
// (BuildTargets 3.8절 BD29 시험 실행 파일 예외).
#include "../Private/JoltPhysicsScene.h"

#include <Collision/BodyMaterial.h>
#include <Collision/CollisionShape.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyPointDistance.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/BodyWeldDesc.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MtdResult.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>

using namespace rocks;
namespace physics_component_query_tests_file {

namespace {

constexpr uint32 TestMaxBodies = 32;
constexpr uint32 TestMaxBodyPairs = 128;
constexpr uint32 TestMaxContactConstraints = 128;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;

constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
// 컴포넌트·Actor 표지(slot 값)다 — body 칸과 겹치지 않게 큰 값을 쓴다.
constexpr uint32 TargetComponentSlot = 100;
constexpr uint32 ChildComponentSlot = 101;
constexpr uint32 BlockerComponentSlot = 102;
constexpr uint32 TargetActorSlot = 200;
constexpr uint32 BlockerActorSlot = 202;

// 표적 상자(반폭 10, 원점)와 +X에서 −X로 쏘는 trace(길이 200)다.
constexpr double BoxHalf = 10.0;
constexpr double TraceReach = 100.0;
constexpr double LineHitTime = (TraceReach - BoxHalf) / (2.0 * TraceReach);
// 빗나가는 trace의 y다.
constexpr double MissOffset = 50.0;
// KindaSmallNumber(1e-4)보다 짧은 길이다.
constexpr double TinyLength = 5.0e-5;

// 응답 시험: 표적과 trace 시작 사이의 가로막는 상자 중심 x다.
constexpr double BlockerX = 50.0;
constexpr double BlockerHalf = 5.0;

// weld 시험: 자식 상자가 루트 위 z = 50에 있다. 위 점은 z = 100이다.
constexpr double ChildOffset = 50.0;
constexpr double AboveZ = 100.0;
constexpr double ProbeRadius = 20.0;

// 역할 시험: 단순 역할 원소(원점)와 complex 역할 원소(z = 50)다.
constexpr double ComplexElementZ = 50.0;
constexpr double DownTraceStartZ = 200.0;

// sweep 시험: 반경 5 구가 상자 면 x = 10에 닿는 중심 x = 15다.
constexpr double SweepRadius = 5.0;
constexpr double SweepHitTime = (TraceReach - BoxHalf - SweepRadius) / (2.0 * TraceReach);
// 시작 겹침: 반경 20 구가 x = 25에서 5 cm 박힌다.
constexpr double OverlapX = 25.0;
constexpr double OverlapDepth = BoxHalf + ProbeRadius - OverlapX;

// 거리 시험: 상자 밖 점 (30, 20, 0)의 최근접점은 (10, 10, 0)이다.
constexpr double OutsideX = 30.0;
constexpr double OutsideY = 20.0;
constexpr double InsideOffset = 3.0;
constexpr double CapsuleRadius = 5.0;
constexpr double CapsuleHalfHeight = 20.0;
constexpr double FarPointX = 40.0;

constexpr double TimeTolerance = 1.0e-3;
// Jolt float·GJK 허용 오차(cm)다.
constexpr double DistanceTolerance = 0.05;
constexpr double NormalTolerance = 1.0e-3;
constexpr double DepthTolerance = 0.05;

constexpr AssetId SurfaceAsset{Guid{0x50484332514d4154ull, 1}};
constexpr uint8 SurfaceKind = 4;
// 실행 중 메시 형상을 만드는 구성인지다(7.1.29절 — Release는 거부).
constexpr bool RuntimeMeshShapes = ROCKS_BUILD_RELEASE == 0;

PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = TestMaxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

bool Near(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool NearVec(const Vec3d& value, const Vec3d& expected, double tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

ObjectHandle Handle(uint32 slot) noexcept {
    return ObjectHandle{FakeRegistry, slot, FakeGeneration};
}

Allocator& MeshAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// x = 100 평면의 삼각형 하나다.
SharedPtr<TriangleMeshData> OneTriangle() noexcept {
    constexpr double PlaneX = 100.0;
    constexpr double Edge = 10.0;
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(MeshAllocator(), MeshAllocator());
    if (!mesh) {
        return {};
    }

    TriangleMeshData& data = *mesh.Value();
    const bool filled = data.vertices.TryPushBack(Vec3d(PlaneX, Edge, 0.0)).IsOk() &&
                        data.vertices.TryPushBack(Vec3d(PlaneX, 0.0, 0.0)).IsOk() &&
                        data.vertices.TryPushBack(Vec3d(PlaneX, 0.0, Edge)).IsOk() &&
                        data.indices.TryPushBack(0u).IsOk() &&
                        data.indices.TryPushBack(1u).IsOk() && data.indices.TryPushBack(2u).IsOk();
    return filled ? Move(mesh.Value()) : SharedPtr<TriangleMeshData>{};
}

struct QueryScene {
    QueryScene() noexcept {
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
        }
    }

    // 정적 body를 at에 만든다. responses는 body 응답이다(기본 모두 Block).
    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements, ObjectHandle component,
                          ObjectHandle actor, const Vec3d& at,
                          const CollisionResponses& responses = CollisionResponses{}) noexcept {
        BodyCreateDesc desc;
        desc.component = component;
        desc.actor = actor;
        desc.geometry = elements;
        desc.worldTransform.translation = at;
        desc.motion = BodyMotion::Static;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.collision.responses = responses;
        desc.settings = &settings;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    // 원점의 표적 상자(반폭 BoxHalf)다.
    PhysicsBodyHandle Target(const CollisionResponses& responses = CollisionResponses{}) noexcept {
        const BodyShapeElement box = BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        return Add(Span<const BodyShapeElement>(&box, 1), Handle(TargetComponentSlot),
                   Handle(TargetActorSlot), Vec3d::Zero(), responses);
    }

    Result<bool> Line(PhysicsBodyHandle body, ObjectHandle part, const Vec3d& start,
                      const Vec3d& end, HitResult& out,
                      const QueryParams& params = QueryParams{}) const noexcept {
        return scene->TraceAgainstBody(body, part, start, end, Quatd::Identity(), CollisionShape{},
                                       params, out);
    }

    Result<bool> Sweep(PhysicsBodyHandle body, const Vec3d& start, const Vec3d& end,
                       const CollisionShape& shape, HitResult& out,
                       const QueryParams& params = QueryParams{}) const noexcept {
        return scene->TraceAgainstBody(body, ObjectHandle{}, start, end, Quatd::Identity(), shape,
                                       params, out);
    }

    SystemAllocator allocator;
    BodySettings settings{allocator};
    UniquePtr<physics::JoltPhysicsScene> scene;
};

bool Hit(const Result<bool>& traced) noexcept {
    return traced && traced.Value();
}

bool Missed(const Result<bool>& traced) noexcept {
    return traced && !traced.Value();
}

} // namespace

// line: +X에서 상자를 맞히는 time·위치·법선, 대상 질의라 blockingHit는 거짓이다. 빗나감·아주 짧은
// 선은 거짓이고, 시작이 안이면 시작 겹침(점 = 시작, 법선 = −trace 방향)이다. 옛 세대·0 회전 sweep·
// 비유한 값은 오류다.
TEST(PhysicsComponentQuery_LineAgainstBody) {
    QueryScene scene;
    REQUIRE(scene.scene);
    const PhysicsBodyHandle body = scene.Target();
    REQUIRE(!body.IsNull());

    HitResult hit;
    REQUIRE(
        Hit(scene.Line(body, {}, Vec3d(TraceReach, 0.0, 0.0), Vec3d(-TraceReach, 0.0, 0.0), hit)));
    CHECK(Near(hit.time, LineHitTime, TimeTolerance));
    CHECK(NearVec(hit.impactPoint, Vec3d(BoxHalf, 0.0, 0.0), DistanceTolerance));
    CHECK(NearVec(hit.impactNormal, Vec3d(1.0, 0.0, 0.0), NormalTolerance));
    CHECK(!hit.blockingHit);
    CHECK(!hit.startPenetrating);
    CHECK(hit.component == Handle(TargetComponentSlot));
    CHECK(hit.actor == Handle(TargetActorSlot));
    CHECK(hit.traceStart == Vec3d(TraceReach, 0.0, 0.0));
    CHECK(hit.traceEnd == Vec3d(-TraceReach, 0.0, 0.0));

    HitResult miss;
    CHECK(Missed(scene.Line(body, {}, Vec3d(TraceReach, MissOffset, 0.0),
                            Vec3d(-TraceReach, MissOffset, 0.0), miss)));
    CHECK(miss.component.IsNull());
    CHECK(miss.traceStart == Vec3d(TraceReach, MissOffset, 0.0));

    HitResult tiny;
    CHECK(Missed(scene.Line(body, {}, Vec3d::Zero(), Vec3d(TinyLength, 0.0, 0.0), tiny)));

    HitResult inside;
    REQUIRE(Hit(scene.Line(body, {}, Vec3d::Zero(), Vec3d(TraceReach, 0.0, 0.0), inside)));
    CHECK(inside.startPenetrating);
    CHECK(inside.time == 0.0);
    CHECK(NearVec(inside.impactPoint, Vec3d::Zero(), DistanceTolerance));
    CHECK(NearVec(inside.impactNormal, Vec3d(-1.0, 0.0, 0.0), NormalTolerance));

    HitResult rejected;
    CHECK(scene
              .Line(PhysicsBodyHandle{body.index, body.generation + 1}, {}, Vec3d::Zero(),
                    Vec3d(TraceReach, 0.0, 0.0), rejected)
              .Error() == ErrorCode::StaleHandle);
    CHECK(scene
              .Line(body, Handle(ChildComponentSlot), Vec3d::Zero(), Vec3d(TraceReach, 0.0, 0.0),
                    rejected)
              .Error() == ErrorCode::StaleHandle);
    const double infinity = platform::PlatformMath::Infinity<double>();
    CHECK(scene.Line(body, {}, Vec3d(infinity, 0.0, 0.0), Vec3d::Zero(), rejected).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.scene
              ->TraceAgainstBody(body, {}, Vec3d(TraceReach, 0.0, 0.0), Vec3d::Zero(),
                                 Quatd(0.0, 0.0, 0.0, 0.0), CollisionShape::Sphere(SweepRadius),
                                 QueryParams{}, rejected)
              .Error() == ErrorCode::InvalidArgument);
}

// 응답 무시(UE BuildOverlapAll): 모든 채널을 Ignore하는 body도 맞는다. 다른 body가 trace 사이에
// 있어도 대상만 본다.
TEST(PhysicsComponentQuery_IgnoresResponsesAndOtherBodies) {
    QueryScene scene;
    REQUIRE(scene.scene);
    const PhysicsBodyHandle body = scene.Target(CollisionResponses(CollisionResponse::Ignore));
    REQUIRE(!body.IsNull());
    const BodyShapeElement blocker =
        BodyShapeElement::Box(Vec3d(BlockerHalf, BlockerHalf, BlockerHalf));
    REQUIRE(!scene
                 .Add(Span<const BodyShapeElement>(&blocker, 1), Handle(BlockerComponentSlot),
                      Handle(BlockerActorSlot), Vec3d(BlockerX, 0.0, 0.0))
                 .IsNull());

    HitResult hit;
    REQUIRE(
        Hit(scene.Line(body, {}, Vec3d(TraceReach, 0.0, 0.0), Vec3d(-TraceReach, 0.0, 0.0), hit)));
    CHECK(hit.component == Handle(TargetComponentSlot));
    CHECK(Near(hit.impactPoint.x, BoxHalf, DistanceTolerance));
    MtdResult mtd;
    CHECK(Hit(scene.scene->ComputePenetration(body, {}, CollisionShape::Sphere(ProbeRadius),
                                              Vec3d(OverlapX, 0.0, 0.0), Quatd::Identity(), mtd)));
}

// weld: 루트 부분 질의는 루트 원소만, 자식 부분 질의는 자식 원소만 본다(UE IsShapeBoundToBody).
TEST(PhysicsComponentQuery_WeldPartsSeparate) {
    QueryScene scene;
    REQUIRE(scene.scene);
    const PhysicsBodyHandle root = scene.Target();
    REQUIRE(!root.IsNull());
    const BodyShapeElement box = BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf));
    BodyWeldDesc weld;
    weld.component = Handle(ChildComponentSlot);
    weld.actor = Handle(TargetActorSlot);
    weld.geometry = Span<const BodyShapeElement>(&box, 1);
    weld.relative.translation = Vec3d(0.0, 0.0, ChildOffset);
    REQUIRE(scene.scene->WeldBody(root, weld));
    const ObjectHandle child = Handle(ChildComponentSlot);

    const Vec3d above(0.0, 0.0, AboveZ);
    const Vec3d below(0.0, 0.0, -AboveZ);
    HitResult rootHit;
    REQUIRE(Hit(scene.Line(root, {}, above, below, rootHit)));
    CHECK(rootHit.component == Handle(TargetComponentSlot));
    CHECK(Near(rootHit.impactPoint.z, BoxHalf, DistanceTolerance));
    HitResult childHit;
    REQUIRE(Hit(scene.Line(root, child, above, below, childHit)));
    CHECK(childHit.component == child);
    CHECK(Near(childHit.impactPoint.z, ChildOffset + BoxHalf, DistanceTolerance));
    // 루트 아래에서 위로 쏘면 자식 부분은 루트를 지나 자식 아랫면에 닿는다.
    HitResult upward;
    REQUIRE(Hit(scene.Line(root, child, below, above, upward)));
    CHECK(Near(upward.impactPoint.z, ChildOffset - BoxHalf, DistanceTolerance));

    BodyPointDistance rootDistance;
    REQUIRE(Hit(scene.scene->DistanceToBody(root, {}, above, rootDistance)));
    CHECK(NearVec(rootDistance.closestPoint, Vec3d(0.0, 0.0, BoxHalf), DistanceTolerance));
    BodyPointDistance childDistance;
    REQUIRE(Hit(scene.scene->DistanceToBody(root, child, above, childDistance)));
    CHECK(NearVec(childDistance.closestPoint, Vec3d(0.0, 0.0, ChildOffset + BoxHalf),
                  DistanceTolerance));
    const double childGap = AboveZ - ChildOffset - BoxHalf;
    CHECK(Near(childDistance.squaredDistance, childGap * childGap, DistanceTolerance * childGap));

    // 자식 자리의 구는 자식 부분만 겹친다.
    const CollisionShape probe = CollisionShape::Sphere(ProbeRadius * 0.5);
    const Vec3d atChild(0.0, 0.0, ChildOffset);
    MtdResult mtd;
    CHECK(
        Missed(scene.scene->ComputePenetration(root, {}, probe, atChild, Quatd::Identity(), mtd)));
    CHECK(
        Hit(scene.scene->ComputePenetration(root, child, probe, atChild, Quatd::Identity(), mtd)));
    CHECK(mtd.distance > 0.0);
    // 이 body의 부분이 아닌 컴포넌트는 StaleHandle이다(11.2.1절).
    CHECK(scene.scene
              ->ComputePenetration(root, Handle(BlockerComponentSlot), probe, atChild,
                                   Quatd::Identity(), mtd)
              .Error() == ErrorCode::StaleHandle);
}

// 원소 역할: 단순 질의는 단순 역할 원소, traceComplex는 complex 역할 원소만 맞는다.
TEST(PhysicsComponentQuery_ElementRoles) {
    QueryScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement elements[2] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf)),
                                    BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    elements[0].complexQuery = false;
    elements[1].center = Vec3d(0.0, 0.0, ComplexElementZ);
    elements[1].simpleQuery = false;
    const PhysicsBodyHandle body =
        scene.Add(Span<const BodyShapeElement>(elements, 2), Handle(TargetComponentSlot),
                  Handle(TargetActorSlot), Vec3d::Zero());
    REQUIRE(!body.IsNull());

    const Vec3d start(0.0, 0.0, DownTraceStartZ);
    const Vec3d end(0.0, 0.0, -DownTraceStartZ);
    HitResult simple;
    REQUIRE(Hit(scene.Line(body, {}, start, end, simple)));
    CHECK(Near(simple.impactPoint.z, BoxHalf, DistanceTolerance));
    CHECK(simple.elementIndex == 0);
    QueryParams complex;
    complex.traceComplex = true;
    HitResult complexHit;
    REQUIRE(Hit(scene.Line(body, {}, start, end, complexHit, complex)));
    CHECK(Near(complexHit.impactPoint.z, ComplexElementZ + BoxHalf, DistanceTolerance));
    CHECK(complexHit.elementIndex == 1);

    // overlap(ComputePenetration)은 단순 역할이다: complex 원소 자리의 구는 겹치지 않는다.
    MtdResult mtd;
    CHECK(Missed(scene.scene->ComputePenetration(body, {}, CollisionShape::Sphere(SweepRadius),
                                                 Vec3d(0.0, 0.0, ComplexElementZ),
                                                 Quatd::Identity(), mtd)));
}

// sweep: 구가 상자를 맞히는 time·법선, 크기 0 형상은 line, 길이 0은 시작 겹침(MTD 법선·깊이).
// 재질은 line trace만 채운다(UE SweepComponent는 재질을 채우지 않는다).
TEST(PhysicsComponentQuery_SweepAgainstBody) {
    QueryScene scene;
    REQUIRE(scene.scene);
    const PhysicsBodyHandle body = scene.Target();
    REQUIRE(!body.IsNull());
    BodyMaterial material;
    material.source = SurfaceAsset;
    material.surfaceType = SurfaceKind;
    scene.scene->SetBodyMaterial(body, Handle(TargetComponentSlot), material);

    const Vec3d start(TraceReach, 0.0, 0.0);
    const Vec3d end(-TraceReach, 0.0, 0.0);
    QueryParams withMaterial;
    withMaterial.returnPhysicalMaterial = true;
    HitResult hit;
    REQUIRE(
        Hit(scene.Sweep(body, start, end, CollisionShape::Sphere(SweepRadius), hit, withMaterial)));
    CHECK(Near(hit.time, SweepHitTime, TimeTolerance));
    CHECK(NearVec(hit.impactNormal, Vec3d(1.0, 0.0, 0.0), NormalTolerance));
    CHECK(NearVec(hit.impactPoint, Vec3d(BoxHalf, 0.0, 0.0), DistanceTolerance));
    CHECK(NearVec(hit.location, Vec3d(BoxHalf + SweepRadius, 0.0, 0.0), DistanceTolerance));
    CHECK(!hit.blockingHit);
    CHECK(hit.physicalMaterial.IsNull());
    CHECK(hit.surfaceType == 0);

    HitResult line;
    REQUIRE(Hit(scene.Line(body, {}, start, end, line, withMaterial)));
    CHECK(line.physicalMaterial == SurfaceAsset);
    CHECK(line.surfaceType == SurfaceKind);

    HitResult zeroShape;
    REQUIRE(Hit(scene.Sweep(body, start, end, CollisionShape::Sphere(0.0), zeroShape)));
    CHECK(Near(zeroShape.time, LineHitTime, TimeTolerance));

    const Vec3d overlapping(OverlapX, 0.0, 0.0);
    HitResult stuck;
    REQUIRE(Hit(
        scene.Sweep(body, overlapping, overlapping, CollisionShape::Sphere(ProbeRadius), stuck)));
    CHECK(stuck.startPenetrating);
    CHECK(stuck.time == 0.0);
    CHECK(NearVec(stuck.impactNormal, Vec3d(1.0, 0.0, 0.0), NormalTolerance));
    CHECK(Near(stuck.penetrationDepth, OverlapDepth, DepthTolerance));

    HitResult clear;
    CHECK(Missed(scene.Sweep(body, Vec3d(TraceReach, 0.0, 0.0), Vec3d(TraceReach, 0.0, 0.0),
                             CollisionShape::Sphere(ProbeRadius), clear)));

    // 길이 있는 sweep도 겹쳐 시작하면 time 0 시작 겹침이고 법선·깊이는 MTD다(멀어지는 방향이어도).
    HitResult leaving;
    REQUIRE(Hit(scene.Sweep(body, overlapping, Vec3d(TraceReach, 0.0, 0.0),
                            CollisionShape::Sphere(ProbeRadius), leaving)));
    CHECK(leaving.startPenetrating);
    CHECK(leaving.time == 0.0);
    CHECK(NearVec(leaving.impactNormal, Vec3d(1.0, 0.0, 0.0), NormalTolerance));
    CHECK(Near(leaving.penetrationDepth, OverlapDepth, DepthTolerance));
}

// 같은 time에 맞는 원소가 둘이면 원소 번호가 작은 쪽이다(11.2.3절 — 결정적).
TEST(PhysicsComponentQuery_EqualTimePicksLowerElement) {
    QueryScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement elements[2] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf)),
                                          BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    const PhysicsBodyHandle body =
        scene.Add(Span<const BodyShapeElement>(elements, 2), Handle(TargetComponentSlot),
                  Handle(TargetActorSlot), Vec3d::Zero());
    REQUIRE(!body.IsNull());

    // 양쪽에서 쏴 Jolt 방문 순서와 상관없이 0번이다.
    const Vec3d plusX(TraceReach, 0.0, 0.0);
    const Vec3d minusX(-TraceReach, 0.0, 0.0);
    HitResult fromPlus;
    REQUIRE(Hit(scene.Line(body, {}, plusX, minusX, fromPlus)));
    CHECK(Near(fromPlus.time, LineHitTime, TimeTolerance));
    CHECK(fromPlus.elementIndex == 0);
    HitResult fromMinus;
    REQUIRE(Hit(scene.Line(body, {}, minusX, plusX, fromMinus)));
    CHECK(fromMinus.elementIndex == 0);
    HitResult swept;
    REQUIRE(Hit(scene.Sweep(body, plusX, minusX, CollisionShape::Sphere(SweepRadius), swept)));
    CHECK(Near(swept.time, SweepHitTime, TimeTolerance));
    CHECK(swept.elementIndex == 0);
}

// 삼각형 메시 뒷면(7.1.29절 PH6d2): 앞면(−X) 쪽 trace는 맞고, 뒤에서 쏜 line·sweep은 단면이면
// 버리고 양면이면 x = 100에서 맞으며 법선은 trace를 마주 본다(+X).
TEST(PhysicsComponentQuery_MeshBackFaces) {
    if constexpr (!RuntimeMeshShapes) {
        return;
    }

    constexpr double PlaneX = 100.0;
    constexpr double BehindX = 200.0;
    constexpr double InsideTriangle = 2.0;
    constexpr double MeshProbeRadius = 1.0;
    const Vec3d front(0.0, InsideTriangle, InsideTriangle);
    const Vec3d behind(BehindX, InsideTriangle, InsideTriangle);
    const bool sidedness[] = {false, true};
    for (const bool doubleSided : sidedness) {
        QueryScene scene;
        REQUIRE(scene.scene);
        BodyShapeElement mesh = BodyShapeElement::TriangleMesh(OneTriangle());
        REQUIRE(mesh.triangles);
        mesh.doubleSided = doubleSided;
        const PhysicsBodyHandle body =
            scene.Add(Span<const BodyShapeElement>(&mesh, 1), Handle(TargetComponentSlot),
                      Handle(TargetActorSlot), Vec3d::Zero());
        REQUIRE(!body.IsNull());

        HitResult frontHit;
        REQUIRE(Hit(scene.Line(body, {}, front, behind, frontHit)));
        CHECK(Near(frontHit.impactPoint.x, PlaneX, DistanceTolerance));
        CHECK(NearVec(frontHit.impactNormal, Vec3d(-1.0, 0.0, 0.0), NormalTolerance));

        HitResult backLine;
        const Result<bool> line = scene.Line(body, {}, behind, front, backLine);
        HitResult backSweep;
        const Result<bool> sweep =
            scene.Sweep(body, behind, front, CollisionShape::Sphere(MeshProbeRadius), backSweep);
        if (!doubleSided) {
            CHECK(Missed(line));
            CHECK(Missed(sweep));
            continue;
        }

        REQUIRE(Hit(line));
        CHECK(Near(backLine.impactPoint.x, PlaneX, DistanceTolerance));
        CHECK(NearVec(backLine.impactNormal, Vec3d(1.0, 0.0, 0.0), NormalTolerance));
        REQUIRE(Hit(sweep));
        CHECK(Near(backSweep.location.x, PlaneX + MeshProbeRadius, DistanceTolerance));
        CHECK(backSweep.impactNormal.x > 0.0);
    }
}

// 거리: 상자 밖 점의 최근접점·제곱 거리(손계산), 안의 점은 0·점 그대로, 구·캡슐 body, 볼록 원소가
// 없는 body(삼각형 메시만)·옛 handle은 거짓이고 out을 그대로 둔다.
TEST(PhysicsComponentQuery_DistanceToBody) {
    QueryScene scene;
    REQUIRE(scene.scene);
    const PhysicsBodyHandle box = scene.Target();
    REQUIRE(!box.IsNull());

    BodyPointDistance outside;
    REQUIRE(Hit(scene.scene->DistanceToBody(box, {}, Vec3d(OutsideX, OutsideY, 0.0), outside)));
    CHECK(NearVec(outside.closestPoint, Vec3d(BoxHalf, BoxHalf, 0.0), DistanceTolerance));
    const double dx = OutsideX - BoxHalf;
    const double dy = OutsideY - BoxHalf;
    CHECK(Near(outside.squaredDistance, dx * dx + dy * dy, DistanceTolerance * TraceReach));

    BodyPointDistance inside;
    const Vec3d interior(InsideOffset, -InsideOffset, InsideOffset);
    REQUIRE(Hit(scene.scene->DistanceToBody(box, {}, interior, inside)));
    CHECK(inside.squaredDistance == 0.0);
    CHECK(inside.closestPoint == interior);

    const BodyShapeElement sphere = BodyShapeElement::Sphere(ProbeRadius);
    const Vec3d sphereAt(0.0, TraceReach, 0.0);
    const PhysicsBodyHandle ball =
        scene.Add(Span<const BodyShapeElement>(&sphere, 1), Handle(BlockerComponentSlot),
                  Handle(BlockerActorSlot), sphereAt);
    REQUIRE(!ball.IsNull());
    BodyPointDistance toBall;
    REQUIRE(
        Hit(scene.scene->DistanceToBody(ball, {}, sphereAt + Vec3d(FarPointX, 0.0, 0.0), toBall)));
    const double ballGap = FarPointX - ProbeRadius;
    CHECK(Near(math::Sqrt(toBall.squaredDistance), ballGap, DistanceTolerance));
    CHECK(NearVec(toBall.closestPoint, sphereAt + Vec3d(ProbeRadius, 0.0, 0.0), DistanceTolerance));

    const BodyShapeElement capsule = BodyShapeElement::Capsule(CapsuleRadius, CapsuleHalfHeight);
    const Vec3d capsuleAt(0.0, -TraceReach, 0.0);
    const PhysicsBodyHandle pill =
        scene.Add(Span<const BodyShapeElement>(&capsule, 1), Handle(ChildComponentSlot),
                  Handle(BlockerActorSlot), capsuleAt);
    REQUIRE(!pill.IsNull());
    BodyPointDistance toPill;
    REQUIRE(
        Hit(scene.scene->DistanceToBody(pill, {}, capsuleAt + Vec3d(FarPointX, 0.0, 0.0), toPill)));
    CHECK(Near(math::Sqrt(toPill.squaredDistance), FarPointX - CapsuleRadius, DistanceTolerance));
    // 위 반구 끝 너머의 점은 반구 꼭대기가 가장 가깝다.
    REQUIRE(
        Hit(scene.scene->DistanceToBody(pill, {}, capsuleAt + Vec3d(0.0, 0.0, AboveZ), toPill)));
    CHECK(NearVec(toPill.closestPoint, capsuleAt + Vec3d(0.0, 0.0, CapsuleHalfHeight),
                  DistanceTolerance));

    BodyPointDistance untouched;
    untouched.squaredDistance = -1.0;
    // 옛 handle·없는 부분은 StaleHandle, 비유한 점은 InvalidArgument다(11.2.1절).
    CHECK(scene.scene
              ->DistanceToBody(PhysicsBodyHandle{box.index, box.generation + 1}, {}, Vec3d::Zero(),
                               untouched)
              .Error() == ErrorCode::StaleHandle);
    CHECK(scene.scene->DistanceToBody(box, Handle(ChildComponentSlot), Vec3d::Zero(), untouched)
              .Error() == ErrorCode::StaleHandle);
    const double infinity = platform::PlatformMath::Infinity<double>();
    CHECK(scene.scene->DistanceToBody(box, {}, Vec3d(infinity, 0.0, 0.0), untouched).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(untouched.squaredDistance == -1.0);

    if constexpr (RuntimeMeshShapes) {
        const BodyShapeElement mesh = BodyShapeElement::TriangleMesh(OneTriangle());
        REQUIRE(mesh.triangles);
        const PhysicsBodyHandle meshBody =
            scene.Add(Span<const BodyShapeElement>(&mesh, 1), Handle(BlockerComponentSlot),
                      Handle(BlockerActorSlot), Vec3d(0.0, 0.0, AboveZ));
        REQUIRE(!meshBody.IsNull());
        CHECK(Missed(scene.scene->DistanceToBody(meshBody, {}, Vec3d::Zero(), untouched)));
        CHECK(untouched.squaredDistance == -1.0);
    }
}

// OverlapBodyWithBody(11.4.2절): 놓는 body 부분을 주어진 자리에 놓아(지금 자세 무시) 표적 부분의
// 단순 역할 원소와 잰다. 놓는 쪽 삼각형 메시 원소는 건너뛰고, 받는 쪽 complex 전용 원소는 보지
// 않는다. weld 부분은 양쪽 모두 자기 원소만이다. 오류: 옛 handle·없는 부분(StaleHandle), 비유한
// 값·0 회전(InvalidArgument).
TEST(PhysicsComponentQuery_OverlapBodyWithBody) {
    constexpr double PlacedHalf = 2.0;
    constexpr double PlacedFarX = 300.0;
    constexpr double ProbeFarX = 500.0;
    constexpr double TouchingX = BoxHalf + PlacedHalf - 1.0;
    constexpr double ClearX = BoxHalf + PlacedHalf + 1.0;
    // 삼각형(x = 100 평면, y·z 0..10)을 표적 상자 안(x = 5)으로 옮기는 자리다.
    constexpr double MeshIntoTargetX = -95.0;
    QueryScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement targetElements[2] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf)),
                                          BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    targetElements[1].center = Vec3d(0.0, 0.0, ComplexElementZ);
    targetElements[1].simpleQuery = false;
    const PhysicsBodyHandle target =
        scene.Add(Span<const BodyShapeElement>(targetElements, 2), Handle(TargetComponentSlot),
                  Handle(TargetActorSlot), Vec3d::Zero());
    const BodyShapeElement small = BodyShapeElement::Box(Vec3d(PlacedHalf, PlacedHalf, PlacedHalf));
    const PhysicsBodyHandle placed =
        scene.Add(Span<const BodyShapeElement>(&small, 1), Handle(BlockerComponentSlot),
                  Handle(BlockerActorSlot), Vec3d(PlacedFarX, 0.0, 0.0));
    REQUIRE(!target.IsNull() && !placed.IsNull());
    const Quatd identity = Quatd::Identity();
    auto overlaps = [&](PhysicsBodyHandle from, ObjectHandle fromPart, const Vec3d& at,
                        PhysicsBodyHandle onto, ObjectHandle ontoPart) noexcept {
        return scene.scene->OverlapBodyWithBody(from, fromPart, at, identity, onto, ontoPart);
    };

    CHECK(Hit(overlaps(placed, {}, Vec3d(TouchingX, 0.0, 0.0), target, {})));
    CHECK(Missed(overlaps(placed, {}, Vec3d(ClearX, 0.0, 0.0), target, {})));
    // complex 전용 원소 자리는 겹치지 않는다(받는 쪽 단순 역할).
    CHECK(Missed(overlaps(placed, {}, Vec3d(0.0, 0.0, ComplexElementZ), target, {})));
    // 같은 body도 잰다.
    CHECK(Hit(overlaps(placed, {}, Vec3d(PlacedFarX, 0.0, 0.0), placed, {})));

    // weld: 자식(z = ChildOffset)을 루트에 붙인다. 먼 탐침과 부분별로 잰다.
    const BodyShapeElement box = BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf));
    const PhysicsBodyHandle root =
        scene.Add(Span<const BodyShapeElement>(&box, 1), Handle(TargetComponentSlot + 10),
                  Handle(TargetActorSlot), Vec3d(0.0, -ProbeFarX, 0.0));
    REQUIRE(!root.IsNull());
    BodyWeldDesc weld;
    weld.component = Handle(ChildComponentSlot);
    weld.actor = Handle(TargetActorSlot);
    weld.geometry = Span<const BodyShapeElement>(&box, 1);
    weld.relative.translation = Vec3d(0.0, 0.0, ChildOffset);
    REQUIRE(scene.scene->WeldBody(root, weld));
    const ObjectHandle child = Handle(ChildComponentSlot);
    const Vec3d probeAt(ProbeFarX, 0.0, 0.0);
    const PhysicsBodyHandle probe =
        scene.Add(Span<const BodyShapeElement>(&box, 1), Handle(BlockerComponentSlot + 10),
                  Handle(BlockerActorSlot), probeAt);
    REQUIRE(!probe.IsNull());
    // 놓는 쪽: 부분 원소는 부분 컴포넌트 공간 그대로 놓인다.
    CHECK(Hit(overlaps(root, child, probeAt, probe, {})));
    CHECK(Hit(overlaps(root, {}, probeAt, probe, {})));
    CHECK(Missed(overlaps(root, {}, probeAt - Vec3d(0.0, 0.0, ChildOffset), probe, {})));
    CHECK(Missed(overlaps(root, child, probeAt + Vec3d(0.0, 0.0, ChildOffset), probe, {})));
    // 받는 쪽: 자식 부분은 자식 자리만, 루트 부분은 루트 자리만이다.
    const Vec3d rootAt(0.0, -ProbeFarX, 0.0);
    const Vec3d childAt = rootAt + Vec3d(0.0, 0.0, ChildOffset);
    CHECK(Hit(overlaps(probe, {}, childAt, root, child)));
    CHECK(Missed(overlaps(probe, {}, rootAt, root, child)));
    CHECK(Hit(overlaps(probe, {}, rootAt, root, {})));
    CHECK(Missed(overlaps(probe, {}, childAt, root, {})));

    if constexpr (RuntimeMeshShapes) {
        // 놓는 쪽 삼각형 메시 원소는 놓지 않는다(UE IsConvex): 삼각형이 표적 안에 오는 자리라도
        // 상자 원소만 잰다.
        BodyShapeElement meshElements[2] = {BodyShapeElement::TriangleMesh(OneTriangle()), small};
        REQUIRE(meshElements[0].triangles);
        const PhysicsBodyHandle meshBody = scene.Add(
            Span<const BodyShapeElement>(meshElements, 2), Handle(BlockerComponentSlot + 20),
            Handle(BlockerActorSlot), Vec3d(PlacedFarX, PlacedFarX, 0.0));
        REQUIRE(!meshBody.IsNull());
        CHECK(Missed(overlaps(meshBody, {}, Vec3d(MeshIntoTargetX, 0.0, 0.0), target, {})));
        CHECK(Hit(overlaps(meshBody, {}, Vec3d::Zero(), target, {})));
    }

    CHECK(overlaps(PhysicsBodyHandle{placed.index, placed.generation + 1}, {}, Vec3d::Zero(),
                   target, {})
              .Error() == ErrorCode::StaleHandle);
    CHECK(overlaps(placed, {}, Vec3d::Zero(),
                   PhysicsBodyHandle{target.index, target.generation + 1}, {})
              .Error() == ErrorCode::StaleHandle);
    CHECK(overlaps(placed, child, Vec3d::Zero(), target, {}).Error() == ErrorCode::StaleHandle);
    CHECK(overlaps(placed, {}, Vec3d::Zero(), target, child).Error() == ErrorCode::StaleHandle);
    const double infinity = platform::PlatformMath::Infinity<double>();
    CHECK(overlaps(placed, {}, Vec3d(infinity, 0.0, 0.0), target, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        scene.scene
            ->OverlapBodyWithBody(placed, {}, Vec3d::Zero(), Quatd(0.0, 0.0, 0.0, 0.0), target, {})
            .Error() == ErrorCode::InvalidArgument);
}

} // namespace physics_component_query_tests_file
