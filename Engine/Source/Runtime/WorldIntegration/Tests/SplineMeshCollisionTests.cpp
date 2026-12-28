#include "SplineMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Navigation/NavGeometryExport.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <WorldIntegration/Components/SplineMeshCollision.h>

// 휘는 메시의 충돌·내비게이션·천 형상 시험이다(Docs/Design/EngineRuntime 46.10절 시험 4·5).
using namespace rocks;
namespace spline_mesh_collision_tests_file {

namespace {

using namespace rocks::test::spline_mesh_test_support;

constexpr double HalfPi = math::Pi<double> * 0.5;
constexpr usize BoxCorners = 8;
constexpr usize CylinderPoints = 32;
constexpr double TraceTop = 2000.0;

ComponentBounds SlabBox() noexcept {
    ComponentBounds bounds;
    bounds.origin = Vec3d(SlabLength * 0.5, 0.0, 0.0);
    bounds.boxExtent = Vec3d(SlabLength * 0.5, SlabHalfWidth, SlabHalfHeight);
    return bounds;
}

SplineMeshCurve SlabCurve(const SplineMeshParams& params) noexcept {
    return SplineMeshCurve(params, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, SlabBox(),
                           SlabBox());
}

// +Y로 꺾고 단면 배율이 (2, 3)인 곧은 곡선이다. 메시 +X가 +Y로, +Y가 −X로 간다.
SplineMeshParams TurnedParams() noexcept {
    SplineMeshParams params;
    params.endPos = params.startTangent = params.endTangent = Vec3d(0.0, SlabLength, 0.0);
    params.startScale = params.endScale = Vec2d(2.0, 3.0);
    return params;
}

bool TraceDown(const World& world, double x, bool complex, HitResult& hit) noexcept {
    QueryParams params;
    params.traceComplex = complex;
    return LineTraceFirst(world, Vec3d(x, 0.0, TraceTop), Vec3d(x, 0.0, -TraceTop),
                          QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit);
}

} // namespace

// 구와 캡슐은 종류를 지킨다: 중심은 휜 점, 반지름은 단면 배율의 가장 큰 값, 길이는 옮긴 축의
// 길이다.
TEST(SplineMesh_BendsRoundElements) {
    SystemAllocator allocator;
    Array<BodyShapeElement> source(allocator);
    BodyShapeElement sphere = BodyShapeElement::Sphere(4.0);
    sphere.center = Vec3d(50.0, 10.0, 0.0);
    sphere.collisionEnabled = CollisionEnabled::QueryOnly;
    BodyShapeElement capsule = BodyShapeElement::Capsule(2.0, 10.0);
    capsule.center = Vec3d(25.0, 0.0, 5.0);
    BodyShapeElement tapered;
    tapered.kind = BodyGeometryKind::TaperedCapsule;
    tapered.radius = 3.0;
    tapered.radius1 = 1.0;
    // 원통 길이 10에 반구 둘을 더한 값의 절반이다.
    tapered.halfHeight = 7.0;
    // 축을 메시 +Y로 눕힌다.
    tapered.rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), -HalfPi);
    REQUIRE(source.TryPushBack(sphere) && source.TryPushBack(capsule) &&
            source.TryPushBack(tapered));

    const SplineMeshCurve curve = SlabCurve(TurnedParams());
    Array<BodyShapeElement> bent(allocator);
    usize skipped = 0;
    // 껍질을 만들지 않는 구성에서도 둥근 형상은 남는다.
    REQUIRE(BendCollisionElements(curve, source.View(), false, bent, skipped));
    REQUIRE(bent.Size() == 3u && skipped == 0u);
    CHECK(bent[0].kind == BodyGeometryKind::Sphere);
    CHECK(NearVector(bent[0].center, Vec3d(-20.0, 50.0, 0.0)));
    CHECK(fabs(bent[0].radius - 12.0) < 1.0e-9);
    CHECK(bent[0].collisionEnabled == CollisionEnabled::QueryOnly);

    CHECK(bent[1].kind == BodyGeometryKind::Capsule);
    CHECK(NearVector(bent[1].center, Vec3d(0.0, 25.0, 15.0)));
    CHECK(NearVector(bent[1].rotation.GetAxisZ(), Vec3d::UnitZ()));
    CHECK(fabs(bent[1].radius - 6.0) < 1.0e-9);
    // 원통 반 길이 8이 위 배율 3만큼 늘고 반구 6이 붙는다.
    CHECK(fabs(bent[1].halfHeight - 30.0) < 1.0e-9);

    CHECK(bent[2].kind == BodyGeometryKind::TaperedCapsule);
    const Vec3d axis = tapered.rotation.GetAxisZ();
    CHECK(NearVector(axis, Vec3d(0.0, axis.y, 0.0)));
    CHECK(NearVector(bent[2].rotation.GetAxisZ(), Vec3d(-axis.y, 0.0, 0.0)));
    CHECK(fabs(bent[2].radius - 9.0) < 1.0e-9 && fabs(bent[2].radius1 - 3.0) < 1.0e-9);
    // 원통 반 길이 5가 옆 배율 2만큼 늘고 반구의 평균 6이 붙는다.
    CHECK(fabs(bent[2].halfHeight - 16.0) < 1.0e-9);
}

