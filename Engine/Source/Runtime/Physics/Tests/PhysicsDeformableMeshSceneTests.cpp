// Physics 모듈 PH9e2b1 deformable 삼각형 메시 시험이다(Docs/Design/PhysicsModule 9.9.1절 — 스킨
// 메시 per-poly 충돌의 정점 교체, UE UpdateTriMeshVertices): 교체한 정점을 질의가 따르고, 깨우지
// 않고, 질량이 그대로이고, 공유 형상 캐시 밖이다. 처음 만들 때만 Warning이고 교체·다시 만들기는
// 조용하며 그 자세에서 퇴화한 삼각형만 빠진다. 조건을 어기면 이전 형상을 둔다. Release에서도
// 만든다(실행 중 메시 금지의 예외). 운동·재질 다시 만들기도 조용하고, 새 원천을 넣으면 다시
// Warning이다.
#include "../Private/JoltPhysicsScene.h"
#include "../Private/JoltPreparedShape.h"
#include "../Private/JoltRuntime.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapePrepare.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/OsThread.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/CookedShape.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>

namespace physics_deformable_mesh_scene_tests_file {

using namespace rocks;

namespace {

constexpr uint32 DeformMaxBodies = 16;
constexpr uint32 DeformMaxBodyPairs = 64;
constexpr uint32 DeformMaxContacts = 64;
constexpr uint32 DeformTempBytes = 1024u * 1024u;
constexpr uint64 DeformRegistry = 1;
constexpr uint32 DeformGeneration = 1;
// 메시: x = DeformMeshX 평면의 사각형(삼각형 둘, 앞면 −X), y·z ∈ [0, DeformEdge]다. 삼각형 0은
// y ≥ z 쪽, 삼각형 1은 z ≥ y 쪽이다.
constexpr double DeformMeshX = 100.0;
constexpr double DeformEdge = 20.0;
constexpr double DeformNear = 5.0;
constexpr double DeformFar = 15.0;
// 교체 자세의 x 이동이다.
constexpr double DeformShift = 50.0;
constexpr double DeformRayLength = 1000.0;
constexpr double DeformScale = 2.0;
constexpr double DeformTolerance = 0.05; // cm
// hull의 둥근 모서리가 상한(PhysicsSettings::collisionMarginMax)에 걸리는 scale이다.
constexpr double DeformCappedScale = 100.0;
// 두 번째 원소(상자)의 반폭과 z 자리(ray 길에서 비킨다)다.
constexpr double DeformBoxHalf = 5.0;
constexpr double DeformBoxZ = 500.0;
constexpr double DeformHullX = 50.0;
constexpr uint32 DeformHullCorners = 8;
// 할당 실패 시험이 돌 횟수의 상한이다.
constexpr uint64 DeformMaxFailures = 256;
// 사각형 정점 수와 퇴화 삼각형을 더한 index다(처음 퇴화 Warning).
constexpr usize DeformQuadVertices = 4;
constexpr uint32 DeformQuadIndices[] = {1u, 0u, 2u, 2u, 0u, 3u};
constexpr uint32 DeformDegenerateIndices[] = {0u, 1u, 1u};
// 질량 다시 계산을 부르는 밀도(g/cm^3 — 기본 값과 다르다)다.
constexpr double DeformDenseMaterial = 7.0;
// Release는 실행 중 삼각형 메시를 만들지 않는다(deformable만 예외 — 9.9.1절).
constexpr bool DeformRuntimeMeshes = ROCKS_BUILD_RELEASE == 0;

Allocator& DeformAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

Vec3d DeformCorner(usize corner, double x) noexcept {
    const double y = corner == 1 || corner == 2 ? DeformEdge : 0.0;
    const double z = corner >= 2 ? DeformEdge : 0.0;
    return Vec3d(x, y, z);
}

// 사각형 메시다(withDegenerate면 index 퇴화 삼각형 하나를 더한다).
SharedPtr<TriangleMeshData> DeformQuad(bool withDegenerate = false) noexcept {
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(DeformAllocator(), DeformAllocator());
    if (!mesh) {
        return {};
    }

    TriangleMeshData& data = *mesh.Value();
    bool filled = true;
    for (usize corner = 0; corner < DeformQuadVertices; ++corner) {
        filled = filled && data.vertices.TryPushBack(DeformCorner(corner, DeformMeshX)).IsOk();
    }

    for (const uint32 index : DeformQuadIndices) {
        filled = filled && data.indices.TryPushBack(index).IsOk();
    }

    for (const uint32 index : DeformDegenerateIndices) {
        filled = filled && (!withDegenerate || data.indices.TryPushBack(index).IsOk());
    }

    return filled ? Move(mesh.Value()) : SharedPtr<TriangleMeshData>{};
}

// (DeformHullX, 0, DeformBoxZ)에 놓인 정육면체의 꼭짓점이다.
SharedPtr<ConvexHullPoints> DeformHull() noexcept {
    auto points = SharedPtr<ConvexHullPoints>::TryMake(DeformAllocator(), DeformAllocator());
    if (!points) {
        return {};
    }

    for (uint32 corner = 0; corner < DeformHullCorners; ++corner) {
        const Vec3d point(DeformHullX + ((corner & 1) != 0 ? DeformBoxHalf : -DeformBoxHalf),
                          (corner & 2) != 0 ? DeformBoxHalf : -DeformBoxHalf,
                          DeformBoxZ + ((corner & 4) != 0 ? DeformBoxHalf : -DeformBoxHalf));
        if (!points.Value()->points.TryPushBack(point)) {
            return {};
        }
    }

    return Move(points.Value());
}

class DeformWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning) {
            const StringView message(event.message);
            if (message.Contains("Triangle mesh collision", StringComparison::CaseSensitive)) {
                ++count;
                ++triangleMesh;
            } else if (message.Contains("Collision element", StringComparison::CaseSensitive)) {
                ++count;
            }
        }

