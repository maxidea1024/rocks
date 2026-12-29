// sweep hit가 고르는 면의 시험이다(Docs/Design/PhysicsModule 4.5.1절 — UE FindMostOpposingFace·
// FindGeomOpposingNormal): 구·캡슐이 턱의 모서리에 닿으면 sweep에 맞서는 면이 맞은 면이다. 메시·
// 볼록·heightfield와 배율·거울상·양면, 1 cm 범위, 삼각형 재질, 컴포넌트 대상 질의를 본다.
#include "../Private/JoltPhysicsScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/TriangleUvData.h>

namespace physics_sweep_face_tests_file {

using namespace rocks;

namespace {

constexpr uint32 LedgeMaxBodies = 16;
constexpr uint32 LedgeMaxBodyPairs = 64;
constexpr uint32 LedgeMaxContacts = 64;
constexpr uint32 LedgeTempBytes = 1024u * 1024u;
// 턱은 윗면 z = 0(x ∈ [0, LedgeLength])과 앞면 x = 0(z ∈ [−LedgeDrop, 0], −X를 본다)이다.
constexpr double LedgeLength = 200.0;
constexpr double LedgeHalfWidth = 100.0;
constexpr double LedgeDrop = 100.0;
constexpr double ProbeRadius = 20.0;
constexpr double ProbeHalfHeight = 40.0;
// 형상 중심이 모서리를 이만큼 벗어난다(모서리에 비스듬히 닿는다).
constexpr double Overhang = 10.0;
constexpr double SweepReach = 100.0;
constexpr double LedgeTolerance = 1.0e-3;
constexpr double PointTolerance = 0.05; // cm
constexpr int32 MissedFace = -2;
// 메시 삼각형 차례다: 윗면 둘(모서리에 닿는 것은 둘째), 앞면 둘(모서리에 닿는 것은 첫째).
constexpr int32 TopFarFace = 0;
constexpr int32 TopEdgeFace = 1;
constexpr int32 FrontEdgeFace = 2;
constexpr uint8 TopSurface = 3;
constexpr uint8 FrontSurface = 5;
constexpr bool LedgeRuntimeShapes = ROCKS_BUILD_RELEASE == 0;

const Vec3d Down(0.0, 0.0, -1.0);
const Vec3d Forward(1.0, 0.0, 0.0);

Allocator& LedgeAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 줄에 비스듬히 내려앉는 sweep의 걸음(수평·하강)이다.
constexpr double LandingRun = 94.0;
constexpr double LandingFall = 34.0;

// 원점의 줄에 닿은 구 중심이다. 줄에서 평지 법선과 넘어가는 쪽(side) 사이 20도로 기운 자리다.
Vec3d LandingCenter(double side) noexcept {
    const double tilt = math::DegreesToRadians(20.0);
    return Vec3d(side * ProbeRadius * math::Sin(tilt), 0.0, ProbeRadius * math::Cos(tilt));
}

struct LedgeMesh {
    bool top = true;
    bool front = true;
    // 윗면이 앞면의 위 모서리보다 이만큼 낮다.
    double gap = 0.0;
    // 두 면의 앞뒤를 바꾼다.
    bool inward = false;
    // 윗면 슬롯 0, 앞면 슬롯 1이다.
    bool slots = false;
};

SharedPtr<TriangleMeshData> MakeLedge(const LedgeMesh& spec) noexcept {
    auto made = SharedPtr<TriangleMeshData>::TryMake(LedgeAllocator(), LedgeAllocator());
    if (!made) {
        return {};
    }

    TriangleMeshData& data = *made.Value();
    bool filled = true;
    auto quad = [&](const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d,
                    uint16 slot) noexcept {
        const auto first = static_cast<uint32>(data.vertices.Size());
        for (const Vec3d& corner : {a, b, c, d}) {
            filled = filled && data.vertices.TryPushBack(corner).IsOk();
        }

        for (const uint32 second : {1u, 2u}) {
            const uint32 left = spec.inward ? second + 1 : second;
            const uint32 right = spec.inward ? second : second + 1;
            filled = filled && data.indices.TryPushBack(first).IsOk() &&
                     data.indices.TryPushBack(first + left).IsOk() &&
                     data.indices.TryPushBack(first + right).IsOk() &&
                     (!spec.slots || data.materialSlots.TryPushBack(slot).IsOk());
        }
    };

    if (spec.top) {
        quad(Vec3d(0.0, -LedgeHalfWidth, -spec.gap), Vec3d(LedgeLength, -LedgeHalfWidth, -spec.gap),
             Vec3d(LedgeLength, LedgeHalfWidth, -spec.gap), Vec3d(0.0, LedgeHalfWidth, -spec.gap),
             0);
    }

    if (spec.front) {
        quad(Vec3d(0.0, -LedgeHalfWidth, 0.0), Vec3d(0.0, LedgeHalfWidth, 0.0),
             Vec3d(0.0, LedgeHalfWidth, -LedgeDrop), Vec3d(0.0, -LedgeHalfWidth, -LedgeDrop), 1);
    }

    return filled ? Move(made.Value()) : SharedPtr<TriangleMeshData>{};
}

BodyShapeElement LedgeElement(const LedgeMesh& spec) noexcept {
    return BodyShapeElement::DeformableTriangleMesh(MakeLedge(spec));
}

BodyShapeElement HullElement(Span<const Vec3d> corners) noexcept {
    auto points = SharedPtr<ConvexHullPoints>::TryMake(LedgeAllocator(), LedgeAllocator());
    if (!points || !points.Value()->points.TryAppend(corners)) {
        return BodyShapeElement::RuntimeConvex({});
    }

    return BodyShapeElement::RuntimeConvex(Move(points.Value()));
}

struct LedgeScene {
    LedgeScene() noexcept {
        PhysicsSettings physics;
        physics.maxBodies = LedgeMaxBodies;
        physics.maxBodyPairs = LedgeMaxBodyPairs;
        physics.maxContactConstraints = LedgeMaxContacts;
        physics.tempAllocatorBytes = LedgeTempBytes;
        auto created = physics::JoltPhysicsScene::Create(allocator, physics, nullptr);
        if (created) {
            scene = Move(created.Value());
        }
    }