// 휜 값이 한도를 넘거나 유한하지 않은 원소는 빼고 센다. 한도 안의 원소는 남는다. 삼각형은 정점
// 하나만 넘어도 비고, 천 환경에서도 빠진다.
TEST(SplineMesh_SkipsOverflowingElements) {
    SystemAllocator allocator;
    Array<BodyShapeElement> source(allocator);
    REQUIRE(source.TryPushBack(BodyShapeElement::Sphere(100.0)) &&
            source.TryPushBack(BodyShapeElement::Sphere(0.5)) &&
            source.TryPushBack(BodyShapeElement::Box(Vec3d(10.0, 100.0, 10.0))));
    SplineMeshParams params;
    params.startScale = params.endScale = Vec2d(MaxBentCollisionCoordinate * 0.1, 1.0);
    Array<BodyShapeElement> bent(allocator);
    usize skipped = 0;
    REQUIRE(BendCollisionElements(SlabCurve(params), source.View(), true, bent, skipped));
    REQUIRE(bent.Size() == 1u && skipped == 2u);
    CHECK(bent[0].kind == BodyGeometryKind::Sphere && bent[0].radius <= MaxBentCollisionCoordinate);

    StaticMeshLoadInfo info(allocator);
    REQUIRE(MakeSlabInfo(allocator, true, true, info));
    auto triangles = BendTriangleMesh(SlabCurve(params), *info.triangles, allocator);
    REQUIRE(triangles);
    CHECK(!triangles.Value());

    ClothEnvironmentGeometry cloth(allocator);
    CollisionSphere wide;
    wide.radius = 100.0f;
    CollisionSphere small;
    small.radius = 0.5f;
    CollisionBox box;
    box.size = Vec3d(20.0, 200.0, 20.0);
    REQUIRE(cloth.geometry.spheres.TryPushBack(wide) && cloth.geometry.spheres.TryPushBack(small) &&
            cloth.geometry.boxes.TryPushBack(box));
    auto environment = BendClothEnvironment(SlabCurve(params), cloth, allocator);
    REQUIRE(environment);
    CHECK(environment.Value()->geometry.spheres.Size() == 1u);
    CHECK(environment.Value()->convexes.IsEmpty() &&
          environment.Value()->geometry.convexes.IsEmpty());

    // 휘면서 double이 넘친 값도 뺀다.
    params.startScale = params.endScale = Vec2d(1.0e307, 1.0);
    bent.Clear();
    skipped = 0;
    REQUIRE(BendCollisionElements(SlabCurve(params), source.View(), true, bent, skipped));
    CHECK(bent.IsEmpty() && skipped == 3u);
}

