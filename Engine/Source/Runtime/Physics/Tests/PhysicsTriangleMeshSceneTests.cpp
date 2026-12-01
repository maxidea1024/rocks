// Physics 모듈 PH6d1a 삼각형 메시 장면 시험이다(Docs/Design/PhysicsModule 7.1.29절, 어댑터 경계
// 7절): PA06 메시 앞면, PA09 큰 월드(메시), PA11 거울 인스턴스. Rocks 형상 만들기(MakeJoltShape)로
// 만든 형상을 지역 원점 장면에 둔다. Jolt를 직접 쓰므로 Monolithic 시험(EngineTests)에서만 돈다
// (BuildTargets 3.8절 BD29 시험 실행 파일 예외). Release 구성은 실행 중 메시 형상을 만들지 않는다.
#include "../Private/JoltBodyBuild.h"
#include "../Private/JoltConversions.h"
#include "../Private/JoltLayers.h"
#include "../Private/JoltPhysicsScene.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/TriangleMeshData.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
// clang-format on

namespace physics_triangle_mesh_scene_tests_file {

using namespace rocks;

namespace {

constexpr double RayLength = 1000.0;
constexpr double DistanceTolerance = 0.05; // cm
constexpr double NormalTolerance = 1.0e-3;
// PA06 삼각형(수학 구현 2.1절 렌더 메시 A·B·C를 기하 앞면 순서로 — 어댑터 경계 4절).
constexpr double TriangleX = 100.0;
constexpr double TriangleEdge = 10.0;
constexpr double RayInside = 2.0;
// 뒷면 ray의 시작 x다(삼각형 뒤 — −X로 쏜다).
constexpr double BehindX = 200.0;
// PA09 지역 원점이다(어댑터 시험과 같은 값).
constexpr double FarCoordinate = 1.0e9;
constexpr double FarFraction = 0.37;
constexpr uint32 SceneMaxBodies = 16;
constexpr uint32 SceneMaxBodyPairs = 64;
constexpr uint32 SceneMaxContacts = 64;
constexpr uint32 SceneTempBytes = 1024u * 1024u;
// 실행 중 메시 형상을 만드는 구성인지다(7.1.29절 — Release는 거부).
constexpr bool RuntimeMeshShapes = ROCKS_BUILD_RELEASE == 0;

Allocator& MeshAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// PA06 삼각형 하나의 메시다. 렌더 메시 순서 A(100,0,0)·B(100,10,0)·C(100,0,10)의 v0·v1을 바꾼
// 기하 앞면 순서(B, A, C)라 앞면 법선은 −X다.
SharedPtr<TriangleMeshData> Pa06Mesh() noexcept {
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(MeshAllocator(), MeshAllocator());
    if (!mesh) {
        return {};
    }

    TriangleMeshData& data = *mesh.Value();
    const bool filled = data.vertices.TryPushBack(Vec3d(TriangleX, TriangleEdge, 0.0)).IsOk() &&
                        data.vertices.TryPushBack(Vec3d(TriangleX, 0.0, 0.0)).IsOk() &&
                        data.vertices.TryPushBack(Vec3d(TriangleX, 0.0, TriangleEdge)).IsOk() &&
                        data.indices.TryPushBack(0u).IsOk() &&
                        data.indices.TryPushBack(1u).IsOk() && data.indices.TryPushBack(2u).IsOk();
    return filled ? Move(mesh.Value()) : SharedPtr<TriangleMeshData>{};
}

PhysicsSettings SceneSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = SceneMaxBodies;
    settings.maxBodyPairs = SceneMaxBodyPairs;
    settings.maxContactConstraints = SceneMaxContacts;
    settings.tempAllocatorBytes = SceneTempBytes;
    return settings;
}

const JPH::ObjectLayer StaticLayer = physics::MakeObjectLayer(
    0, physics::LayerMotion::Static,
    physics::LayerParticipationPhysics | physics::LayerParticipationQuery, 0);

struct RayHit {
    bool hit = false;
    double distance = 0.0;
    Vec3d normal = Vec3d::Zero();
};

// PA06 메시를 scale로 굽힌 정적 body를 지역 원점 origin 장면의 worldOffset에 두고 start에서
// direction(±X) 방향으로 쏜 앞면 전용 ray다(뒷면 무시 — Rocks cm).
RayHit CastAtMesh(const Vec3d& origin, const Vec3d& worldOffset, const Vec3d& scale,
                  const Vec3d& start, double direction = 1.0) noexcept {
    RayHit result;
    SystemAllocator allocator;
    auto created = physics::JoltPhysicsScene::Create(allocator, SceneSettings(), nullptr);
    if (!created) {
        return result;
    }

    BodyShapeElement element = BodyShapeElement::TriangleMesh(Pa06Mesh());
    if (!element.triangles) {
        return result;
    }

    physics::ShapePart part;
    part.count = 1;
    part.relative = Transform::Identity();
    auto shape = physics::MakeJoltShape(Span<const BodyShapeElement>(&element, 1),
                                        Span<const physics::ShapePart>(&part, 1), scale,
                                        physics::BodyShapeOptions{}, nullptr);
    if (!shape) {
        return result;
    }

    JPH::PhysicsSystem& system = created.Value()->System();
    JPH::BodyCreationSettings settings(
        shape.Value().GetPtr(), physics::ToJoltPosition(worldOffset, origin),
        JPH::Quat::sIdentity(), JPH::EMotionType::Static, StaticLayer);
    const JPH::BodyID body =
        system.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
    if (body.IsInvalid()) {
        return result;
    }

    const JPH::RRayCast ray{physics::ToJoltPosition(worldOffset + start, origin),
                            physics::ToJoltDisplacement(Vec3d(RayLength * direction, 0.0, 0.0))};
    JPH::RayCastSettings rayOptions;
    rayOptions.mBackFaceModeTriangles = JPH::EBackFaceMode::IgnoreBackFaces;
    JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> collector;
    system.GetNarrowPhaseQuery().CastRay(ray, rayOptions, collector);
    if (!collector.HadHit()) {
        return result;
    }

    const JPH::RayCastResult& hit = collector.mHit;

    result.hit = true;
    result.distance = static_cast<double>(hit.mFraction) * RayLength;
    const JPH::BodyLockRead lock(system.GetBodyLockInterface(), hit.mBodyID);
    if (lock.Succeeded()) {
        const JPH::RVec3 point = ray.GetPointOnRay(hit.mFraction);
        result.normal = physics::FromJoltNormal(
            lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point));
    }