    bool Add(Span<const BodyShapeElement> elements, const Transform& transform = {},
             Span<const BodyMaterial> materials = {}) noexcept {
        BodyCreateDesc desc;
        desc.component = component;
        desc.actor = component;
        desc.geometry = elements;
        desc.worldTransform = transform;
        desc.motion = BodyMotion::Static;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        desc.triangleMaterials = materials;
        auto created = scene->CreateBody(desc);
        if (!created) {
            return false;
        }

        body = created.Value();
        placed = transform;
        return true;
    }

    // 턱 좌표(배율 앞의 자리에 배율만 곱한 것)를 월드로 옮긴다.
    Vec3d ToWorld(const Vec3d& point) const noexcept {
        return placed.translation + placed.rotation.RotateVector(point);
    }

    HitResult Sweep(const Vec3d& start, const Vec3d& delta, const CollisionShape& shape,
                    const Quatd& rotation = Quatd::Identity(), bool requested = true) noexcept {
        QueryParams params;
        params.traceComplex = true;
        params.returnFaceIndex = requested;
        params.returnPhysicalMaterial = requested;
        const Vec3d from = ToWorld(start);
        const Vec3d to = ToWorld(start + delta);
        HitResult hit;
        hit.faceIndex = MissedFace;
        auto traced = scene->TraceShape(
            from, to, rotation, shape,
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic)),
            params, TraceMode::First, &hit, nullptr);
        CHECK(traced && traced.Value());
        CHECK(!hit.startPenetrating);
        return hit;
    }

    // 턱 끝을 벗어난 자리에서 아래로 쓴다. side가 −1이면 거울상 턱(앞면이 +X)이다.
    HitResult DropOnEdge(const CollisionShape& shape, double side = 1.0) noexcept {
        return Sweep(Vec3d(-Overhang * side, 0.0, SweepReach), Down * (2.0 * SweepReach), shape);
    }

