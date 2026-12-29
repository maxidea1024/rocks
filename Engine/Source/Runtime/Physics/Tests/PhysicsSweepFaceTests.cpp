// sweep hit가 고르는 면의 시험이다(Docs/Design/PhysicsModule 4.5.1절 — UE FindMostOpposingFace·
// FindGeomOpposingNormal): 구·캡슐이 턱의 모서리에 닿으면 sweep에 맞서는 면이 맞은 면이다. 메시·
// 볼록·heightfield와 배율·거울상·양면, 1 cm 범위, 삼각형 재질, 컴포넌트 대상 질의를 본다. 완만한
// 모서리와 시작 겹침의 normal(4.5.2절), 시작한 자리에서 닿은 면이 미는 방향(4.5.3절)도 본다.
#include "../Private/JoltPhysicsScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MtdResult.h>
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

// y축 위의 줄(x = 0)에서 만나는 두 면이다: x < 0은 평평하고 x > 0은 bend도 내리막이다.
SharedPtr<TriangleMeshData> MakeGentleRidge(double bend, bool farFirst) noexcept {
    auto made = SharedPtr<TriangleMeshData>::TryMake(LedgeAllocator(), LedgeAllocator());
    if (!made) {
        return {};
    }

    const double fall = LedgeLength * math::Tan(math::DegreesToRadians(bend));
    const Vec3d corners[] = {{-LedgeLength, -LedgeHalfWidth, 0.0},
                             {0.0, -LedgeHalfWidth, 0.0},
                             {0.0, LedgeHalfWidth, 0.0},
                             {-LedgeLength, LedgeHalfWidth, 0.0},
                             {LedgeLength, -LedgeHalfWidth, -fall},
                             {LedgeLength, LedgeHalfWidth, -fall}};
    const uint32 nearFace[] = {0u, 1u, 2u, 0u, 2u, 3u};
    const uint32 farFace[] = {1u, 4u, 5u, 1u, 5u, 2u};
    TriangleMeshData& data = *made.Value();
    const bool filled =
        data.vertices.TryAppend(Span<const Vec3d>(corners)).IsOk() &&
        data.indices.TryAppend(Span<const uint32>(farFirst ? farFace : nearFace)).IsOk() &&
        data.indices.TryAppend(Span<const uint32>(farFirst ? nearFace : farFace)).IsOk();
    return filled ? Move(made.Value()) : SharedPtr<TriangleMeshData>{};
}

// y축과 나란한 줄로 이은 띠다(줄마다 x·z). 줄 사이마다 삼각형 둘이다.
SharedPtr<TriangleMeshData> MakeStrip(Span<const Vec2d> lines,
                                      double halfWidth = LedgeHalfWidth) noexcept {
    auto made = SharedPtr<TriangleMeshData>::TryMake(LedgeAllocator(), LedgeAllocator());
    if (!made) {
        return {};
    }

    TriangleMeshData& data = *made.Value();
    bool filled = true;
    for (usize line = 0; line < lines.Size(); ++line) {
        const Vec3d corners[] = {{lines[line].x, -halfWidth, lines[line].y},
                                 {lines[line].x, halfWidth, lines[line].y}};
        filled = filled && data.vertices.TryAppend(Span<const Vec3d>(corners)).IsOk();
        if (line == 0) {
            continue;
        }

        const uint32 left = static_cast<uint32>(line - 1) * 2;
        const uint32 faces[] = {left, left + 2, left + 3, left, left + 3, left + 1};
        filled = filled && data.indices.TryAppend(Span<const uint32>(faces)).IsOk();
    }

    return filled ? Move(made.Value()) : SharedPtr<TriangleMeshData>{};
}

// 바닥 옆의 먼 꼭짓점 하나에 모이는 긴 삼각형들이다. y = −LedgeHalfWidth 줄을 따라 x가 늘수록 4도씩
// 가팔라진다.
SharedPtr<TriangleMeshData> MakeSteepeningFan() noexcept {
    constexpr uint32 Blades = 12;
    constexpr double Segment = 10.0;
    constexpr double FirstSlope = 2.0;
    constexpr double SlopeStep = 4.0;
    constexpr uint32 Apex = 1;
    auto made = SharedPtr<TriangleMeshData>::TryMake(LedgeAllocator(), LedgeAllocator());
    if (!made) {
        return {};
    }

    TriangleMeshData& data = *made.Value();
    const Vec3d corners[] = {{0.0, -LedgeHalfWidth, 0.0},
                             {0.0, 1000.0, 60.0},
                             {-1000.0, 1000.0, 0.0},
                             {-1000.0, -LedgeHalfWidth, 0.0}};
    const uint32 faces[] = {0u, 2u, 3u, 0u, Apex, 2u};
    bool filled = data.vertices.TryAppend(Span<const Vec3d>(corners)).IsOk() &&
                  data.indices.TryAppend(Span<const uint32>(faces)).IsOk();
    Vec3d corner = corners[0];
    uint32 previous = 0;
    for (uint32 blade = 0; blade < Blades; ++blade) {
        const double slope =
            math::DegreesToRadians(FirstSlope + SlopeStep * static_cast<double>(blade));
        corner = corner + Vec3d(math::Cos(slope), 0.0, math::Sin(slope)) * Segment;
        const auto next = static_cast<uint32>(data.vertices.Size());
        const uint32 face[] = {previous, next, Apex};
        filled = filled && data.vertices.TryPushBack(corner).IsOk() &&
                 data.indices.TryAppend(Span<const uint32>(face)).IsOk();
        previous = next;
    }

    return filled ? Move(made.Value()) : SharedPtr<TriangleMeshData>{};
}