        return Result<void>::Success();
    }

    // 충돌 원소의 Warning이다(장면 만들기나 앞 시험이 남긴 다른 Warning은 세지 않는다).
    uint32 count = 0;
    // 삼각형 메시 만들기의 Warning(거부·나눔·버린 삼각형)이다.
    uint32 triangleMesh = 0;
};

struct DeformScene {
    explicit DeformScene(Allocator& sceneAllocator = DeformAllocator()) noexcept {
        PhysicsSettings physics;
        physics.maxBodies = DeformMaxBodies;
        physics.maxBodyPairs = DeformMaxBodyPairs;
        physics.maxContactConstraints = DeformMaxContacts;
        physics.tempAllocatorBytes = DeformTempBytes;
        auto created = physics::JoltPhysicsScene::Create(sceneAllocator, physics, nullptr);
        if (created) {
            scene = Move(created.Value());
        }

        settings.enableGravity = false;
    }

    Result<PhysicsBodyHandle> TryAdd(Span<const BodyShapeElement> elements,
                                     BodyMotion motion = BodyMotion::Static) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{DeformRegistry, ++tags, DeformGeneration};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        return scene->CreateBody(desc);
    }

    // (0, y, z)에서 +X로 쏜 line trace의 첫 hit x다(없으면 거짓).
    bool TraceX(double y, double z, double& x) noexcept {
        const QueryFilter filter =
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic) |
                                       CollisionObjectTypeBit(CollisionChannel::WorldDynamic));
        QueryParams params;
        params.traceComplex = true;
        const Vec3d start(0.0, y, z);
        HitResult hit;
        auto traced = scene->TraceLine(start, start + Vec3d(DeformRayLength, 0.0, 0.0), filter,
                                       params, TraceMode::First, &hit, nullptr);
        x = hit.impactPoint.x;
        return traced && traced.Value();
    }

    bool HitsAt(double y, double z, double expectedX) noexcept {
        double x = 0.0;
        return TraceX(y, z, x) && math::Abs(x - expectedX) <= DeformTolerance;
    }

    bool Misses(double y, double z) noexcept {
        double x = 0.0;
        return !TraceX(y, z, x);
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    uint32 tags = 0;
};

// 사각형 정점을 x로 옮긴 값이다.
void DeformPose(double x, Vec3d (&out)[DeformQuadVertices]) noexcept {
    for (usize corner = 0; corner < DeformQuadVertices; ++corner) {
        out[corner] = DeformCorner(corner, x);
    }
}

struct DeformLogs {
    DeformLogs() noexcept : logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    uint32 TriangleMeshCount() noexcept {
        (void)logs.Pump();
        return warnings.triangleMesh;
    }