    // 턱 위로 조금 나온 높이에서 앞면 쪽으로 쓴다.
    HitResult PushAtEdge(const CollisionShape& shape, double side = 1.0) noexcept {
        return Sweep(Vec3d(-SweepReach * side, 0.0, Overhang), Forward * (2.0 * SweepReach * side),
                     shape);
    }

    bool Faces(const Vec3d& actual, const Vec3d& expected) const noexcept {
        return (actual - placed.rotation.RotateVector(expected)).Length() <= LedgeTolerance;
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    ObjectHandle component{1, 1, 1};
    PhysicsBodyHandle body;
    Transform placed;
};

} // namespace

// 메시 턱의 모서리에 닿은 구는 sweep에 맞서는 면을 준다: 아래로 쓸면 윗면, 앞으로 쓸면 앞면이다.
// normal은 모서리에서 구 중심 쪽으로 기운 그대로다.
TEST(PhysicsSweepFace_MeshEdge) {
    LedgeScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement ledge[] = {LedgeElement({})};
    REQUIRE(scene.Add(ledge));
    const CollisionShape sphere = CollisionShape::Sphere(ProbeRadius);
    HitResult hit = scene.DropOnEdge(sphere);
    CHECK(hit.impactPoint.Length() <= PointTolerance);
    CHECK(math::Abs(hit.normal.x + Overhang / ProbeRadius) <= LedgeTolerance);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(hit.faceIndex == TopEdgeFace);

    hit = scene.PushAtEdge(sphere);
    CHECK(hit.impactPoint.Length() <= PointTolerance);
    CHECK(math::Abs(hit.normal.z - Overhang / ProbeRadius) <= LedgeTolerance);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(-1.0, 0.0, 0.0)));
    CHECK(hit.faceIndex == FrontEdgeFace);

    // 값을 고르지 않아도 법선은 면 법선이다.
    hit = scene.Sweep(Vec3d(-Overhang, 0.0, SweepReach), Down * (2.0 * SweepReach), sphere,
                      Quatd::Identity(), false);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(hit.faceIndex == NoHitFaceIndex);
}

// 캡슐도 구와 같다. 상자는 impactNormal이 normal 그대로지만 삼각형은 같은 규칙으로 고른다.
TEST(PhysicsSweepFace_CapsuleAndBox) {
    LedgeScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement ledge[] = {LedgeElement({})};
    REQUIRE(scene.Add(ledge));
    const CollisionShape capsule = CollisionShape::Capsule(ProbeRadius, ProbeHalfHeight);
    HitResult hit = scene.DropOnEdge(capsule);
    CHECK(hit.normal.x < -LedgeTolerance);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(hit.faceIndex == TopEdgeFace);

    // 45도 돌린 상자의 비스듬한 아랫면이 모서리에 닿는다.
    const CollisionShape box = CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius));
    const Quatd tilt = Quatd::FromUnitAxisAngle(Vec3d(0.0, 1.0, 0.0), math::DegreesToRadians(45.0));
    hit = scene.Sweep(Vec3d(-Overhang, 0.0, SweepReach), Down * (2.0 * SweepReach), box, tilt);
    CHECK(hit.normal.x < -0.5);
    CHECK(hit.normal.z > 0.5);
    CHECK(hit.impactNormal == hit.normal);
    CHECK(hit.faceIndex == TopEdgeFace);
}

// 한 평면을 이루는 두 삼각형은 똑같이 맞선다. 대각선 가까이(1 cm 안)에서도 닿은 삼각형을 준다.
TEST(PhysicsSweepFace_CoplanarKeepsHitTriangle) {
    constexpr double DiagonalOffset = 0.5;
    LedgeScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement ledge[] = {LedgeElement({})};
    REQUIRE(scene.Add(ledge));
    const CollisionShape sphere = CollisionShape::Sphere(ProbeRadius);
    const Vec3d diagonal(0.5 * LedgeLength, 0.0, SweepReach);
    const Vec3d delta = Down * (2.0 * SweepReach);
    HitResult hit = scene.Sweep(diagonal + Vec3d(DiagonalOffset, 0.0, 0.0), delta, sphere);
    CHECK(hit.faceIndex == TopFarFace);
    hit = scene.Sweep(diagonal - Vec3d(DiagonalOffset, 0.0, 0.0), delta, sphere);
    CHECK(hit.faceIndex == TopEdgeFace);
}