// 원점에서 시작하는 cells × cells칸의 평평한 메시다.
SharedPtr<TriangleMeshData> MakeFlatGrid(uint32 cells, double cellSize) noexcept {
    auto made = SharedPtr<TriangleMeshData>::TryMake(LedgeAllocator(), LedgeAllocator());
    if (!made) {
        return {};
    }

    TriangleMeshData& data = *made.Value();
    const uint32 stride = cells + 1;
    bool filled = true;
    for (uint32 index = 0; index < stride * stride; ++index) {
        filled =
            filled && data.vertices
                          .TryPushBack(Vec3d(static_cast<double>(index % stride) * cellSize,
                                             static_cast<double>(index / stride) * cellSize, 0.0))
                          .IsOk();
    }

    for (uint32 cell = 0; cell < cells * cells; ++cell) {
        const uint32 corner = cell / cells * stride + cell % cells;
        const uint32 faces[] = {corner, corner + 1,          corner + stride + 1,
                                corner, corner + stride + 1, corner + stride};
        filled = filled && data.indices.TryAppend(Span<const uint32>(faces)).IsOk();
    }

    return filled ? Move(made.Value()) : SharedPtr<TriangleMeshData>{};
}

// 원점에서 시작하는 heightfield다. x ∈ [0, LedgeDrop]은 평평하고, 그 뒤 LedgeDrop 동안 rise만큼
// 오른다.
SharedPtr<HeightfieldData> MakeFlatField(int32 rise = 0) noexcept {
    constexpr uint32 Samples = 3;
    auto made = SharedPtr<HeightfieldData>::TryMake(LedgeAllocator(), LedgeAllocator());
    if (!made) {
        return {};
    }

    HeightfieldData& data = *made.Value();
    data.sampleCount = Samples;
    data.sampleScale = Vec3d(LedgeDrop, LedgeDrop, 1.0);
    for (uint32 index = 0; index < Samples * Samples; ++index) {
        const int32 height = HeightfieldZeroHeight + (index % Samples == Samples - 1 ? rise : 0);
        if (!data.heights.TryPushBack(static_cast<uint16>(height))) {
            return {};
        }
    }

    return Move(made.Value());
}

// 바닥(z = 0, x ∈ [−LedgeLength, 0])과 벽(x = 0, z ∈ [0, LedgeDrop], −X를 본다)이 한 메시인
// 구석이다.
SharedPtr<TriangleMeshData> MakeCorner() noexcept {
    auto made = SharedPtr<TriangleMeshData>::TryMake(LedgeAllocator(), LedgeAllocator());
    if (!made) {
        return {};
    }

    const Vec3d corners[] = {
        {-LedgeLength, -LedgeHalfWidth, 0.0}, {0.0, -LedgeHalfWidth, 0.0},
        {0.0, LedgeHalfWidth, 0.0},           {-LedgeLength, LedgeHalfWidth, 0.0},
        {0.0, -LedgeHalfWidth, LedgeDrop},    {0.0, LedgeHalfWidth, LedgeDrop}};
    const uint32 faces[] = {0u, 1u, 2u, 0u, 2u, 3u, 1u, 4u, 5u, 1u, 5u, 2u};
    TriangleMeshData& data = *made.Value();
    const bool filled = data.vertices.TryAppend(Span<const Vec3d>(corners)).IsOk() &&
                        data.indices.TryAppend(Span<const uint32>(faces)).IsOk();
    return filled ? Move(made.Value()) : SharedPtr<TriangleMeshData>{};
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
        const HitResult hit = Trace(start, delta, shape, rotation, requested);
        CHECK(!hit.startPenetrating);
        return hit;
    }

    HitResult Trace(const Vec3d& start, const Vec3d& delta, const CollisionShape& shape,
                    const Quatd& rotation = Quatd::Identity(), bool requested = true) noexcept {
        HitResult hit;
        CHECK(TryTrace(start, delta, shape, hit, rotation, requested));
        return hit;
    }

    // 맞지 않으면 거짓이다.
    bool TryTrace(const Vec3d& start, const Vec3d& delta, const CollisionShape& shape,
                  HitResult& hit, const Quatd& rotation = Quatd::Identity(),
                  bool requested = true) noexcept {
        QueryParams params;
        params.traceComplex = true;
        params.returnFaceIndex = requested;
        params.returnPhysicalMaterial = requested;
        const Vec3d from = ToWorld(start);
        const Vec3d to = ToWorld(start + delta);
        hit = HitResult{};
        hit.faceIndex = MissedFace;
        auto traced = scene->TraceShape(
            from, to, rotation, shape,
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic)),
            params, TraceMode::First, &hit, nullptr);
        CHECK(traced);
        return traced && traced.Value();
    }

    // 모든 hit를 모은다.
    Array<HitResult> TraceAll(const Vec3d& start, const Vec3d& delta,
                              const CollisionShape& shape) noexcept {
        QueryParams params;
        params.traceComplex = true;
        Array<HitResult> hits(allocator);
        CHECK(scene->TraceShape(
            start, start + delta, Quatd::Identity(), shape,
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic)),
            params, TraceMode::All, nullptr, &hits));
        return hits;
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