// 상자와 원기둥은 꼭짓점의 convex가 되고 convex는 점마다 휜다. 차례와 원소 값은 그대로다. 껍질을
// 만들지 않는 구성에서는 빼고 센다.
TEST(SplineMesh_BendsHullElements) {
    SystemAllocator allocator;
    Array<BodyShapeElement> source(allocator);
    BodyShapeElement box = BodyShapeElement::Box(Vec3d(50.0, 20.0, 0.25));
    box.center = Vec3d(50.0, 0.0, 0.0);
    box.contributeToMass = false;
    BodyShapeElement cylinder;
    cylinder.kind = BodyGeometryKind::Cylinder;
    cylinder.radius = 10.0;
    cylinder.halfHeight = 5.0;
    cylinder.center = Vec3d(50.0, 0.0, 0.0);
    auto points = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
    REQUIRE(points);
    const Vec3d corners[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 0.0, 0.0), Vec3d(50.0, 20.0, 0.0),
                             Vec3d(50.0, 0.0, 5.0)};
    REQUIRE(points.Value()->points.TryAppend(Span<const Vec3d>(corners, 4)));
    BodyShapeElement unread;
    unread.kind = BodyGeometryKind::Convex;
    REQUIRE(source.TryPushBack(box) && source.TryPushBack(cylinder) &&
            source.TryPushBack(BodyShapeElement::Convex(points.Value())) &&
            source.TryPushBack(unread) && source.TryPushBack(BodyShapeElement::Sphere(1.0)));

    const SplineMeshCurve curve = SlabCurve(ArchParams());
    Array<BodyShapeElement> bent(allocator);
    usize skipped = 0;
    REQUIRE(BendCollisionElements(curve, source.View(), true, bent, skipped));
    // 점이 없는 convex(쿠킹 형상만 있는 것)만 빠진다.
    REQUIRE(bent.Size() == 4u && skipped == 1u);
    for (usize index = 0; index < 3; ++index) {
        CHECK(bent[index].kind == BodyGeometryKind::Convex && bent[index].convex);
        CHECK(!bent[index].cooked);
    }

    CHECK(!bent[0].contributeToMass && bent[1].contributeToMass);
    CHECK(bent[3].kind == BodyGeometryKind::Sphere);
    REQUIRE(bent[0].convex->points.Size() == BoxCorners);
    // 얇은 상자의 반폭은 1 cm로 올린다.
    CHECK(NearVector(bent[0].convex->points[0], curve.DeformPoint(Vec3d(0.0, -20.0, -1.0))));
    CHECK(NearVector(bent[0].convex->points[7], curve.DeformPoint(Vec3d(100.0, 20.0, 1.0))));
    CHECK(bent[1].convex->points.Size() == CylinderPoints);
    CHECK(NearVector(bent[1].convex->points[0], curve.DeformPoint(Vec3d(60.0, 0.0, 5.0))));
    REQUIRE(bent[2].convex->points.Size() == 4u);
    for (usize index = 0; index < 4; ++index) {
        CHECK(NearVector(bent[2].convex->points[index], curve.DeformPoint(corners[index])));
    }

    // 소스의 점은 나눠 쓰는 값이라 그대로다.
    CHECK(points.Value()->points[1] == corners[1]);

    bent.Clear();
    skipped = 0;
    REQUIRE(BendCollisionElements(curve, source.View(), false, bent, skipped));
    CHECK(bent.Size() == 1u && skipped == 4u);
}

// 삼각형은 정점만 휘고 번호와 슬롯은 그대로다. 단면 하나를 뒤집으면 순서를 바꿔 위가 앞면이다.
TEST(SplineMesh_BendsTriangles) {
    SystemAllocator allocator;
    StaticMeshLoadInfo info(allocator);
    REQUIRE(MakeSlabInfo(allocator, false, true, info));
    TriangleMeshData& source = *info.triangles;
    for (usize index = 0; index < source.indices.Size() / 3; ++index) {
        REQUIRE(source.materialSlots.TryPushBack(static_cast<uint16>(index)));
    }

    const auto facesUp = [](const TriangleMeshData& mesh) noexcept {
        for (usize first = 0; first < mesh.indices.Size(); first += 3) {
            const Vec3d& a = mesh.vertices[mesh.indices[first]];
            const Vec3d& b = mesh.vertices[mesh.indices[first + 1]];
            const Vec3d& c = mesh.vertices[mesh.indices[first + 2]];
            if (Cross(b - a, c - a).z <= 0.0) {
                return false;
            }
        }

        return true;
    };
    REQUIRE(facesUp(source));
    const SplineMeshCurve arch = SlabCurve(ArchParams());
    auto bent = BendTriangleMesh(arch, source, allocator);
    REQUIRE(bent);
    REQUIRE(bent.Value()->vertices.Size() == source.vertices.Size());
    CHECK(bent.Value()->indices.Size() == source.indices.Size());
    CHECK(bent.Value()->materialSlots.Size() == source.materialSlots.Size());
    CHECK(NearVector(bent.Value()->vertices[SlabSegments],
                     arch.DeformPoint(source.vertices[SlabSegments])));
    CHECK(facesUp(*bent.Value()));

    SplineMeshParams mirrored;
    mirrored.startScale = mirrored.endScale = Vec2d(-1.0, 1.0);
    auto flipped = BendTriangleMesh(SlabCurve(mirrored), source, allocator);
    REQUIRE(flipped);
    CHECK(facesUp(*flipped.Value()));

    // 끝이 뾰족한 메시와 거꾸로 따라가는 메시도 위가 앞면이다. 끝점의 삼각형은 폭이 남는다.
    mirrored.endScale = Vec2d(0.1, 1.0);
    mirrored.startScale = Vec2d(1.0, 1.0);
    const SplineMeshCurve reversed(mirrored, Vec3d::UnitZ(), SplineMeshAxis::X, false, SlabLength,
                                   0.0, SlabBox(), SlabBox());
    auto backward = BendTriangleMesh(reversed, source, allocator);
    REQUIRE(backward);
    CHECK(facesUp(*backward.Value()));
    mirrored.startScale = Vec2d(-1.0, 1.0);
    mirrored.endScale = Vec2d(-0.1, 1.0);
    auto pointed = BendTriangleMesh(SlabCurve(mirrored), source, allocator);
    REQUIRE(pointed);
    CHECK(facesUp(*pointed.Value()));
    CHECK(flipped.Value()->materialSlots[3] == 3u);
}

