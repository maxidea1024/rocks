// Physics 모듈 PH6e1 장면 공유 형상 시험이다(Docs/Design/PhysicsModule 2.4절·7.1.30절): hull·삼각형
// 메시 안쪽 형상을 원천 동일성 키로 나누고, 표지는 body 감싸기에 두며, 항목은 쓰는 body가 있는 동안
// 산다. Release 구성은 실행 중 hull·메시를 만들지 않는다(쿠킹 형상 PH6e3).
#include "../Private/JoltBodyBuild.h"
#include "../Private/JoltPhysicsScene.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>

namespace physics_shared_shape_scene_tests_file {

using namespace rocks;

namespace {

constexpr uint32 TestMaxBodies = 16;
constexpr uint32 TestMaxBodyPairs = 64;
constexpr uint32 TestMaxContactConstraints = 64;
constexpr uint32 TestTempAllocatorBytes = 1024u * 1024u;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
// 실행 중 hull·메시 형상을 만드는 구성인지다(Release는 거부 — 7.1.27·7.1.29절).
constexpr bool RuntimeShapes = ROCKS_BUILD_RELEASE == 0;

// 메시: x = MeshX 평면의 사각형(삼각형 둘, 앞면 −X), y·z ∈ [0, MeshEdge]다.
constexpr double MeshX = 100.0;
constexpr double MeshEdge = 20.0;
constexpr double RayInside = 5.0;
constexpr double RayLength = 300.0;
// 두 번째 body의 y 자리와 그 body 상자 원소의 z 자리(ray 길에서 비킨다)다.
constexpr double SecondBodyY = 300.0;
constexpr double AsideBoxZ = 500.0;
constexpr double AsideBoxHalf = 5.0;
constexpr double DoubleScale = 2.0;
constexpr double DistanceTolerance = 0.05; // cm
// hull: 작은 정육면체(반폭 10 — UE margin이 상한 아래라 radius가 scale과 무관)와 큰
// 정육면체(반폭 150 — margin 상한 10 cm에 걸려 radius가 scale을 따른다)다.
constexpr double SmallHullHalf = 10.0;
constexpr double LargeHullHalf = 150.0;
constexpr double HullSpacing = 1000.0;
constexpr double MassTolerance = 1.0e-3; // 상대(Jolt float 부피)
// 메시 뒤(x > MeshX)에서 −X로 쏘는 ray의 시작 x다(뒷면 — 7.1.29절 PH6d2).
constexpr double BehindX = 200.0;
// Jolt body 수 초과 시험의 장면 body 상한이다.
constexpr uint32 TightMaxBodies = 1;

Allocator& DataAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

PhysicsSettings TestSettings(uint32 maxBodies = TestMaxBodies) noexcept {
    PhysicsSettings settings;
    settings.maxBodies = maxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

SharedPtr<TriangleMeshData> QuadMesh(usize vertexCount = 4) noexcept {
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(DataAllocator(), DataAllocator());
    if (!mesh) {
        return {};
    }

    TriangleMeshData& data = *mesh.Value();
    const Vec3d corners[] = {Vec3d(MeshX, 0.0, 0.0), Vec3d(MeshX, MeshEdge, 0.0),
                             Vec3d(MeshX, MeshEdge, MeshEdge), Vec3d(MeshX, 0.0, MeshEdge)};
    // 기하 앞면 순서(−X 법선 — 어댑터 경계 4절): (1, 0, 2)·(2, 0, 3).
    const uint32 indices[] = {1u, 0u, 2u, 2u, 0u, 3u};
    bool filled = true;
    for (usize corner = 0; corner < vertexCount && corner < 4; ++corner) {
        filled = filled && data.vertices.TryPushBack(corners[corner]).IsOk();
    }

    for (const uint32 index : indices) {
        filled = filled && data.indices.TryPushBack(index).IsOk();
    }

    return filled ? Move(mesh.Value()) : SharedPtr<TriangleMeshData>{};
}

SharedPtr<ConvexHullPoints> CubePoints(double half) noexcept {
    auto points = SharedPtr<ConvexHullPoints>::TryMake(DataAllocator(), DataAllocator());
    if (!points) {
        return {};
    }

    bool filled = true;
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3d point((corner & 1) != 0 ? half : -half, (corner & 2) != 0 ? half : -half,
                          (corner & 4) != 0 ? half : -half);
        filled = filled && points.Value()->points.TryPushBack(point).IsOk();
    }

    return filled ? Move(points.Value()) : SharedPtr<ConvexHullPoints>{};
}

struct SharedScene {
    explicit SharedScene(uint32 maxBodies = TestMaxBodies) noexcept {
        auto created =
            physics::JoltPhysicsScene::Create(allocator, TestSettings(maxBodies), nullptr);
        if (created) {
            scene = Move(created.Value());
        }
    }