// 5도보다 완만한 능선에 비스듬히 내려앉아도 normal은 접촉점에서 구 중심 쪽이다. 반대편 비탈은 sweep
// 방향으로 뒷면이라, 삼각형 법선으로 바꾸면 땅속을 본다. 삼각형 차례와 상관없다.
TEST(PhysicsSweepFace_GentleRidgeNormal) {
    constexpr double Bend = 4.0;
    constexpr double NormalTolerance = 2.0e-3;
    const double tilt = math::DegreesToRadians(1.5);
    const double descent = math::DegreesToRadians(3.0);
    const Vec3d outward(math::Sin(tilt), 0.0, math::Cos(tilt));
    const Vec3d step = Vec3d(math::Cos(descent), 0.0, -math::Sin(descent)) * SweepReach;
    for (const bool farFirst : {false, true}) {
        LedgeScene scene;
        REQUIRE(scene.scene);
        BodyShapeElement ridge[] = {
            BodyShapeElement::DeformableTriangleMesh(MakeGentleRidge(Bend, farFirst))};
        ridge[0].doubleSided = true;
        REQUIRE(scene.Add(ridge));
        const Vec3d touching = Vec3d(0.0, 0.13 * LedgeHalfWidth, 0.0) + outward * ProbeRadius;
        const HitResult hit =
            scene.Sweep(touching - step, step * 2.0, CollisionShape::Sphere(ProbeRadius));
        CHECK((hit.normal - outward).Length() <= NormalTolerance);
        CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
    }
}

// 바닥에 파묻힌 채 시작한 sweep은 어느 쪽으로 움직여도 바닥 밖으로 미는 시작 겹침이다. 위로 떠나는
// 이동이 이 법선으로 겹침을 무시한다(5.1절). 얕은 깊이는 떨어져 있는 것으로 보일 수 있는 값이다.
TEST(PhysicsSweepFace_LeavingFlatGround) {
    constexpr double Depths[] = {0.05, 3.0};
    constexpr double DepthTolerance = 0.02;
    const Vec3d directions[] = {Vec3d(0.0, 0.0, 1.0), Down, Forward};
    const CollisionShape shapes[] = {
        CollisionShape::Sphere(ProbeRadius), CollisionShape::Capsule(ProbeRadius, ProbeHalfHeight),
        CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius))};
    const double reaches[] = {ProbeRadius, ProbeHalfHeight, ProbeRadius};
    for (const bool heightfield : {false, true}) {
        if (heightfield && !LedgeRuntimeShapes) {
            continue;
        }

        LedgeScene scene;
        REQUIRE(scene.scene);
        LedgeMesh top;
        top.front = false;
        BodyShapeElement ground[] = {heightfield ? BodyShapeElement::Heightfield(MakeFlatField())
                                                 : LedgeElement(top)};
        ground[0].doubleSided = true;
        REQUIRE(scene.Add(ground));
        for (usize shape = 0; shape < 3; ++shape) {
            for (const double depth : Depths) {
                // 두 바닥 모두 칸 하나의 안쪽이고 대각선 위가 아니다.
                const Vec3d start(0.5 * LedgeDrop, 0.3 * LedgeDrop, reaches[shape] - depth);
                for (const Vec3d& direction : directions) {
                    const HitResult hit = scene.Trace(start, direction * SweepReach, shapes[shape]);
                    CHECK(hit.startPenetrating);
                    CHECK(scene.Faces(hit.normal, Vec3d(0.0, 0.0, 1.0)));
                    CHECK(scene.Faces(hit.impactNormal, Vec3d(0.0, 0.0, 1.0)));
                    CHECK(math::Abs(hit.penetrationDepth - depth) <= DepthTolerance);
                }
            }
        }
    }
}