    DeformWarnings warnings;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

} // namespace

// 9.9.1절 PH9e2b1: 교체한 정점을 trace가 따르고(scale을 바꿔 다시 만들어도 교체 값), 공유 형상
// 캐시에 들지 않는다. 동적 body는 재운 채 그대로이고 자리·질량·질량 중심·속도도 그대로다.
TEST(Physics_DeformableReplaceFollowsVertices) {
    DeformScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement mesh[] = {BodyShapeElement::DeformableTriangleMesh(DeformQuad())};
    REQUIRE(mesh[0].triangles);
    auto created = scene.TryAdd(mesh);
    REQUIRE(created);
    const PhysicsBodyHandle body = created.Value();
    CHECK(scene.scene->Stats().sharedShapes == 0);
    CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX));
    Vec3d moved[DeformQuadVertices];
    DeformPose(DeformMeshX + DeformShift, moved);
    REQUIRE(scene.scene->ReplaceDeformableVertices(body, Span<const Vec3d>(moved)));
    CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX + DeformShift));
    CHECK(scene.HitsAt(DeformNear, DeformFar, DeformMeshX + DeformShift));
    CHECK(scene.scene->Stats().sharedShapes == 0);
    // 호출자 원천은 그대로다.
    CHECK(mesh[0].triangles->vertices[0].x == DeformMeshX);
    Transform bigger;
    bigger.scale = Vec3d(DeformScale, DeformScale, DeformScale);
    scene.scene->SetBodyTransform(body, bigger, TeleportMode::TeleportPhysics);
    CHECK(scene.HitsAt(DeformScale * DeformFar, DeformScale * DeformNear,
                       DeformScale * (DeformMeshX + DeformShift)));

    const BodyShapeElement dynamicMesh[] = {BodyShapeElement::DeformableTriangleMesh(DeformQuad())};
    auto dynamicBody = scene.TryAdd(dynamicMesh, BodyMotion::Dynamic);
    REQUIRE(dynamicBody);
    auto before = scene.scene->ReadKinematics(dynamicBody.Value());
    REQUIRE(before);
    scene.scene->SetBodyAwake(dynamicBody.Value(), false);
    REQUIRE(scene.scene->ReplaceDeformableVertices(dynamicBody.Value(), Span<const Vec3d>(moved)));
    auto after = scene.scene->ReadKinematics(dynamicBody.Value());
    REQUIRE(after);
    CHECK(!after.Value().awake);
    CHECK(after.Value().mass == before.Value().mass);
    CHECK(after.Value().inertia == before.Value().inertia);
    CHECK(after.Value().location == before.Value().location);
    CHECK(after.Value().centerOfMass == before.Value().centerOfMass);
    CHECK(after.Value().linearVelocity == before.Value().linearVelocity);
    CHECK(after.Value().angularVelocityRadians == before.Value().angularVelocityRadians);
}

// 9.9.1절 PH9e2b1: Kinematic body도 교체를 따른다. 운동 전환·재질(밀도) 다시 만들기와 같은 원천을
// 다시 넣는 형상 교체는 퇴화 Warning을 다시 내지 않는다. 새 원천을 넣으면 처음 만들기처럼 한 번
// 낸다.
TEST(Physics_DeformableQuietRebuilds) {
    DeformLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    DeformScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement element = BodyShapeElement::DeformableTriangleMesh(DeformQuad(true));
    REQUIRE(element.triangles);
    element.simpleQuery = true;
    element.motionRule = BodyElementMotionRule::NoSimpleWhenDynamic;
    const BodyShapeElement mesh[] = {element};
    auto created = scene.TryAdd(mesh, BodyMotion::Kinematic);
    REQUIRE(created);
    const PhysicsBodyHandle body = created.Value();
    const ObjectHandle component{DeformRegistry, scene.tags, DeformGeneration};
    CHECK(logs.TriangleMeshCount() == 1u);

    scene.scene->SetBodyMotion(body, BodyMotion::Dynamic, false);
    scene.scene->SetBodyMotion(body, BodyMotion::Kinematic, false);
    BodyMaterial dense;
    dense.density = DeformDenseMaterial;
    scene.scene->SetBodyMaterial(body, component, dense);
    REQUIRE(scene.scene->SetBodyGeometry(body, mesh));
    CHECK(logs.TriangleMeshCount() == 1u);
    CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX));

    Vec3d moved[DeformQuadVertices];
    DeformPose(DeformMeshX + DeformShift, moved);
    REQUIRE(scene.scene->ReplaceDeformableVertices(body, Span<const Vec3d>(moved)));
    CHECK(scene.HitsAt(DeformNear, DeformFar, DeformMeshX + DeformShift));
    CHECK(logs.TriangleMeshCount() == 1u);
    // 정점을 바꾼 뒤 처음 원천을 다시 넣어도 조용하다(칸 원소는 장면 사본이다).
    REQUIRE(scene.scene->SetBodyGeometry(body, mesh));
    CHECK(logs.TriangleMeshCount() == 1u);

    BodyShapeElement fresh = element;
    fresh.triangles = DeformQuad(true);
    REQUIRE(fresh.triangles);
    REQUIRE(scene.scene->SetBodyGeometry(body, Span<const BodyShapeElement>(&fresh, 1)));
    CHECK(logs.TriangleMeshCount() == 2u);
    CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX));
}