// 후보는 접촉점에서 1 cm 안의 같은 원소 삼각형이다.
TEST(PhysicsSweepFace_SearchRange) {
    constexpr double InsideGap = 0.5;
    constexpr double OutsideGap = 2.0;
    const CollisionShape sphere = CollisionShape::Sphere(ProbeRadius);
    for (const double gap : {InsideGap, OutsideGap}) {
        LedgeScene scene;
        REQUIRE(scene.scene);
        LedgeMesh spec;
        spec.gap = gap;
        const BodyShapeElement ledge[] = {LedgeElement(spec)};
        REQUIRE(scene.Add(ledge));
        const HitResult hit = scene.DropOnEdge(sphere);
        CHECK(hit.impactPoint.Length() <= PointTolerance);
        CHECK(hit.faceIndex == (gap == InsideGap ? TopEdgeFace : FrontEdgeFace));
        CHECK(scene.Faces(hit.impactNormal,
                          gap == InsideGap ? Vec3d(0.0, 0.0, 1.0) : Vec3d(-1.0, 0.0, 0.0)));
    }

    // 다른 원소의 삼각형은 가까워도 후보가 아니다.
    LedgeScene scene;
    REQUIRE(scene.scene);
    LedgeMesh front;
    front.top = false;
    LedgeMesh top;
    top.front = false;
    top.gap = InsideGap;
    const BodyShapeElement parts[] = {LedgeElement(front), LedgeElement(top)};
    REQUIRE(scene.Add(parts));
    const HitResult hit = scene.DropOnEdge(sphere);
    CHECK(hit.elementIndex == 0);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(-1.0, 0.0, 0.0)));
}

// 거울상·비균일 배율과 회전, 원점에서 먼 자리에서도 같다.
TEST(PhysicsSweepFace_ScaledFarBody) {
    const CollisionShape sphere = CollisionShape::Sphere(ProbeRadius);
    const Quatd yaw = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(30.0));
    const Vec3d far(1.0e7, -2.0e7, 5.0e6);
    for (const double side : {1.0, -1.0}) {
        LedgeScene scene;
        REQUIRE(scene.scene);
        const BodyShapeElement ledge[] = {LedgeElement({})};
        REQUIRE(scene.Add(ledge, Transform(yaw, far, Vec3d(2.0 * side, 1.0, 3.0))));
        HitResult hit = scene.DropOnEdge(sphere, side);
        CHECK((hit.impactPoint - far).Length() <= PointTolerance);
        CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
        CHECK(hit.faceIndex == TopEdgeFace);
        hit = scene.PushAtEdge(sphere, side);
        CHECK(scene.Faces(hit.impactNormal, Vec3d(-side, 0.0, 0.0)));
        CHECK(hit.faceIndex == FrontEdgeFace);
    }
}

// 양면 메시를 뒤에서 맞히면 sweep을 마주 보는 법선으로 고르고 그 법선을 준다.
TEST(PhysicsSweepFace_DoubleSidedBack) {
    LedgeScene scene;
    REQUIRE(scene.scene);
    LedgeMesh spec;
    spec.inward = true;
    BodyShapeElement ledge[] = {LedgeElement(spec)};
    ledge[0].doubleSided = true;
    REQUIRE(scene.Add(ledge));
    const CollisionShape sphere = CollisionShape::Sphere(ProbeRadius);
    HitResult hit = scene.DropOnEdge(sphere);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(hit.faceIndex == TopEdgeFace);
    hit = scene.PushAtEdge(sphere);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(-1.0, 0.0, 0.0)));
    CHECK(hit.faceIndex == FrontEdgeFace);
}