// 중심이 지형 표면 아래로 내려간 형상도 표면 밖으로 민다. 가장 짧은 길은 아래쪽이다.
TEST(PhysicsSweepFace_HeightfieldPushesUp) {
    if constexpr (!LedgeRuntimeShapes) {
        return;
    }

    LedgeScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement ground[] = {BodyShapeElement::Heightfield(MakeFlatField())};
    REQUIRE(scene.Add(ground));
    const Vec3d sunk(0.5 * LedgeDrop, 0.3 * LedgeDrop, -0.25 * ProbeRadius);
    const Vec3d up(0.0, 0.0, 1.0);
    // 길이 0(겹침 판정)도 같다.
    for (const Vec3d& delta : {up * SweepReach, Down * SweepReach, Vec3d::Zero()}) {
        const HitResult hit = scene.Trace(sunk, delta, CollisionShape::Sphere(ProbeRadius));
        CHECK(hit.startPenetrating);
        CHECK(scene.Faces(hit.normal, up));
        CHECK(hit.penetrationDepth > 0.0);
    }
}

// 중심이 표면에 놓인 형상은 양쪽으로 미는 깊이가 같다. 표면 밖으로 민다. 구는 중심이 삼각형 위라
// Jolt의 축이 접촉과 상관없는 값이다.
TEST(PhysicsSweepFace_CenteredOnSurface) {
    const Vec3d center(0.5 * LedgeDrop, 0.3 * LedgeDrop, 0.0);
    const Vec3d up(0.0, 0.0, 1.0);
    const CollisionShape shapes[] = {
        CollisionShape::Sphere(ProbeRadius),
        CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius))};
    for (const bool heightfield : {false, true}) {
        if (heightfield && !LedgeRuntimeShapes) {
            continue;
        }

        for (const bool doubleSided : {false, true}) {
            LedgeScene scene;
            REQUIRE(scene.scene);
            LedgeMesh top;
            top.front = false;
            BodyShapeElement ground[] = {
                heightfield ? BodyShapeElement::Heightfield(MakeFlatField()) : LedgeElement(top)};
            ground[0].doubleSided = doubleSided;
            REQUIRE(scene.Add(ground));
            for (const CollisionShape& shape : shapes) {
                // 단면 메시는 위로 떠나는 sweep에 맞지 않는다(뒷면).
                for (const Vec3d& delta :
                     {Down * SweepReach, Forward * SweepReach, Vec3d::Zero()}) {
                    const HitResult hit = scene.Trace(center, delta, shape);
                    CHECK(hit.startPenetrating);
                    CHECK(scene.Faces(hit.normal, up));
                    CHECK(math::Abs(hit.penetrationDepth - ProbeRadius) <= PointTolerance);
                }

                MtdResult penetration;
                auto overlapped = scene.scene->ComputePenetration(
                    scene.body, scene.component, shape, center, Quatd::Identity(), penetration);
                REQUIRE(overlapped);
                CHECK(overlapped.Value());
                CHECK(scene.Faces(penetration.direction, up));
                CHECK(math::Abs(penetration.distance - ProbeRadius) <= PointTolerance);
            }
        }
    }
}

// 평평한 바닥의 이음매에 걸친 채 파묻힌 형상은 All에서도 바닥 밖으로만 밀린다. 이음매 너머의
// 삼각형은 옆으로 미는 길이 더 짧지만, 그 접촉점은 더 깊이 겹친 삼각형 위에 있다. heightfield는
// 법선이 삼각형의 것으로 바뀌어도 변으로 닿은 것을 알아본다.
TEST(PhysicsSweepFace_AllIgnoresSeams) {
    constexpr double Depth = 3.0;
    constexpr double DepthTolerance = 0.02;
    // 형상이 이음매(x = 0)를 이만큼 넘는다.
    constexpr double Overlap = 1.0;
    const CollisionShape box = CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius));
    const CollisionShape round = CollisionShape::Capsule(ProbeRadius, ProbeHalfHeight);
    struct SeamCase {
        CollisionShape shape;
        Vec3d start;
    };

    const double y = 0.13 * LedgeHalfWidth;
    const SeamCase cases[] = {
        {box, Vec3d(Overlap - ProbeRadius, y, ProbeRadius - Depth)},
        {round, Vec3d(-0.25 * ProbeRadius, y, ProbeHalfHeight - Depth)},
        {CollisionShape::Sphere(ProbeRadius), Vec3d(-0.25 * ProbeRadius, y, ProbeRadius - Depth)}};
    for (const bool heightfield : {false, true}) {
        if (heightfield && !LedgeRuntimeShapes) {
            continue;
        }

        LedgeScene scene;
        REQUIRE(scene.scene);
        BodyShapeElement ground[] = {
            heightfield ? BodyShapeElement::Heightfield(MakeFlatField())
                        : BodyShapeElement::DeformableTriangleMesh(MakeGentleRidge(0.0, false))};
        ground[0].doubleSided = true;
        REQUIRE(scene.Add(ground));
        // heightfield의 이음매는 x = LedgeDrop이다.
        const Vec3d seamOrigin =
            heightfield ? Vec3d(LedgeDrop, 0.5 * LedgeDrop, 0.0) : Vec3d::Zero();
        for (const SeamCase& seam : cases) {
            for (const Vec3d& delta : {Vec3d(0.0, 0.0, SweepReach), Forward * SweepReach,
                                       Down * SweepReach, Vec3d::Zero()}) {
                const Array<HitResult> hits =
                    scene.TraceAll(seamOrigin + seam.start, delta, seam.shape);
                REQUIRE(!hits.IsEmpty());
                for (const HitResult& hit : hits) {
                    CHECK(hit.startPenetrating);
                    CHECK(scene.Faces(hit.normal, Vec3d(0.0, 0.0, 1.0)));
                    CHECK(math::Abs(hit.penetrationDepth - Depth) <= DepthTolerance);
                }
            }
        }
    }
}