// 거울상 번호는 BendTriangleMesh가 차례를 바꾼 삼각형과 같고, 그 번호로 바꾼 UV는 정점마다 붙어
// 있던 값을 지킨다. 뒤집힌 삼각형이 없으면 UV를 나눠 쓴다.
TEST(SplineMesh_MirroredTrianglesSwapUvs) {
    SystemAllocator allocator;
    StaticMeshLoadInfo info(allocator);
    REQUIRE(MakeSlabInfo(allocator, false, true, info));
    const TriangleMeshData& source = *info.triangles;
    constexpr uint32 Triangles = SlabSegments * 2;
    REQUIRE(source.indices.Size() == Triangles * 3);
    const SharedPtr<const TriangleUvData> uvs = MakeCornerUvs(allocator, Triangles);
    REQUIRE(uvs);

    Array<uint32> mirrored(allocator);
    REQUIRE(FindMirroredTriangles(SlabCurve(ArchParams()), source, mirrored));
    CHECK(mirrored.IsEmpty());
    auto shared = BendTriangleUvs(uvs, mirrored.View(), allocator);
    REQUIRE(shared);
    CHECK(shared.Value().Get() == uvs.Get());

    // 단면 배율이 가운데에서 부호를 바꾼다. 앞쪽만 뒤집힌다.
    SplineMeshParams params;
    params.startScale = Vec2d(-1.0, 1.0);
    params.endScale = Vec2d(1.0, 1.0);
    const SplineMeshCurve curve = SlabCurve(params);
    REQUIRE(FindMirroredTriangles(curve, source, mirrored));
    REQUIRE(!mirrored.IsEmpty() && mirrored.Size() < Triangles);
    auto bent = BendTriangleMesh(curve, source, allocator);
    REQUIRE(bent && bent.Value());
    auto swapped = BendTriangleUvs(uvs, mirrored.View(), allocator);
    REQUIRE(swapped && swapped.Value());
    REQUIRE(swapped.Value()->triangleCount == Triangles && swapped.Value()->channelCount == 2u);
    REQUIRE(swapped.Value()->uvs.Size() == uvs->uvs.Size());
    usize next = 0;
    for (uint32 triangle = 0; triangle < Triangles; ++triangle) {
        const usize first = usize{triangle} * 3;
        const bool flips = bent.Value()->indices[first + 1] != source.indices[first + 1];
        const bool listed = next < mirrored.Size() && mirrored[next] == triangle;
        next += listed ? 1u : 0u;
        CHECK(flips == listed);
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 from = flips && corner != 0 ? 3 - corner : corner;
            CHECK(bent.Value()->indices[first + corner] == source.indices[first + from]);
            for (uint32 channel = 0; channel < 2; ++channel) {
                CHECK(swapped.Value()->At(channel, triangle, corner) ==
                      uvs->At(channel, triangle, from));
            }
        }
    }

    CHECK(next == mirrored.Size());
    // 원래 값은 그대로다.
    CHECK(uvs->uvs[1].x == 1.0f && uvs->uvs[2].x == 2.0f);

    const uint32 beyond[] = {0, Triangles};
    CHECK(BendTriangleUvs(uvs, beyond, allocator).Error() == ErrorCode::CorruptData);
    auto none = BendTriangleUvs({}, mirrored.View(), allocator);
    CHECK(none && !none.Value());

    test::NFailAllocator gate(allocator);
    constexpr uint64 MaxAttempts = 16;
    bool finished = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
        gate.FailOnAttempt(attempt);
        auto made = BendTriangleUvs(uvs, mirrored.View(), gate);
        gate.DisableFailure();
        finished = made.IsOk();
        failures += finished ? 0u : 1u;
        CHECK(made || made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished && failures == 2u);
}