// 넘어가는 쪽 뒷면은 고르지 않는다: 양면 턱의 끝에 비스듬히 내려앉으면 윗면이다(옆면을 뒤집으면
// sweep에 더 맞서지만 표면 안쪽을 본다).
TEST(PhysicsSweepFace_DoubleSidedLandingOverEdge) {
    LedgeScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement ledge[] = {LedgeElement({})};
    ledge[0].doubleSided = true;
    REQUIRE(scene.Add(ledge));
    const Vec3d touching = LandingCenter(-1.0);
    const Vec3d step(-LandingRun, 0.0, -LandingFall);
    const HitResult hit =
        scene.Sweep(touching - step, step * 2.0, CollisionShape::Sphere(ProbeRadius));
    CHECK(hit.impactPoint.Length() <= PointTolerance);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(hit.faceIndex == TopEdgeFace);
}

// 고른 삼각형 밖의 접촉점은 삼각형 위에서 가장 가까운 점의 무게다. 얇은 삼각형에서도 접촉점의
// 자리를 벗어나지 않는다.
TEST(PhysicsSweepFace_ThinTriangleWeights) {
    constexpr double Length = 100.0;
    constexpr double Thin = 5.0;
    constexpr double SmallRadius = 2.0;
    constexpr double Outside = 0.5;
    constexpr double WeightTolerance = 1.0e-3;
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(LedgeAllocator(), LedgeAllocator());
    auto uvs = SharedPtr<TriangleUvData>::TryMake(LedgeAllocator(), LedgeAllocator());
    REQUIRE(mesh);
    REQUIRE(uvs);
    // 첫 삼각형은 얇고 평평하다. 둘째는 그 긴 변에 붙어 y < 0쪽으로 완만하게 내려간다.
    const Vec3d corners[] = {{0.0, 0.0, 0.0},
                             {Length, 0.0, 0.0},
                             {Length, Thin, 0.0},
                             {0.5 * Length, -0.5 * Length, -Thin}};
    REQUIRE(mesh.Value()->vertices.TryAppend(Span<const Vec3d>(corners)));
    const uint32 indices[] = {0u, 1u, 2u, 0u, 3u, 1u};
    REQUIRE(mesh.Value()->indices.TryAppend(Span<const uint32>(indices)));
    uvs.Value()->channelCount = 1;
    uvs.Value()->triangleCount = 2;
    for (const uint32 index : indices) {
        REQUIRE(uvs.Value()->uvs.TryPushBack(Vec2(static_cast<float>(index), 0.0f)));
    }

    LedgeScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement ground[] = {BodyShapeElement::DeformableTriangleMesh(Move(mesh.Value()))};
    ground[0].triangleUvs = SharedPtr<const TriangleUvData>(Move(uvs.Value()));
    REQUIRE(scene.Add(ground));
    const HitResult hit =
        scene.Sweep(Vec3d(0.5 * Length, -Outside, SweepReach), Down * (2.0 * SweepReach),
                    CollisionShape::Sphere(SmallRadius));
    // 비탈이 완만해 접촉점은 구 중심보다 변에 가깝다(그래도 첫 삼각형 밖이다).
    CHECK(hit.impactPoint.y < -0.5 * Outside);
    CHECK(hit.faceIndex == 0);
    CHECK((Vec3d(hit.triangleWeights) - Vec3d(0.5, 0.5, 0.0)).Length() <= WeightTolerance);
}

// 재질도 고른 삼각형의 것이다.
TEST(PhysicsSweepFace_TriangleMaterial) {
    LedgeScene scene;
    REQUIRE(scene.scene);
    LedgeMesh spec;
    spec.slots = true;
    const BodyShapeElement ledge[] = {LedgeElement(spec)};
    BodyMaterial materials[2];
    materials[0].surfaceType = TopSurface;
    materials[1].surfaceType = FrontSurface;
    REQUIRE(scene.Add(ledge, {}, materials));
    const CollisionShape sphere = CollisionShape::Sphere(ProbeRadius);
    CHECK(scene.DropOnEdge(sphere).surfaceType == TopSurface);
    CHECK(scene.PushAtEdge(sphere).surfaceType == FrontSurface);
}