// 같은 메시의 벽은 바닥보다 얕게 겹쳐도 남는다. 가장 깊은 것 하나만 남기면 바닥에서 떠나며 벽
// 쪽으로 가는 이동이 벽을 지나간다.
TEST(PhysicsSweepFace_AllKeepsWall) {
    constexpr double FloorDepth = 3.0;
    constexpr double WallDepth = 1.0;
    constexpr double DepthTolerance = 0.02;
    LedgeScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement corner[] = {BodyShapeElement::DeformableTriangleMesh(MakeCorner())};
    REQUIRE(scene.Add(corner));
    const Vec3d start(WallDepth - ProbeRadius, 0.13 * LedgeHalfWidth, ProbeRadius - FloorDepth);
    for (const CollisionShape& shape :
         {CollisionShape::Sphere(ProbeRadius),
          CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius))}) {
        const Array<HitResult> hits =
            scene.TraceAll(start, Vec3d(SweepReach, 0.0, -0.1 * SweepReach), shape);
        REQUIRE(!hits.IsEmpty());
        // 깊은 바닥이 먼저다.
        CHECK(scene.Faces(hits[0].normal, Vec3d(0.0, 0.0, 1.0)));
        CHECK(math::Abs(hits[0].penetrationDepth - FloorDepth) <= DepthTolerance);
        bool wall = false;
        for (const HitResult& hit : hits) {
            wall =
                wall || (hit.startPenetrating && scene.Faces(hit.normal, Vec3d(-1.0, 0.0, 0.0)) &&
                         math::Abs(hit.penetrationDepth - WallDepth) <= DepthTolerance);
        }

        CHECK(wall);
    }
}

// 파묻힌 채 비스듬히 떠나는 이동은 같은 바닥의 다음 삼각형 변에 걸리지 않고, 그 뒤의 벽에는 멈춘다.
TEST(PhysicsSweepFace_AllLeavesFloorIntoWall) {
    constexpr double FloorDepth = 3.0;
    constexpr double Run = 150.0;
    // 바닥의 대각선을 지날 때까지 아직 바닥에 파묻혀 있다.
    constexpr double Rise = 3.0;
    LedgeScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement corner[] = {BodyShapeElement::DeformableTriangleMesh(MakeCorner())};
    corner[0].doubleSided = true;
    REQUIRE(scene.Add(corner));
    const Vec3d start(-Run, 0.6 * LedgeHalfWidth, ProbeRadius - FloorDepth);
    const Array<HitResult> hits =
        scene.TraceAll(start, Vec3d(Run, 0.0, Rise),
                       CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius)));
    REQUIRE(hits.Size() >= 2);
    for (usize index = 0; index + 1 < hits.Size(); ++index) {
        CHECK(hits[index].startPenetrating);
        CHECK(scene.Faces(hits[index].normal, Vec3d(0.0, 0.0, 1.0)));
    }

    const HitResult& wall = hits[hits.Size() - 1];
    CHECK(!wall.startPenetrating);
    CHECK(scene.Faces(wall.normal, Vec3d(-1.0, 0.0, 0.0)));
    CHECK(math::Abs(wall.location.x + ProbeRadius) <= PointTolerance);
}

// 바닥에 파묻힌 채 오르막의 시작 변에 닿으면 그 접촉은 남는다. 버리면 비탈보다 완만하게 떠나는
// 이동이 비탈을 지나간다.
TEST(PhysicsSweepFace_AllKeepsRamp) {
    constexpr double FloorDepth = 3.0;
    constexpr double Climb = -20.0;
    LedgeScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement ramp[] = {
        BodyShapeElement::DeformableTriangleMesh(MakeGentleRidge(Climb, false))};
    ramp[0].doubleSided = true;
    REQUIRE(scene.Add(ramp));
    const Array<HitResult> hits =
        scene.TraceAll(Vec3d(-0.5 * LedgeLength, 0.13 * LedgeHalfWidth, ProbeRadius - FloorDepth),
                       Vec3d(SweepReach, 0.0, 1.0),
                       CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius)));
    REQUIRE(!hits.IsEmpty());
    const HitResult& last = hits[hits.Size() - 1];
    CHECK(!last.startPenetrating);
    CHECK(last.normal.x < 0.0);
    CHECK(math::Abs(last.location.x + ProbeRadius) <= PointTolerance);
}