// 9.9.1절 PH9e2b1: Release는 실행 중 삼각형 메시를 만들지 않지만 deformable 원소는 만든다(개발
// 구성은 둘 다 만든다).
TEST(Physics_DeformableReleaseException) {
    DeformScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement deformable[] = {BodyShapeElement::DeformableTriangleMesh(DeformQuad())};
    REQUIRE(deformable[0].triangles);
    CHECK(scene.TryAdd(deformable).IsOk());
    const BodyShapeElement plain[] = {BodyShapeElement::TriangleMesh(DeformQuad())};
    REQUIRE(plain[0].triangles);
    auto made = scene.TryAdd(plain);
    if constexpr (DeformRuntimeMeshes) {
        CHECK(made.IsOk());
    } else {
        CHECK(made.Error() == ErrorCode::Unsupported);
    }
}

// 9.9.1절 PH9e2b1: 처음 만들 때 퇴화 삼각형 Warning은 한 번이다. 교체 자세에서 퇴화한 삼각형은
// 조용히 빠지고 나머지는 맞는다. 모든 삼각형이 퇴화하면 InvalidArgument이고 이전 형상이 남는다
// (Warning 없음).
TEST(Physics_DeformableDegenerateTriangles) {
    DeformLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    DeformScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement mesh[] = {BodyShapeElement::DeformableTriangleMesh(DeformQuad(true))};
    REQUIRE(mesh[0].triangles);
    auto created = scene.TryAdd(mesh);
    REQUIRE(created);
    const PhysicsBodyHandle body = created.Value();
    CHECK(logs.Count() == 1u);
    // 정점 3을 정점 0·2의 가운데로 두면 삼각형 1(2, 0, 3)만 퇴화한다.
    Vec3d posed[DeformQuadVertices];
    DeformPose(DeformMeshX, posed);
    posed[3] = (posed[0] + posed[2]) * 0.5;
    REQUIRE(scene.scene->ReplaceDeformableVertices(body, Span<const Vec3d>(posed)));
    CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX));
    CHECK(scene.Misses(DeformNear, DeformFar));
    Transform bigger;
    bigger.scale = Vec3d(DeformScale, DeformScale, DeformScale);
    scene.scene->SetBodyTransform(body, bigger, TeleportMode::TeleportPhysics);
    CHECK(
        scene.HitsAt(DeformScale * DeformFar, DeformScale * DeformNear, DeformScale * DeformMeshX));
    Vec3d collapsed[DeformQuadVertices];
    for (Vec3d& point : collapsed) {
        point = Vec3d(DeformMeshX, 0.0, 0.0);
    }

    CHECK(scene.scene->ReplaceDeformableVertices(body, Span<const Vec3d>(collapsed)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        scene.HitsAt(DeformScale * DeformFar, DeformScale * DeformNear, DeformScale * DeformMeshX));
    CHECK(logs.Count() == 1u);
}