// 소스 삼각형을 휘는 컴포넌트의 삼각형 원소는 휜 차례에 맞는 UV를 가진다. 다른 allocator의 메시
// 사본은 UV도 복사한다.
TEST(SplineMesh_BodyCarriesBentUvs) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    SystemAllocator other;
    StaticMeshLoadInfo info(other);
    REQUIRE(MakeSlabInfo(other, false, true, info));
    info.triangleUvs = MakeCornerUvs(other, SlabSegments * 2);
    REQUIRE(info.triangleUvs);
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        SoftObjectRef<StaticMesh> reference(scene.allocator);
        REQUIRE(reference.TryAssign(SlabAsset, {}));
        REQUIRE(mesh.SetStaticMesh(reference));
        REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
        REQUIRE(mesh.LoadedMeshInfo().triangleUvs);
        CHECK(mesh.LoadedMeshInfo().triangleUvs.Get() != info.triangleUvs.Get());

        SplineMeshParams params;
        params.startScale = params.endScale = Vec2d(-1.0, 1.0);
        CHECK(mesh.SetSpline(params));
        const PrimitiveComponent& primitive = mesh;
        BodyGeometry mirrored(scene.allocator);
        REQUIRE(primitive.BuildBodyGeometry(mirrored));
        REQUIRE(mirrored.View().Size() == 1u && mirrored.View()[0].triangleUvs);
        const TriangleUvData& swapped = *mirrored.View()[0].triangleUvs;
        CHECK(swapped.At(0, 0, 0).x == 0.0f && swapped.At(0, 0, 1).x == 2.0f &&
              swapped.At(0, 0, 2).x == 1.0f);

        CHECK(mesh.SetSpline(ArchParams()));
        BodyGeometry arched(scene.allocator);
        REQUIRE(primitive.BuildBodyGeometry(arched));
        REQUIRE(arched.View().Size() == 1u);
        CHECK(arched.View()[0].triangleUvs.Get() == mesh.LoadedMeshInfo().triangleUvs.Get());
    }));
}

// 할당이 어디서 실패해도 OutOfMemory로 끝난다.
TEST(SplineMesh_BendingSurvivesAllocationFailure) {
    SystemAllocator allocator;
    StaticMeshLoadInfo info(allocator);
    REQUIRE(MakeSlabInfo(allocator, true, true, info));
    const SplineMeshCurve curve = SlabCurve(ArchParams());
    test::NFailAllocator gate(allocator);
    constexpr uint64 MaxAttempts = 64;
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
        Array<BodyShapeElement> bent(gate);
        usize skipped = 0;
        gate.FailOnAttempt(attempt);
        const Result<void> elements =
            BendCollisionElements(curve, info.collisionElements.View(), true, bent, skipped);
        bool complete = elements.IsOk();
        CHECK(elements || elements.Error() == ErrorCode::OutOfMemory);
        if (complete) {
            auto triangles = BendTriangleMesh(curve, *info.triangles, gate);
            CHECK(triangles || triangles.Error() == ErrorCode::OutOfMemory);
            complete = triangles.IsOk();
        }

        gate.DisableFailure();
        finished = complete;
        failures += complete ? 0u : 1u;
    }

    CHECK(finished && failures >= 3u);
}