// 중심이 바닥에 놓였거나 지형 아래로 내려간 구도 오르막의 시작 변에 멈춘다. Jolt가 준 바닥의 축은
// 땅속을 보므로, 바로잡기 전의 축으로 견주면 오르막이 내리막으로 보인다.
TEST(PhysicsSweepFace_AllKeepsRampBelowSurface) {
    constexpr double Climb = -20.0;
    constexpr int32 Rise = 36;
    constexpr double SunkCenter = -5.0;
    constexpr double StopTolerance = 1.0;
    struct RampCase {
        BodyShapeElement ground;
        Vec3d start;
        // 오르막이 시작하는 x다.
        double line;
    };

    RampCase cases[] = {
        {BodyShapeElement::DeformableTriangleMesh(MakeGentleRidge(Climb, false)),
         Vec3d(-0.5 * LedgeLength, -0.13 * LedgeHalfWidth, 0.0), 0.0},
        {LedgeRuntimeShapes
             ? BodyShapeElement::Heightfield(MakeFlatField(Rise))
             : BodyShapeElement::DeformableTriangleMesh(MakeGentleRidge(Climb, false)),
         LedgeRuntimeShapes ? Vec3d(0.5 * LedgeDrop, 0.3 * LedgeDrop, SunkCenter)
                            : Vec3d(-0.5 * LedgeLength, -0.13 * LedgeHalfWidth, 0.0),
         LedgeRuntimeShapes ? LedgeDrop : 0.0}};
    for (RampCase& ramp : cases) {
        ramp.ground.doubleSided = true;
        LedgeScene scene;
        REQUIRE(scene.scene);
        REQUIRE(scene.Add(Span<const BodyShapeElement>(&ramp.ground, 1)));
        const Array<HitResult> hits = scene.TraceAll(ramp.start, Vec3d(SweepReach, 0.0, 1.0),
                                                     CollisionShape::Sphere(ProbeRadius));
        REQUIRE(hits.Size() >= 2);
        CHECK(hits[0].startPenetrating);
        CHECK(scene.Faces(hits[0].normal, Vec3d(0.0, 0.0, 1.0)));
        const HitResult& last = hits[hits.Size() - 1];
        CHECK(!last.startPenetrating);
        CHECK(last.normal.x < 0.0);
        CHECK(math::Abs(last.location.x - (ramp.line - ProbeRadius)) <= StopTolerance);
    }
}

// 5도보다 완만한 오르막은 파묻힌 바닥과 한 면으로 본다. 완만하게 꺾이기를 되풀이하는 비탈은,
// 바닥에서 잰 각이 5도를 넘는 첫 변에 멈춘다(버린 이웃끼리 이어서 통째로 버리지 않는다).
TEST(PhysicsSweepFace_AllGentleClimb) {
    constexpr double FloorDepth = 3.0;
    constexpr double Bend = 4.0;
    constexpr double Segment = 10.0;
    constexpr usize Segments = 10;
    const Vec3d start(-0.5 * LedgeLength, 0.13 * LedgeHalfWidth, ProbeRadius - FloorDepth);
    const Vec3d delta(SweepReach, 0.0, 1.0);
    const CollisionShape box = CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius));
    {
        LedgeScene scene;
        REQUIRE(scene.scene);
        BodyShapeElement ramp[] = {
            BodyShapeElement::DeformableTriangleMesh(MakeGentleRidge(-Bend, false))};
        ramp[0].doubleSided = true;
        REQUIRE(scene.Add(ramp));
        const Array<HitResult> hits = scene.TraceAll(start, delta, box);
        REQUIRE(!hits.IsEmpty());
        for (const HitResult& hit : hits) {
            CHECK(hit.startPenetrating);
            CHECK(scene.Faces(hit.normal, Vec3d(0.0, 0.0, 1.0)));
        }
    }

    Vec2d lines[Segments + 2] = {Vec2d(-LedgeLength, 0.0), Vec2d(0.0, 0.0)};
    for (usize index = 0; index < Segments; ++index) {
        const double angle = math::DegreesToRadians(Bend * static_cast<double>(index + 1));
        lines[index + 2] = lines[index + 1] + Vec2d(math::Cos(angle), math::Sin(angle)) * Segment;
    }

    LedgeScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement slope[] = {
        BodyShapeElement::DeformableTriangleMesh(MakeStrip(Span<const Vec2d>(lines)))};
    slope[0].doubleSided = true;
    REQUIRE(scene.Add(slope));
    const Array<HitResult> hits = scene.TraceAll(start, delta, box);
    REQUIRE(!hits.IsEmpty());
    const HitResult& last = hits[hits.Size() - 1];
    CHECK(!last.startPenetrating);
    CHECK(last.normal.x < 0.0);
    CHECK(math::Abs(last.location.x + ProbeRadius - lines[2].x) <= PointTolerance);
}