// 볼록도 모서리에서 맞서는 면의 법선이다. 삼각형 번호는 없다.
TEST(PhysicsSweepFace_ConvexEdge) {
    LedgeScene scene;
    REQUIRE(scene.scene);
    const Vec3d corners[] = {{0.0, -LedgeHalfWidth, 0.0},
                             {0.0, LedgeHalfWidth, 0.0},
                             {LedgeLength, -LedgeHalfWidth, 0.0},
                             {LedgeLength, LedgeHalfWidth, 0.0},
                             {0.0, -LedgeHalfWidth, -LedgeDrop},
                             {0.0, LedgeHalfWidth, -LedgeDrop},
                             {LedgeLength, -LedgeHalfWidth, -LedgeDrop},
                             {LedgeLength, LedgeHalfWidth, -LedgeDrop}};
    const BodyShapeElement block[] = {HullElement(corners)};
    REQUIRE(scene.Add(block));
    for (const CollisionShape& shape : {CollisionShape::Sphere(ProbeRadius),
                                        CollisionShape::Capsule(ProbeRadius, ProbeHalfHeight)}) {
        const HitResult hit = scene.DropOnEdge(shape);
        CHECK(hit.normal.x < -LedgeTolerance);
        CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
        CHECK(hit.faceIndex == NoHitFaceIndex);
    }

    const HitResult hit = scene.PushAtEdge(CollisionShape::Sphere(ProbeRadius));
    CHECK(scene.Faces(hit.impactNormal, Vec3d(-1.0, 0.0, 0.0)));
}

// 배율을 준 쐐기의 비탈 법선은 배율 뒤의 면 법선이다(거울상 포함).
TEST(PhysicsSweepFace_ConvexScaledSlope) {
    const Vec3d corners[] = {{0.0, -LedgeHalfWidth, 0.0},
                             {0.0, LedgeHalfWidth, 0.0},
                             {LedgeDrop, -LedgeHalfWidth, -LedgeDrop},
                             {LedgeDrop, LedgeHalfWidth, -LedgeDrop},
                             {0.0, -LedgeHalfWidth, -LedgeDrop},
                             {0.0, LedgeHalfWidth, -LedgeDrop}};
    // x를 두 배로 늘리면 비탈은 x/2 + z = 0이다.
    const double length = math::Sqrt(1.25);
    for (const double side : {1.0, -1.0}) {
        LedgeScene scene;
        REQUIRE(scene.scene);
        const BodyShapeElement wedge[] = {HullElement(corners)};
        REQUIRE(scene.Add(
            wedge, Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(2.0 * side, 1.0, 1.0))));
        const HitResult hit = scene.DropOnEdge(CollisionShape::Sphere(ProbeRadius), side);
        CHECK(hit.normal.x * side < -LedgeTolerance);
        CHECK(scene.Faces(hit.impactNormal, Vec3d(0.5 * side / length, 0.0, 1.0 / length)));
    }
}

// heightfield의 꺾인 줄에 닿은 구는 sweep에 맞서는 칸의 법선과 번호를 준다.
TEST(PhysicsSweepFace_Heightfield) {
    constexpr uint32 Samples = 3;
    if constexpr (!LedgeRuntimeShapes) {
        return;
    }

    LedgeScene scene;
    REQUIRE(scene.scene);
    auto data = SharedPtr<HeightfieldData>::TryMake(LedgeAllocator(), LedgeAllocator());
    REQUIRE(data);
    data.Value()->sampleCount = Samples;
    data.Value()->sampleScale = Vec3d(LedgeDrop, LedgeDrop, 1.0);
    for (uint32 index = 0; index < Samples * Samples; ++index) {
        // 첫 열만 낮다: x ∈ [0, 100]은 45도 비탈, 그 뒤는 평평하다.
        const int32 height = index % Samples == 0
                                 ? HeightfieldZeroHeight - static_cast<int32>(LedgeDrop)
                                 : HeightfieldZeroHeight;
        REQUIRE(data.Value()->heights.TryPushBack(static_cast<uint16>(height)));
    }

    const BodyShapeElement ground[] = {BodyShapeElement::Heightfield(Move(data.Value()))};
    REQUIRE(scene.Add(ground));
    // 줄은 x = 100이다. y = 50에서 평평한 칸의 줄에 닿는 삼각형은 y가 큰 쪽(둘째)이다.
    const HitResult hit =
        scene.Sweep(Vec3d(LedgeDrop - Overhang, 0.5 * LedgeDrop, SweepReach),
                    Down * (2.0 * SweepReach), CollisionShape::Sphere(ProbeRadius));
    CHECK(hit.normal.x < -LedgeTolerance);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(hit.faceIndex == static_cast<int32>(HeightfieldTrianglesPerCell + 1));
}