// 복잡 trace는 휜 도로의 윗면에, 단순 trace는 상자 꼭짓점의 껍질에 맞는다. 곡선을 바꾸면 body도
// 따른다. 메시를 비우면 아무것도 없다.
TEST(SplineMesh_TracesHitBentRoad) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    World& world = *scene.world;
    REQUIRE(world.With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        REQUIRE(ApplySlab(mesh, scene.allocator, true, true));
        CHECK(mesh.SetSpline(ArchParams()));
    }));
    REQUIRE(world.Tick(1.0 / 60.0));
    HitResult hit;
    // x = 450은 칸 가운데다: z는 480과 500의 중간에 단면 높이가 더해진다.
    REQUIRE(TraceDown(world, 450.0, true, hit));
    CHECK(hit.component == handle);
    CHECK(hit.impactPoint.z > 490.0 && hit.impactPoint.z < 496.0);
    REQUIRE(TraceDown(world, 50.0, true, hit));
    CHECK(hit.impactPoint.z > 85.0 && hit.impactPoint.z < 110.0);
    // 껍질은 상자의 양 끝만 안다: 가운데도 바닥 높이다.
    REQUIRE(TraceDown(world, 450.0, false, hit));
    CHECK(fabs(hit.impactPoint.z) < 10.0);

    // 곧게 펴면 같은 자리의 윗면이 5 cm 높이다.
    SplineMeshParams straight;
    straight.endPos = straight.startTangent = straight.endTangent = Vec3d(1000.0, 0.0, 0.0);
    REQUIRE(world.With<SplineMeshComponent>(
        handle, [&](SplineMeshComponent& mesh) noexcept { return mesh.SetSpline(straight); }));
    REQUIRE(world.Tick(1.0 / 60.0));
    for (const bool complex : {false, true}) {
        REQUIRE(TraceDown(world, 450.0, complex, hit));
        CHECK(fabs(hit.impactPoint.z - SlabHalfHeight) < 0.1);
    }

    REQUIRE(world.With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        return mesh.SetStaticMesh(SoftObjectRef<StaticMesh>(scene.allocator));
    }));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(!TraceDown(world, 450.0, true, hit) && !TraceDown(world, 450.0, false, hit));
}

// 뒤집은 단면의 도로와 거꾸로 따라가는 도로도 위에서 맞는다(한 면 삼각형이라 순서를 바꾸지 않으면
// 뚫린다).
TEST(SplineMesh_MirroredRoadStaysSolid) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    SplineMeshParams params = ArchParams();
    params.startScale = params.endScale = Vec2d(-1.0, 1.0);
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        REQUIRE(ApplySlab(mesh, scene.allocator, false, true));
        CHECK(mesh.SetSpline(params));
    }));
    REQUIRE(scene.world->Tick(1.0 / 60.0));
    HitResult hit;
    REQUIRE(TraceDown(*scene.world, 450.0, true, hit));
    CHECK(hit.impactPoint.z > 490.0 && hit.impactPoint.z < 496.0);

    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        CHECK(mesh.SetSpline(ArchParams()));
        CHECK(mesh.SetSplineBoundaries(static_cast<float>(SlabLength), 0.0f));
    }));
    REQUIRE(scene.world->Tick(1.0 / 60.0));
    REQUIRE(TraceDown(*scene.world, 450.0, true, hit));
    CHECK(hit.impactPoint.z > 490.0 && hit.impactPoint.z < 496.0);
}

// body 형상은 휜 원소이고 메시를 바꾸면 다시 만든다. 실제로 쓸 때까지 만들지 않는다.
TEST(SplineMesh_BodyGeometryFollowsMesh) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        const PrimitiveComponent& primitive = mesh;
        BodyGeometry none(scene.allocator);
        REQUIRE(primitive.BuildBodyGeometry(none));
        CHECK(none.IsEmpty());
        REQUIRE(ApplySlab(mesh, scene.allocator, true, true));
        BodyGeometry both(scene.allocator);
        REQUIRE(primitive.BuildBodyGeometry(both));
        REQUIRE(both.Size() == 2u);
        CHECK(both.View()[0].kind == BodyGeometryKind::Convex);
        CHECK(both.View()[1].kind == BodyGeometryKind::TriangleMesh);
        // 단순/복잡 규칙은 정적 메시와 같다.
        CHECK(both.View()[0].simpleQuery && !both.View()[0].complexQuery);
        CHECK(!both.View()[1].simpleQuery && both.View()[1].complexQuery);
        for (const CollisionComplexity complexity :
             {CollisionComplexity::ComplexAsSimple, CollisionComplexity::SimpleAsComplex}) {
            StaticMeshLoadInfo info(scene.allocator);
            REQUIRE(MakeSlabInfo(scene.allocator, true, true, info));
            info.complexity = complexity;
            REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
            BodyGeometry ruled(scene.allocator);
            REQUIRE(primitive.BuildBodyGeometry(ruled));
            REQUIRE(!ruled.IsEmpty());
            const bool usesTriangles = complexity == CollisionComplexity::ComplexAsSimple;
            for (const BodyShapeElement& element : ruled.View()) {
                const bool isTriangles = element.kind == BodyGeometryKind::TriangleMesh;
                // 고른 형상이 단순과 복잡 질의를 모두 받는다.
                if (isTriangles == usesTriangles) {
                    CHECK(element.simpleQuery && element.complexQuery);
                }
            }
        }

        REQUIRE(ApplySlab(mesh, scene.allocator, true, false, OtherAsset));
        BodyGeometry simple(scene.allocator);
        REQUIRE(primitive.BuildBodyGeometry(simple));
        CHECK(simple.Size() == 1u);
    }));
}