// 시작 겹침이 아닌 첫 hit다(없으면 nullptr). ObjectTypes의 All은 첫 막음에서 자르지 않으므로 그
// 뒤의 hit도 들어 있다.
const HitResult* FirstStop(const Array<HitResult>& hits) noexcept {
    for (const HitResult& hit : hits) {
        if (!hit.startPenetrating) {
            return &hit;
        }
    }

    return nullptr;
}

// 낮고 넓은 턱도 5도 이상 솟으면 막는다. 삼각형이 옆으로 길어도 기울기는 면의 것으로 본다. 바닥
// 높이까지만 도로 올라오는 얕은 홈은 막지 않는다.
TEST(PhysicsSweepFace_AllLowCurbAndDip) {
    constexpr double FloorDepth = 3.0;
    constexpr double DipSlope = 10.0;
    constexpr double DipRun = 14.0;
    const Vec3d start(-0.5 * LedgeLength, 0.13 * LedgeHalfWidth, ProbeRadius - FloorDepth);
    const Vec3d delta(SweepReach, 0.0, 1.0);
    const CollisionShape box = CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius));
    struct Curb {
        double run;
        double rise;
    };

    for (const Curb& curb : {Curb{5.0, 5.0}, Curb{10.0, 3.6}, Curb{1.0, 5.6}, Curb{0.0, 1.0}}) {
        const Vec2d lines[] = {Vec2d(-LedgeLength, 0.0), Vec2d(0.0, 0.0),
                               Vec2d(curb.run, curb.rise), Vec2d(LedgeLength, curb.rise)};
        LedgeScene scene;
        REQUIRE(scene.scene);
        BodyShapeElement ground[] = {
            BodyShapeElement::DeformableTriangleMesh(MakeStrip(Span<const Vec2d>(lines)))};
        ground[0].doubleSided = true;
        REQUIRE(scene.Add(ground));
        const Array<HitResult> hits = scene.TraceAll(start, delta, box);
        const HitResult* const stop = FirstStop(hits);
        REQUIRE(stop != nullptr);
        CHECK(stop->normal.x < 0.0);
        CHECK(math::Abs(stop->location.x + ProbeRadius) <= PointTolerance);
    }

    // 바닥에서 파인 홈과, 4도로 완만하게 올랐다가 20도로 내려가는 언덕이다. 좁은 띠에서는 언덕의
    // 내리막을 가르는 대각선이, 닿은 자리에서 꼭대기 쪽으로 5도 이상 솟는다. 꼭대기는 이미
    // 지나왔다.
    constexpr double NarrowHalfWidth = 12.0;
    constexpr double NarrowReach = 8.0;
    const double bottom = -DipRun * math::Tan(math::DegreesToRadians(DipSlope));
    const Vec2d dip[] = {Vec2d(-LedgeLength, 0.0), Vec2d(0.0, 0.0), Vec2d(DipRun, bottom),
                         Vec2d(2.0 * DipRun, 0.0), Vec2d(LedgeLength, 0.0)};
    const Vec2d hump[] = {Vec2d(-LedgeLength, 0.0), Vec2d(0.0, 0.0), Vec2d(20.0, 1.4),
                          Vec2d(30.0, -2.24), Vec2d(LedgeLength, -2.24)};
    for (const Span<const Vec2d> lines : {Span<const Vec2d>(dip), Span<const Vec2d>(hump)}) {
        for (const bool narrow : {false, true}) {
            LedgeScene scene;
            REQUIRE(scene.scene);
            BodyShapeElement ground[] = {BodyShapeElement::DeformableTriangleMesh(
                MakeStrip(lines, narrow ? NarrowHalfWidth : LedgeHalfWidth))};
            ground[0].doubleSided = true;
            REQUIRE(scene.Add(ground));
            const Vec3d from(-0.25 * LedgeLength, narrow ? 0.0 : start.y, start.z);
            const Array<HitResult> hits =
                scene.TraceAll(from, delta,
                               CollisionShape::Box(Vec3d(
                                   ProbeRadius, narrow ? NarrowReach : ProbeRadius, ProbeRadius)));
            REQUIRE(!hits.IsEmpty());
            for (const HitResult& hit : hits) {
                CHECK(hit.startPenetrating);
                CHECK(scene.Faces(hit.normal, Vec3d(0.0, 0.0, 1.0)));
            }
        }
    }
}

// 긴 삼각형들이 한 꼭짓점에 모이며 4도씩 가팔라져도, 바닥에서 5도 넘게 꺾인 첫 삼각형에 멈춘다.
// 모두 같은 높은 꼭짓점을 가지므로, 이웃의 꼭대기를 넘지 않는다고 버리면 46도 비탈까지 지나간다.
TEST(PhysicsSweepFace_AllSteepeningFan) {
    constexpr double FloorDepth = 3.0;
    constexpr double FirstSteepReach = 20.0;
    LedgeScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement ground[] = {BodyShapeElement::DeformableTriangleMesh(MakeSteepeningFan())};
    ground[0].doubleSided = true;
    REQUIRE(scene.Add(ground));
    const Array<HitResult> hits =
        scene.TraceAll(Vec3d(-160.0, -40.0, ProbeRadius - FloorDepth), Vec3d(250.0, 0.0, 2.5),
                       CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius)));
    const HitResult* const stop = FirstStop(hits);
    REQUIRE(stop != nullptr);
    CHECK(stop->normal.x < 0.0);
    const double front = stop->location.x + ProbeRadius;
    CHECK(front > 0.0 && front < FirstSteepReach);
}