// 9.9.1절 PH9e2b1 거부(이전 형상을 둔다): 정점 수 다름·비유한 값, deformable이 없는 body,
// deformable 원소 둘(DynamicMesh 2.3절), 없앤 body(StaleHandle).
TEST(Physics_DeformableReplaceRejects) {
    DeformScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement mesh[] = {BodyShapeElement::DeformableTriangleMesh(DeformQuad())};
    REQUIRE(mesh[0].triangles);
    auto created = scene.TryAdd(mesh);
    REQUIRE(created);
    const PhysicsBodyHandle body = created.Value();
    Vec3d moved[DeformQuadVertices];
    DeformPose(DeformMeshX + DeformShift, moved);
    CHECK(scene.scene
              ->ReplaceDeformableVertices(body, Span<const Vec3d>(moved, DeformQuadVertices - 1))
              .Error() == ErrorCode::InvalidArgument);
    Vec3d broken[DeformQuadVertices];
    DeformPose(DeformMeshX + DeformShift, broken);
    broken[1].y = platform::PlatformMath::QuietNaN<double>();
    CHECK(scene.scene->ReplaceDeformableVertices(body, Span<const Vec3d>(broken)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX));

    const BodyShapeElement box[] = {
        BodyShapeElement::Box(Vec3d(DeformBoxHalf, DeformBoxHalf, DeformBoxHalf))};
    auto boxBody = scene.TryAdd(box);
    REQUIRE(boxBody);
    CHECK(
        scene.scene->ReplaceDeformableVertices(boxBody.Value(), Span<const Vec3d>(moved)).Error() ==
        ErrorCode::InvalidArgument);

    const BodyShapeElement pair[] = {BodyShapeElement::DeformableTriangleMesh(DeformQuad()),
                                     BodyShapeElement::DeformableTriangleMesh(DeformQuad())};
    auto pairBody = scene.TryAdd(pair);
    REQUIRE(pairBody);
    CHECK(scene.scene->ReplaceDeformableVertices(pairBody.Value(), Span<const Vec3d>(moved))
              .Error() == ErrorCode::InvalidArgument);

    scene.scene->DestroyBody(body);
    CHECK(scene.scene->ReplaceDeformableVertices(body, Span<const Vec3d>(moved)).Error() ==
          ErrorCode::StaleHandle);
}

// DynamicMesh 2.2·2.3절: 실행 중에 만든 hull은 모든 구성에서 body가 되고, 함께 있는 deformable
// 원소의 정점만 바꿔도 그대로 남는다. 원소 차례와 상관없고 공유 hull 하나를 계속 쓴다. 동적 body는
// hull의 질량 그대로다.
TEST(Physics_DeformableReplaceKeepsOtherElements) {
    BodyShapeElement hull = BodyShapeElement::RuntimeConvex(DeformHull());
    REQUIRE(hull.convex);
    const BodyShapeElement mesh = BodyShapeElement::DeformableTriangleMesh(DeformQuad());
    REQUIRE(mesh.triangles);
    const BodyShapeElement orders[][2] = {{hull, mesh}, {mesh, hull}};
    Vec3d moved[DeformQuadVertices];
    DeformPose(DeformMeshX + DeformShift, moved);
    for (const auto& elements : orders) {
        DeformScene scene;
        REQUIRE(scene.scene);
        auto created = scene.TryAdd(elements, BodyMotion::Dynamic);
        REQUIRE(created);
        CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX));
        CHECK(scene.HitsAt(0.0, DeformBoxZ, DeformHullX - DeformBoxHalf));
        CHECK(scene.scene->Stats().sharedShapes == 1);
        auto before = scene.scene->ReadKinematics(created.Value());
        REQUIRE(before);
        REQUIRE(scene.scene->ReplaceDeformableVertices(created.Value(), Span<const Vec3d>(moved)));
        CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX + DeformShift));
        CHECK(scene.HitsAt(0.0, DeformBoxZ, DeformHullX - DeformBoxHalf));
        CHECK(scene.scene->Stats().sharedShapes == 1);
        auto after = scene.scene->ReadKinematics(created.Value());
        REQUIRE(after);
        CHECK(after.Value().mass == before.Value().mass);
        CHECK(after.Value().centerOfMass == before.Value().centerOfMass);
    }
}