// navmesh 입력도 휜 윗면이다.
TEST(SplineMesh_NavigationUsesBentShape) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        REQUIRE(ApplySlab(mesh, scene.allocator, true, false));
        SplineMeshParams raised;
        raised.startPos.z = raised.endPos.z = 300.0;
        CHECK(mesh.SetSpline(raised));
        mesh.SetCanEverAffectNavigation(true);
    }));
    const PhysicsSettings physics;
    NavGeometry geometry;
    REQUIRE(CollectNavGeometry(*scene.world, physics, NavAreaTable(), geometry));
    REQUIRE(geometry.TriangleCount() > 0u);
    for (const Vec3d& vertex : geometry.vertices) {
        CHECK(fabs(vertex.z - 300.0) < SlabHalfHeight + 0.1);
    }
}

// 천 환경 몫도 휜다: 구는 옮기고 상자는 convex 캐시가 된다. 곡선을 바꾸면 다시 만든다.
TEST(SplineMesh_ClothEnvironmentIsBent) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    Allocator& allocator = scene.allocator;
    auto cloth = SharedPtr<ClothEnvironmentGeometry>::TryMake(allocator, allocator);
    REQUIRE(cloth);
    CollisionSphere sphere;
    sphere.center = Vec3d(50.0, 0.0, 0.0);
    sphere.radius = 4.0f;
    CollisionBox box;
    box.center = Vec3d(50.0, 0.0, 0.0);
    box.size = Vec3d(100.0, 40.0, 10.0);
    REQUIRE(cloth.Value()->geometry.spheres.TryPushBack(sphere) &&
            cloth.Value()->geometry.boxes.TryPushBack(box));
    cloth.Value()->triangleMeshCount = 1;
    StaticMeshLoadInfo info(allocator);
    REQUIRE(MakeSlabInfo(allocator, true, false, info));
    info.clothEnvironment = SharedPtr<const ClothEnvironmentGeometry>(Move(cloth.Value()));

    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        REQUIRE(ApplySlab(mesh, allocator, true, false));
        CHECK(mesh.ClothEnvironment() == nullptr);
        REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
        CHECK(mesh.SetSpline(ArchParams()));
        const ClothEnvironmentGeometry* bent = mesh.ClothEnvironment();
        REQUIRE(bent != nullptr);
        CHECK(bent == mesh.ClothEnvironment());
        CHECK(bent->triangleMeshCount == 1u);
        REQUIRE(bent->geometry.spheres.Size() == 1u);
        CHECK(NearVector(bent->geometry.spheres[0].center, Vec3d(500.0, 0.0, 500.0)));
        CHECK(bent->geometry.boxes.IsEmpty());
        REQUIRE(bent->geometry.convexes.Size() == 1u && bent->convexes.Size() == 1u);
        CHECK(bent->convexes[0].present && bent->convexes[0].points.Size() == BoxCorners);

        CHECK(mesh.SetSpline(SplineMeshParams()));
        const ClothEnvironmentGeometry* straight = mesh.ClothEnvironment();
        REQUIRE(straight != nullptr);
        CHECK(NearVector(straight->geometry.spheres[0].center, Vec3d(50.0, 0.0, 0.0)));
    }));
}

} // namespace spline_mesh_collision_tests_file