// 평지 끝에서 내리막으로 넘어가는 줄에 비스듬히 내려앉으면 평지다. heightfield는 뒷면도 맞으므로
// 내리막을 뒤집은 법선이 섞이지 않는지 본다.
TEST(PhysicsSweepFace_HeightfieldLandingOverRidge) {
    constexpr uint32 Samples = 3;
    if constexpr (!LedgeRuntimeShapes) {
        return;
    }

    LedgeScene scene;
    REQUIRE(scene.scene);
    auto data = SharedPtr<HeightfieldData>::TryMake(LedgeAllocator(), LedgeAllocator());
    REQUIRE(data);
    data.Value()->sampleCount = Samples;
    data.Value()->sampleScale = Vec3d(LedgeDrop, LedgeDrop, 1.0);
    for (uint32 index = 0; index < Samples * Samples; ++index) {
        // 마지막 열만 낮다: x ∈ [0, 100]은 평평하고 그 뒤는 45도 내리막이다.
        const int32 height = index % Samples == Samples - 1
                                 ? HeightfieldZeroHeight - static_cast<int32>(LedgeDrop)
                                 : HeightfieldZeroHeight;
        REQUIRE(data.Value()->heights.TryPushBack(static_cast<uint16>(height)));
    }

    const BodyShapeElement ground[] = {BodyShapeElement::Heightfield(Move(data.Value()))};
    REQUIRE(scene.Add(ground));
    const Vec3d touching = Vec3d(LedgeDrop, 0.5 * LedgeDrop, 0.0) + LandingCenter(1.0);
    const Vec3d step(LandingRun, 0.0, -LandingFall);
    const HitResult hit =
        scene.Sweep(touching - step, step * 2.0, CollisionShape::Sphere(ProbeRadius));
    CHECK(math::Abs(hit.impactPoint.x - LedgeDrop) <= PointTolerance);
    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    // 첫 칸에서 x가 큰 쪽(첫째) 삼각형이 줄에 닿는다.
    CHECK(hit.faceIndex == 0);
}

// 컴포넌트 대상 sweep과 All도 같은 면을 준다.
TEST(PhysicsSweepFace_BodyTargetAndAll) {
    LedgeScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement ledge[] = {LedgeElement({})};
    REQUIRE(scene.Add(ledge));
    const CollisionShape sphere = CollisionShape::Sphere(ProbeRadius);
    const Vec3d start(-Overhang, 0.0, SweepReach);
    const Vec3d end(-Overhang, 0.0, -SweepReach);
    QueryParams params;
    params.traceComplex = true;
    params.returnFaceIndex = true;
    HitResult hit;
    auto traced = scene.scene->TraceAgainstBody(scene.body, scene.component, start, end,
                                                Quatd::Identity(), sphere, params, hit);
    REQUIRE(traced);
    REQUIRE(traced.Value());
    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(hit.faceIndex == TopEdgeFace);

    Array<HitResult> all(scene.allocator);
    traced = scene.scene->TraceShape(
        start, end, Quatd::Identity(), sphere,
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic)), params,
        TraceMode::All, nullptr, &all);
    REQUIRE(traced);
    REQUIRE(!all.IsEmpty());
    CHECK(scene.Faces(all[0].impactNormal, Vec3d(0.0, 0.0, 1.0)));
    CHECK(all[0].faceIndex == TopEdgeFace);
}

} // namespace physics_sweep_face_tests_file