    Result<PhysicsBodyHandle> TryAdd(Span<const BodyShapeElement> elements, const Vec3d& at,
                                     const Vec3d& scale, BodyMotion motion) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.worldTransform.translation = at;
        desc.worldTransform.scale = scale;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        return scene->CreateBody(desc);
    }

    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements, const Vec3d& at,
                          const Vec3d& scale = Vec3d(1.0, 1.0, 1.0),
                          BodyMotion motion = BodyMotion::Static) noexcept {
        auto created = TryAdd(elements, at, scale, motion);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    uint32 SharedCount() const noexcept {
        return scene->Stats().sharedShapes;
    }

    // start에서 end로 쏜 line trace의 첫 hit다(complex면 traceComplex).
    bool Trace(const Vec3d& start, const Vec3d& end, bool complex, HitResult& hit) noexcept {
        const QueryFilter filter =
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
        QueryParams params;
        params.traceComplex = complex;
        auto traced = scene->TraceLine(start, end, filter, params, TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    }

    // y·z 자리에서 +X로 쏜 line trace의 첫 hit다.
    bool TraceX(double y, double z, HitResult& hit) noexcept {
        const Vec3d start(0.0, y, z);
        return Trace(start, start + Vec3d(RayLength, 0.0, 0.0), false, hit);
    }

    double Mass(PhysicsBodyHandle body) noexcept {
        auto read = scene->ReadKinematics(body);
        CHECK(read);
        return read ? read.Value().mass : 0.0;
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    uint32 tags = 0;
};

ObjectHandle ComponentOf(uint32 tag) noexcept {
    return ObjectHandle{FakeRegistry, tag, FakeGeneration};
}

// UE 질량 규칙이다(재질 RaiseMassToPower, 하한 1 g — 7.1.15절).
double UnrealMass(double raw) noexcept {
    return math::Max(deterministic::Pow(raw, physics::DefaultPhysicalMaterialRaiseMassToPower),
                     physics::MinBodyMassKilograms);
}

bool NearRelative(double value, double expected) noexcept {
    return math::Abs(value - expected) <= MassTolerance * math::Abs(expected);
}

} // namespace

// 같은 메시 원천을 쓰는 body는 안쪽 형상 하나를 나누고(scale이 달라도 — scale은 감싸기), hit의
// 컴포넌트·원소 번호는 body마다 제 값이다(단독 메시 0, 상자 뒤 메시 1). 항목은 마지막 body를 없앨
// 때 지워진다.
TEST(Physics_SharedShapeMeshAcrossBodies) {
    if constexpr (!RuntimeShapes) {
        return;
    }

    SharedScene scene;
    REQUIRE(scene.scene);
    const SharedPtr<TriangleMeshData> mesh = QuadMesh();
    REQUIRE(mesh);
    const BodyShapeElement alone[] = {BodyShapeElement::TriangleMesh(mesh)};
    BodyShapeElement aside = BodyShapeElement::Box(Vec3d(AsideBoxHalf, AsideBoxHalf, AsideBoxHalf));
    aside.center = Vec3d(0.0, 0.0, AsideBoxZ);
    const BodyShapeElement withBox[] = {aside, BodyShapeElement::TriangleMesh(mesh)};
    const PhysicsBodyHandle first = scene.Add(alone, Vec3d::Zero());
    const PhysicsBodyHandle second = scene.Add(withBox, Vec3d(0.0, SecondBodyY, 0.0));
    const PhysicsBodyHandle scaled = scene.Add(alone, Vec3d(0.0, -SecondBodyY, 0.0),
                                               Vec3d(DoubleScale, DoubleScale, DoubleScale));
    REQUIRE(!first.IsNull() && !second.IsNull() && !scaled.IsNull());
    CHECK(scene.SharedCount() == 1);

    HitResult hit;
    REQUIRE(scene.TraceX(RayInside, RayInside, hit));
    CHECK(hit.component == ComponentOf(1));
    CHECK(hit.elementIndex == 0);
    CHECK(math::Abs(hit.impactPoint.x - MeshX) <= DistanceTolerance);
    CHECK(hit.impactNormal.x < 0.0);
    REQUIRE(scene.TraceX(SecondBodyY + RayInside, RayInside, hit));
    CHECK(hit.component == ComponentOf(2));
    CHECK(hit.elementIndex == 1);
    REQUIRE(scene.TraceX(-SecondBodyY + RayInside, RayInside, hit));
    CHECK(hit.component == ComponentOf(3));
    CHECK(math::Abs(hit.impactPoint.x - MeshX * DoubleScale) <= DistanceTolerance);

    scene.scene->DestroyBody(first);
    CHECK(scene.SharedCount() == 1);
    REQUIRE(scene.TraceX(SecondBodyY + RayInside, RayInside, hit));
    CHECK(hit.component == ComponentOf(2));
    scene.scene->DestroyBody(second);
    CHECK(scene.SharedCount() == 1);
    scene.scene->DestroyBody(scaled);
    CHECK(scene.SharedCount() == 0);
}

// 형상 교체(크기 변경·운동 전환·형상 값)는 같은 원천의 항목을 다시 쓰고, 원천이 바뀌면 옛 항목을
// 지운다.
TEST(Physics_SharedShapeReusedAcrossShapeChanges) {
    if constexpr (!RuntimeShapes) {
        return;
    }

    SharedScene scene;
    REQUIRE(scene.scene);
    const SharedPtr<TriangleMeshData> mesh = QuadMesh();
    REQUIRE(mesh);
    // 운동 규칙 원소라 운동 전환이 형상을 다시 만든다(7.1.29절 PH6d1b — ComplexAsSimple 메시).
    BodyShapeElement ruled = BodyShapeElement::TriangleMesh(mesh);
    ruled.motionRule = BodyElementMotionRule::NoSimpleWhenDynamic;
    const BodyShapeElement alone[] = {ruled};
    const PhysicsBodyHandle body =
        scene.Add(alone, Vec3d::Zero(), Vec3d(1.0, 1.0, 1.0), BodyMotion::Kinematic);
    REQUIRE(!body.IsNull());
    CHECK(scene.SharedCount() == 1);

    Transform bigger;
    bigger.scale = Vec3d(DoubleScale, DoubleScale, DoubleScale);
    scene.scene->SetBodyTransform(body, bigger, TeleportMode::TeleportPhysics);
    CHECK(scene.SharedCount() == 1);
    HitResult hit;
    REQUIRE(scene.TraceX(RayInside, RayInside, hit));
    CHECK(math::Abs(hit.impactPoint.x - MeshX * DoubleScale) <= DistanceTolerance);

    // Dynamic 메시는 물리 Warning을 남긴다(7.1.29절). 단순 역할이 빠졌다가 돌아온다.
    scene.scene->SetBodyMotion(body, BodyMotion::Dynamic, false);
    CHECK(scene.SharedCount() == 1);
    CHECK(!scene.TraceX(RayInside, RayInside, hit));
    scene.scene->SetBodyMotion(body, BodyMotion::Kinematic, false);
    CHECK(scene.SharedCount() == 1);
    REQUIRE(scene.TraceX(RayInside, RayInside, hit));

    // 다른 원천으로 바꾸면 옛 항목은 쓰는 body가 없어 지워진다.
    const SharedPtr<TriangleMeshData> other = QuadMesh();
    REQUIRE(other);
    const BodyShapeElement replaced[] = {BodyShapeElement::TriangleMesh(other)};
    REQUIRE(scene.scene->SetBodyGeometry(body, replaced));
    CHECK(scene.SharedCount() == 1);
    scene.scene->DestroyBody(body);
    CHECK(scene.SharedCount() == 0);
}

// hull 키: 같은 radius면 scale이 달라도 나누고(작은 정육면체 — margin이 상한 아래), radius가 다르면
// 따로다(큰 정육면체 — 상한 10 cm를 scale로 나눈다). 질량에 넣는지(밀도)도 키다. 공유 hull body의
// 질량은 같은 크기 상자 body와 같고, 질량에 넣지 않는 hull body는 UE 대체 질량이다.
TEST(Physics_SharedShapeHullKeys) {
    if constexpr (!RuntimeShapes) {
        return;
    }

    SharedScene scene;
    REQUIRE(scene.scene);
    const SharedPtr<ConvexHullPoints> small = CubePoints(SmallHullHalf);
    const SharedPtr<ConvexHullPoints> large = CubePoints(LargeHullHalf);
    REQUIRE(small && large);
    const BodyShapeElement smallHull[] = {BodyShapeElement::Convex(small)};
    const BodyShapeElement largeHull[] = {BodyShapeElement::Convex(large)};
    const Vec3d unit(1.0, 1.0, 1.0);
    const Vec3d doubled(DoubleScale, DoubleScale, DoubleScale);
    const PhysicsBodyHandle a = scene.Add(smallHull, Vec3d::Zero(), unit, BodyMotion::Dynamic);
    const PhysicsBodyHandle b =
        scene.Add(smallHull, Vec3d(HullSpacing, 0.0, 0.0), unit, BodyMotion::Dynamic);
    REQUIRE(!a.IsNull() && !b.IsNull());
    CHECK(scene.SharedCount() == 1);
    const BodyShapeElement box[] = {
        BodyShapeElement::Box(Vec3d(SmallHullHalf, SmallHullHalf, SmallHullHalf))};
    const PhysicsBodyHandle boxBody =
        scene.Add(box, Vec3d(0.0, 0.0, -HullSpacing), unit, BodyMotion::Dynamic);
    REQUIRE(!boxBody.IsNull());
    CHECK(NearRelative(scene.Mass(a), scene.Mass(boxBody)));
    CHECK(NearRelative(scene.Mass(b), scene.Mass(boxBody)));
    REQUIRE(!scene.Add(smallHull, Vec3d(2.0 * HullSpacing, 0.0, 0.0), doubled).IsNull());
    CHECK(scene.SharedCount() == 1);

    REQUIRE(!scene.Add(largeHull, Vec3d(0.0, HullSpacing, 0.0), unit).IsNull());
    REQUIRE(!scene.Add(largeHull, Vec3d(0.0, 2.0 * HullSpacing, 0.0), doubled).IsNull());
    CHECK(scene.SharedCount() == 3);

    BodyShapeElement massless = BodyShapeElement::Convex(small);
    massless.contributeToMass = false;
    const BodyShapeElement masslessHull[] = {massless};
    const PhysicsBodyHandle masslessBody =
        scene.Add(masslessHull, Vec3d(0.0, 0.0, HullSpacing), unit, BodyMotion::Dynamic);
    REQUIRE(!masslessBody.IsNull());
    CHECK(scene.SharedCount() == 4);
    CHECK(NearRelative(scene.Mass(masslessBody), UnrealMass(physics::FallbackBodyMassKilograms)));
    CHECK(NearRelative(scene.Mass(b), scene.Mass(boxBody)));
}

// 질의 역할·양면 표지는 원소(body 감싸기) 값이라 같은 원천을 나눠도 body마다 다르다: 양면 complex
// 전용 메시는 뒤에서 complex trace에만 맞고, 단면 메시는 뒤에서 맞지 않고 앞에서 맞는다. 한 body의
// 같은 원천 원소 둘도 항목 하나다.
TEST(Physics_SharedShapeTagsPerBody) {
    if constexpr (!RuntimeShapes) {
        return;
    }

    SharedScene scene;
    REQUIRE(scene.scene);
    const SharedPtr<TriangleMeshData> mesh = QuadMesh();
    REQUIRE(mesh);
    BodyShapeElement doubleComplex = BodyShapeElement::TriangleMesh(mesh);
    doubleComplex.doubleSided = true;
    doubleComplex.simpleQuery = false;
    const BodyShapeElement first[] = {doubleComplex};
    const BodyShapeElement twice[] = {BodyShapeElement::TriangleMesh(mesh),
                                      BodyShapeElement::TriangleMesh(mesh)};
    REQUIRE(!scene.Add(first, Vec3d::Zero()).IsNull());
    const PhysicsBodyHandle second = scene.Add(twice, Vec3d(0.0, SecondBodyY, 0.0));
    REQUIRE(!second.IsNull());
    CHECK(scene.SharedCount() == 1);

    const Vec3d behind(BehindX, RayInside, RayInside);
    const Vec3d front = behind - Vec3d(RayLength, 0.0, 0.0);
    HitResult hit;
    REQUIRE(scene.Trace(behind, front, true, hit));
    CHECK(hit.component == ComponentOf(1));
    CHECK(hit.impactNormal.x > 0.0);
    CHECK(!scene.Trace(behind, front, false, hit));
    CHECK(!scene.Trace(front, behind, false, hit));

    const Vec3d secondOffset(0.0, SecondBodyY, 0.0);
    CHECK(!scene.Trace(behind + secondOffset, front + secondOffset, false, hit));
    REQUIRE(scene.Trace(front + secondOffset, behind + secondOffset, false, hit));
    CHECK(hit.component == ComponentOf(2));
    CHECK(hit.impactNormal.x < 0.0);

    scene.scene->DestroyBody(second);
    CHECK(scene.SharedCount() == 1);
}

// body 만들기가 실패하면(뒤 원소가 거부) 앞 원소가 새로 넣은 항목도 지운다.
TEST(Physics_SharedShapeReleasedOnFailedCreate) {
    if constexpr (!RuntimeShapes) {
        return;
    }

    SharedScene scene;
    REQUIRE(scene.scene);
    const SharedPtr<TriangleMeshData> valid = QuadMesh();
    // 정점 2개라 거부된다(7.1.29절 — Warning).
    const SharedPtr<TriangleMeshData> broken = QuadMesh(2);
    REQUIRE(valid && broken);
    const BodyShapeElement both[] = {BodyShapeElement::TriangleMesh(valid),
                                     BodyShapeElement::TriangleMesh(broken)};
    CHECK(!scene.TryAdd(both, Vec3d::Zero(), Vec3d(1.0, 1.0, 1.0), BodyMotion::Static));
    CHECK(scene.SharedCount() == 0);

    // 형상 값 교체가 실패하면 옛 항목만 남는다(새 원천 항목은 지운다).
    const BodyShapeElement alone[] = {BodyShapeElement::TriangleMesh(valid)};
    const PhysicsBodyHandle body = scene.Add(alone, Vec3d::Zero());
    REQUIRE(!body.IsNull());
    const SharedPtr<TriangleMeshData> fresh = QuadMesh();
    REQUIRE(fresh);
    const BodyShapeElement freshAndBroken[] = {BodyShapeElement::TriangleMesh(fresh),
                                               BodyShapeElement::TriangleMesh(broken)};
    CHECK(!scene.scene->SetBodyGeometry(body, freshAndBroken));
    CHECK(scene.SharedCount() == 1);
    HitResult hit;
    REQUIRE(scene.TraceX(RayInside, RayInside, hit));
    scene.scene->DestroyBody(body);
    CHECK(scene.SharedCount() == 0);
}

// 형상을 만든 뒤 Jolt body 수 초과로 실패해도 새 항목을 지운다(형상을 쥔 지역 값이 먼저 놓인다).
TEST(Physics_SharedShapeReleasedOnBodyCapacity) {
    if constexpr (!RuntimeShapes) {
        return;
    }

    SharedScene scene(TightMaxBodies);
    REQUIRE(scene.scene);
    const BodyShapeElement box[] = {
        BodyShapeElement::Box(Vec3d(AsideBoxHalf, AsideBoxHalf, AsideBoxHalf))};
    REQUIRE(!scene.Add(box, Vec3d(0.0, 0.0, AsideBoxZ)).IsNull());
    const SharedPtr<TriangleMeshData> mesh = QuadMesh();
    REQUIRE(mesh);
    const BodyShapeElement alone[] = {BodyShapeElement::TriangleMesh(mesh)};
    CHECK(!scene.TryAdd(alone, Vec3d::Zero(), Vec3d(1.0, 1.0, 1.0), BodyMotion::Static));
    CHECK(scene.SharedCount() == 0);
}

} // namespace physics_shared_shape_scene_tests_file