    return result;
}

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance) noexcept {
    return math::Abs(value.x - expected.x) <= tolerance &&
           math::Abs(value.y - expected.y) <= tolerance &&
           math::Abs(value.z - expected.z) <= tolerance;
}

} // namespace

// PA06: 렌더 메시 삼각형을 기하 앞면 순서로 쿠킹한 메시에 (0, 2, 2)에서 +X ray — 앞면 hit, 거리
// 100 cm, ImpactNormal (−1, 0, 0). PA09: 10⁹ cm 떨어진 지역 원점에서도 같다. PA11: scale (1, −1,
// 1) 인스턴스에 (0, −2, 2)에서 쏜 ray도 앞면 hit, (−1, 0, 0)(Jolt inside-out). 뒤(x = 200)에서 −X로
// 쏜 앞면 전용 ray는 둘 다 맞지 않는다(뒷면 — 거울이 앞면을 뒤집지 않는다).
TEST(PhysicsTriangleMesh_Pa06Pa09Pa11) {
    if constexpr (!RuntimeMeshShapes) {
        return; // Release는 실행 중 메시 형상을 거부한다(아래 거부 시험).
    }

    const Vec3d unit(1.0, 1.0, 1.0);
    const Vec3d start(0.0, RayInside, RayInside);
    const RayHit near = CastAtMesh(Vec3d::Zero(), Vec3d::Zero(), unit, start);
    REQUIRE(near.hit);
    CHECK(math::Abs(near.distance - TriangleX) <= DistanceTolerance);
    CHECK(NearVector(near.normal, Vec3d(-1.0, 0.0, 0.0), NormalTolerance));

    const Vec3d far(FarCoordinate + FarFraction, -FarCoordinate + FarFraction,
                    FarCoordinate + FarFraction);
    const RayHit distant = CastAtMesh(far, far, unit, start);
    REQUIRE(distant.hit);
    CHECK(math::Abs(distant.distance - near.distance) <= DistanceTolerance);
    CHECK(NearVector(distant.normal, near.normal, NormalTolerance));

    const RayHit mirrored = CastAtMesh(Vec3d::Zero(), Vec3d::Zero(), Vec3d(1.0, -1.0, 1.0),
                                       Vec3d(0.0, -RayInside, RayInside));
    REQUIRE(mirrored.hit);
    CHECK(math::Abs(mirrored.distance - TriangleX) <= DistanceTolerance);
    CHECK(NearVector(mirrored.normal, Vec3d(-1.0, 0.0, 0.0), NormalTolerance));

    CHECK(
        !CastAtMesh(Vec3d::Zero(), Vec3d::Zero(), unit, Vec3d(BehindX, RayInside, RayInside), -1.0)
             .hit);
    CHECK(!CastAtMesh(Vec3d::Zero(), Vec3d::Zero(), Vec3d(1.0, -1.0, 1.0),
                      Vec3d(BehindX, -RayInside, RayInside), -1.0)
               .hit);
}

} // namespace physics_triangle_mesh_scene_tests_file