// 정점을 바꾸는 도중의 할당 실패는 앞 형상을 둔다.
TEST(Physics_DeformableReplaceKeepsTheShapeOnAllocationFailure) {
    test::NFailAllocator failing(DeformAllocator());
    DeformScene scene(failing);
    REQUIRE(scene.scene);
    const BodyShapeElement elements[] = {BodyShapeElement::RuntimeConvex(DeformHull()),
                                         BodyShapeElement::DeformableTriangleMesh(DeformQuad())};
    REQUIRE(elements[0].convex && elements[1].triangles);
    auto created = scene.TryAdd(elements);
    REQUIRE(created);
    Vec3d moved[DeformQuadVertices];
    DeformPose(DeformMeshX + DeformShift, moved);
    bool replaced = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; !replaced && attempt < DeformMaxFailures; ++attempt) {
        failing.FailOnAttempt(attempt);
        const Result<void> result =
            scene.scene->ReplaceDeformableVertices(created.Value(), Span<const Vec3d>(moved));
        failing.DisableFailure();
        replaced = result.IsOk();
        failures += replaced ? 0 : 1;
        CHECK(replaced || result.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.HitsAt(DeformFar, DeformNear,
                           replaced ? DeformMeshX + DeformShift : DeformMeshX));
    }

    CHECK(replaced && failures > 0);
}