// 촘촘한 바닥에 놓인 상자는 닿은 삼각형이 많다. 시작한 자리에서 닿은 hit의 법선이 모두 바닥의
// 것이다. 간격이 있으면 떠나거나 나란한 이동은 맞지 않을 수 있다. 바닥과 한 평면에서 나란히 가면
// Jolt가 앞쪽 삼각형에 옆을 보는 hit를 더 내기도 한다(4.5.3절의 한계).
TEST(PhysicsSweepFace_AllTouchingDenseFloor) {
    constexpr uint32 Cells = 24;
    constexpr double CellSize = 5.0;
    constexpr double Gaps[] = {0.0, 0.005};
    constexpr double TouchNormalTolerance = 5.0e-3;
    const Vec3d up(0.0, 0.0, 1.0);
    LedgeScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement ground[] = {
        BodyShapeElement::DeformableTriangleMesh(MakeFlatGrid(Cells, CellSize))};
    ground[0].doubleSided = true;
    REQUIRE(scene.Add(ground));
    for (const double gap : Gaps) {
        // 상자의 옆면이 칸의 줄과 겹치지 않는다.
        const Vec3d start(52.0, 53.0, ProbeRadius + gap);
        for (const Vec3d& direction : {Forward, up, Down}) {
            const Array<HitResult> hits =
                scene.TraceAll(start, direction * ProbeRadius,
                               CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius)));
            const bool along = direction.z == 0.0;
            CHECK(!hits.IsEmpty() || (gap > 0.0 && direction.z >= 0.0));
            CHECK(hits.IsEmpty() || hits[0].time <= LedgeTolerance);
            for (const HitResult& hit : hits) {
                CHECK((along && hit.time > LedgeTolerance) ||
                      (hit.normal - up).Length() <= TouchNormalTolerance);
            }
        }
    }
}

// 닿기만 한 채 시작한 상자의 법선은 닿은 면의 것이다. Jolt cast는 이때 sweep을 마주 보는 방향을
// 돌려준다. 볼록·메시·heightfield가 같다. 간격이 있으면 떠나거나 나란한 이동은 맞지 않을 수 있다.
TEST(PhysicsSweepFace_TouchingBoxNormal) {
    const Vec3d up(0.0, 0.0, 1.0);
    const CollisionShape box = CollisionShape::Box(Vec3d(ProbeRadius, ProbeRadius, ProbeRadius));
    const Vec3d corners[] = {{0.0, -LedgeHalfWidth, 0.0},
                             {0.0, LedgeHalfWidth, 0.0},
                             {LedgeLength, -LedgeHalfWidth, 0.0},
                             {LedgeLength, LedgeHalfWidth, 0.0},
                             {0.0, -LedgeHalfWidth, -LedgeDrop},
                             {0.0, LedgeHalfWidth, -LedgeDrop},
                             {LedgeLength, -LedgeHalfWidth, -LedgeDrop},
                             {LedgeLength, LedgeHalfWidth, -LedgeDrop}};
    LedgeMesh top;
    top.front = false;
    BodyShapeElement grounds[] = {
        HullElement(corners), LedgeElement(top),
        LedgeRuntimeShapes ? BodyShapeElement::Heightfield(MakeFlatField()) : LedgeElement(top)};
    grounds[1].doubleSided = true;
    grounds[2].doubleSided = true;
    // 놓인 자리와, 접촉 허용 오차(0.01 cm) 안에서 떨어진 자리다.
    constexpr double Gaps[] = {0.0, 0.005};
    constexpr double TouchNormalTolerance = 5.0e-3;
    for (const BodyShapeElement& ground : grounds) {
        LedgeScene scene;
        REQUIRE(scene.scene);
        REQUIRE(scene.Add(Span<const BodyShapeElement>(&ground, 1)));
        for (const double gap : Gaps) {
            const Vec3d start(0.5 * LedgeDrop, 0.3 * LedgeDrop, ProbeRadius + gap);
            for (const Vec3d& direction : {up, Forward, Down}) {
                HitResult hit;
                if (!scene.TryTrace(start, direction * SweepReach, box, hit)) {
                    CHECK(gap > 0.0 && direction.z >= 0.0);
                    continue;
                }

                CHECK(hit.time <= LedgeTolerance);
                CHECK((hit.normal - up).Length() <= TouchNormalTolerance);
                CHECK(hit.penetrationDepth <= PointTolerance);
            }
        }
    }
}

} // namespace physics_sweep_face_tests_file