// 9.9.1절 PH9e2b1: deformable은 쿠킹 없는 삼각형 메시만 받는다 — 상자·쿠킹 형상이 있는 원소는
// body를 만들지 않고 Warning을 하나 남긴다.
TEST(Physics_DeformableInvalidElements) {
    DeformLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    DeformScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement box =
        BodyShapeElement::Box(Vec3d(DeformBoxHalf, DeformBoxHalf, DeformBoxHalf));
    box.deformable = true;
    CHECK(scene.TryAdd(Span<const BodyShapeElement>(&box, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count() == 1u);
    BodyShapeElement cooked = BodyShapeElement::DeformableTriangleMesh(DeformQuad());
    auto shape = SharedPtr<CookedShape>::TryMake(DeformAllocator(), DeformAllocator());
    REQUIRE(shape);
    cooked.cooked = Move(shape.Value());
    CHECK(scene.TryAdd(Span<const BodyShapeElement>(&cooked, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count() == 2u);
    CHECK(scene.scene->Stats().bodies == 0);
}

// DynamicMesh 2.2절: 실행 중 소스 표지는 쿠킹 형상이 없는 hull만 받는다. 표지가 없는 hull은
// Release에서 거부된다.
TEST(Physics_RuntimeSourceInvalidElements) {
    DeformLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    DeformScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement box =
        BodyShapeElement::Box(Vec3d(DeformBoxHalf, DeformBoxHalf, DeformBoxHalf));
    box.runtimeSource = true;
    CHECK(scene.TryAdd(Span<const BodyShapeElement>(&box, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count() == 1u);
    BodyShapeElement cooked = BodyShapeElement::RuntimeConvex(DeformHull());
    auto shape = SharedPtr<CookedShape>::TryMake(DeformAllocator(), DeformAllocator());
    REQUIRE(shape);
    cooked.cooked = Move(shape.Value());
    CHECK(scene.TryAdd(Span<const BodyShapeElement>(&cooked, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count() == 2u);
    CHECK(scene.scene->Stats().bodies == 0);
    const BodyShapeElement plain[] = {BodyShapeElement::Convex(DeformHull())};
    CHECK(scene.TryAdd(plain).IsOk() == DeformRuntimeMeshes);
}

namespace {

// 원소와 그 형상을 만들 다른 스레드의 일이다.
struct PrepareJob {
    BodyShapeElement element;
    ErrorCode error = ErrorCode::NotReady;

    static void Run(void* context) noexcept {
        auto& job = *static_cast<PrepareJob*>(context);
        const Result<void> made =
            PrepareBodyShape(job.element, Vec3d(1.0, 1.0, 1.0), PhysicsSettings{});
        job.error = made ? ErrorCode::None : made.Error();
    }
};

// 미리 만든 삼각형 메시를 쥔 참조 수다. 만든 것이 없으면 0이다.
uint32 PreparedMeshUsers(const BodyShapeElement& element) noexcept {
    const JPH::RefConst<JPH::Shape> shape =
        physics::FindPreparedMesh(element, physics::MakeSharedShapeKey(element));
    // shape 자신의 몫을 뺀다.
    return shape != nullptr ? shape->GetRefCount() - 1 : 0;
}

} // namespace

// DynamicMesh 2.5절: 다른 스레드에서 미리 만든 형상을 body가 그대로 쓴다. 결과와 질량은 소스로
// 만든 body와 같다. 정점을 바꾸거나 body를 없애면 놓는다.
TEST(Physics_PreparedShapesMatchBuiltShapes) {
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        PrepareJob mesh{BodyShapeElement::DeformableTriangleMesh(DeformQuad())};
        PrepareJob hull{BodyShapeElement::RuntimeConvex(DeformHull())};
        REQUIRE(mesh.element.triangles && hull.element.convex);
        REQUIRE(test::RunOnOsThread(PrepareJob::Run, &mesh));
        REQUIRE(test::RunOnOsThread(PrepareJob::Run, &hull));
        REQUIRE(mesh.error == ErrorCode::None && hull.error == ErrorCode::None);
        REQUIRE(mesh.element.prepared && hull.element.prepared);

        DeformScene scene;
        REQUIRE(scene.scene);
        const uint32 unused = PreparedMeshUsers(mesh.element);
        CHECK(unused == 1);
        const BodyShapeElement prepared[] = {mesh.element, hull.element};
        auto body = scene.TryAdd(prepared, BodyMotion::Dynamic);
        REQUIRE(body);
        CHECK(PreparedMeshUsers(mesh.element) > unused);
        // 미리 만든 hull은 장면 캐시를 거치지 않는다.
        CHECK(scene.scene->Stats().sharedShapes == 0);
        CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX));
        CHECK(scene.HitsAt(0.0, DeformBoxZ, DeformHullX - DeformBoxHalf));

        DeformScene plainScene;
        REQUIRE(plainScene.scene);
        const BodyShapeElement plain[] = {BodyShapeElement::DeformableTriangleMesh(DeformQuad()),
                                          BodyShapeElement::RuntimeConvex(DeformHull())};
        auto plainBody = plainScene.TryAdd(plain, BodyMotion::Dynamic);
        REQUIRE(plainBody);
        auto values = scene.scene->ReadKinematics(body.Value());
        auto expected = plainScene.scene->ReadKinematics(plainBody.Value());
        REQUIRE(values && expected);
        CHECK(values.Value().mass == expected.Value().mass);
        CHECK(values.Value().inertia == expected.Value().inertia);
        CHECK(values.Value().centerOfMass == expected.Value().centerOfMass);

        Vec3d moved[DeformQuadVertices];
        DeformPose(DeformMeshX + DeformShift, moved);
        REQUIRE(scene.scene->ReplaceDeformableVertices(body.Value(), Span<const Vec3d>(moved)));
        CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX + DeformShift));
        CHECK(scene.HitsAt(0.0, DeformBoxZ, DeformHullX - DeformBoxHalf));
        CHECK(PreparedMeshUsers(mesh.element) == unused);
        scene.scene->DestroyBody(body.Value());
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// DynamicMesh 2.5절: 만들 때와 조건이 다르면 소스로 다시 만든다 — 원소의 변환, 바꾼 소스, 둥근
// 모서리가 달라지는 body scale. 자리는 늘 소스와 같다.
TEST(Physics_PreparedShapesRebuildWhenConditionsDiffer) {
    BodyShapeElement mesh = BodyShapeElement::DeformableTriangleMesh(DeformQuad());
    BodyShapeElement hull = BodyShapeElement::RuntimeConvex(DeformHull());
    REQUIRE(mesh.triangles && hull.convex);
    const Vec3d unit(1.0, 1.0, 1.0);
    REQUIRE(PrepareBodyShape(mesh, unit, PhysicsSettings{}));
    REQUIRE(PrepareBodyShape(hull, unit, PhysicsSettings{}));

    BodyShapeElement movedMesh = mesh;
    movedMesh.center = Vec3d(DeformShift, 0.0, 0.0);
    CHECK(PreparedMeshUsers(movedMesh) == 0);
    BodyShapeElement otherSource = mesh;
    otherSource.triangles = DeformQuad();
    REQUIRE(otherSource.triangles);
    CHECK(PreparedMeshUsers(otherSource) == 0);

    DeformScene scene;
    REQUIRE(scene.scene);
    auto body = scene.TryAdd(Span<const BodyShapeElement>(&movedMesh, 1));
    REQUIRE(body);
    CHECK(scene.HitsAt(DeformFar, DeformNear, DeformMeshX + DeformShift));
    scene.scene->DestroyBody(body.Value());

    auto hullBody = scene.TryAdd(Span<const BodyShapeElement>(&hull, 1));
    REQUIRE(hullBody);
    CHECK(scene.scene->Stats().sharedShapes == 0);
    // 둥근 모서리는 크기에 비례하므로 상한에 걸리지 않는 scale은 미리 만든 것을 그대로 쓴다.
    Transform placed;
    placed.scale = Vec3d(DeformScale, DeformScale, DeformScale);
    scene.scene->SetBodyTransform(hullBody.Value(), placed, TeleportMode::TeleportPhysics);
    CHECK(scene.scene->Stats().sharedShapes == 0);
    CHECK(scene.HitsAt(0.0, DeformBoxZ * DeformScale, (DeformHullX - DeformBoxHalf) * DeformScale));
    // 상한에 걸리면 장면이 소스로 만들어 캐시에 넣는다. 되돌리면 캐시에서 빠진다.
    placed.scale = Vec3d(DeformCappedScale, DeformCappedScale, DeformCappedScale);
    scene.scene->SetBodyTransform(hullBody.Value(), placed, TeleportMode::TeleportPhysics);
    CHECK(scene.scene->Stats().sharedShapes == 1);
    scene.scene->SetBodyTransform(hullBody.Value(), Transform{}, TeleportMode::TeleportPhysics);
    CHECK(scene.scene->Stats().sharedShapes == 0);
    CHECK(scene.HitsAt(0.0, DeformBoxZ, DeformHullX - DeformBoxHalf));
}

// DynamicMesh 2.5절: 실행 중에 만든 원소가 아니면 미리 만들지 않고, 미리 만든 형상을 다른 종류의
// 원소에 넣으면 body를 거부한다. 소스가 잘못되거나 할당이 실패하면 원소는 그대로다.
TEST(Physics_PreparedShapesRejectOtherElements) {
    DeformLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const Vec3d unit(1.0, 1.0, 1.0);
    BodyShapeElement box =
        BodyShapeElement::Box(Vec3d(DeformBoxHalf, DeformBoxHalf, DeformBoxHalf));
    BodyShapeElement assetHull = BodyShapeElement::Convex(DeformHull());
    BodyShapeElement assetMesh = BodyShapeElement::TriangleMesh(DeformQuad());
    for (BodyShapeElement* element : {&box, &assetHull, &assetMesh}) {
        CHECK(PrepareBodyShape(*element, unit, PhysicsSettings{}).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(!CanPrepareBodyShape(*element) && !element->prepared);
    }

    BodyShapeElement mesh = BodyShapeElement::DeformableTriangleMesh(DeformQuad());
    CHECK(CanPrepareBodyShape(mesh));
    REQUIRE(PrepareBodyShape(mesh, unit, PhysicsSettings{}));
    DeformScene scene;
    REQUIRE(scene.scene);
    box.prepared = mesh.prepared;
    CHECK(logs.Count() == 0u);
    CHECK(scene.TryAdd(Span<const BodyShapeElement>(&box, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count() == 1u);

    // 앞 형상이 있던 원소는 실패한 뒤에도 그것을 둔다.
    BodyShapeElement flat = mesh;
    flat.triangles = DeformQuad();
    REQUIRE(flat.triangles);
    for (Vec3d& vertex : flat.triangles->vertices) {
        vertex = Vec3d();
    }

    CHECK(PrepareBodyShape(flat, unit, PhysicsSettings{}).Error() == ErrorCode::InvalidArgument);
    CHECK(flat.prepared.Get() == mesh.prepared.Get());
    CHECK(logs.TriangleMeshCount() == 1u);

    test::NFailAllocator failing(DeformAllocator());
    auto source = SharedPtr<TriangleMeshData>::TryMake(failing, failing);
    REQUIRE(source);
    REQUIRE(source.Value()->vertices.TryAppend(mesh.triangles->vertices.View()));
    REQUIRE(source.Value()->indices.TryAppend(mesh.triangles->indices.View()));
    BodyShapeElement starved = BodyShapeElement::DeformableTriangleMesh(Move(source.Value()));
    failing.FailOnAttempt(1);
    CHECK(PrepareBodyShape(starved, unit, PhysicsSettings{}).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(!starved.prepared);
}

} // namespace physics_deformable_mesh_scene_tests_file
