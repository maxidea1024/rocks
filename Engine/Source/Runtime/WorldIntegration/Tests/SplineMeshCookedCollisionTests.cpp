#include "SplineMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/CookedLevelData.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeCook.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <WorldIntegration/Components/SplineMeshCollision.h>
#include <WorldIntegration/Components/SplineMeshCookedCollision.h>

// 휘는 메시의 쿠킹한 충돌 시험이다(Docs/Design/EngineRuntime 46.10절 시험 8). 쿠커와 레벨 끝단은
// MeshComponentCook의 시험이 본다.
namespace spline_mesh_cooked_collision_tests_file {

using namespace rocks;

namespace {

using namespace rocks::test::spline_mesh_test_support;

// 아래로 쏘는 광선이 시작하고 끝나는 높이다(cm).
constexpr double RowTraceTop = 2000.0;

ComponentBounds RowBox(double length) noexcept {
    ComponentBounds bounds;
    bounds.origin = Vec3d(length * 0.5, 0.0, 0.0);
    bounds.boxExtent = Vec3d(length * 0.5, SlabHalfWidth, SlabHalfHeight);
    return bounds;
}

SplineMeshCurve RowCurve(const SplineMeshParams& params) noexcept {
    return SplineMeshCurve(params, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0,
                           RowBox(SlabLength), RowBox(SlabLength));
}

// info의 충돌을 curve로 휘어 구운 행이다. 쿠커와 같은 함수를 쓴다.
bool MakeRow(Allocator& allocator, const SplineMeshCurve& curve, const StaticMeshLoadInfo& info,
             AssetId mesh, SplineMeshCookedCollision& out) noexcept {
    const PhysicsSettings settings;
    usize skipped = 0;
    if (!BendCollisionElements(curve, info.collisionElements.View(), true, out.elements, skipped)) {
        return false;
    }

    for (BodyShapeElement& element : out.elements) {
        if (element.kind != BodyGeometryKind::Convex) {
            continue;
        }

        auto shape = SharedPtr<CookedShape>::TryMake(allocator, allocator);
        if (!shape || !CookConvexShape(element.convex->points.View(), settings, *shape.Value())) {
            return false;
        }

        element.cooked = Move(shape.Value());
        element.convex.Reset();
    }

    if (info.triangles) {
        auto bent = BendTriangleMesh(curve, *info.triangles, allocator);
        auto shape = SharedPtr<CookedShape>::TryMake(allocator, allocator);
        if (!bent || !shape ||
            !CookTriangleMeshShape(bent.Value()->vertices.View(), bent.Value()->indices.View(),
                                   settings, *shape.Value())) {
            return false;
        }

        out.triangles = Move(shape.Value());
        if (!FindMirroredTriangles(curve, *info.triangles, out.mirroredTriangles)) {
            return false;
        }
    }

    out.key = SplineMeshCookedCollision::KeyOf(curve, mesh);
    return true;
}

// 판 메시를 활로 휜 행의 byte다.
bool ArchRowBytes(Allocator& allocator, Array<uint8>& out) noexcept {
    StaticMeshLoadInfo info(allocator);
    SplineMeshCookedCollision row(allocator);
    return MakeSlabInfo(allocator, true, true, info) &&
           MakeRow(allocator, RowCurve(ArchParams()), info, SlabAsset, row) &&
           row.TryWrite(out).IsOk();
}

Result<void> ReadRow(SplineMeshComponent& mesh, Span<const uint8> bytes) noexcept {
    CookedLevelDataReader reader(bytes);
    return mesh.ReadCookedLevelData(reader);
}

// 형상에 든 구운 원소 수다.
usize CookedElements(const SplineMeshComponent& mesh, Allocator& allocator) noexcept {
    const PrimitiveComponent& primitive = mesh;
    BodyGeometry geometry(allocator);
    CHECK(primitive.BuildBodyGeometry(geometry));
    usize count = 0;
    for (const BodyShapeElement& element : geometry.View()) {
        count += element.cooked ? 1u : 0u;
    }

    return count;
}

bool RowTrace(const World& world, double x, bool complex, HitResult& hit) noexcept {
    QueryParams params;
    params.traceComplex = complex;
    return LineTraceFirst(world, Vec3d(x, 0.0, RowTraceTop), Vec3d(x, 0.0, -RowTraceTop),
                          QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit);
}

} // namespace

// 키는 점을 옮기는 값과 메시를 모두 담고, 충돌을 바꾸지 않는 값은 담지 않는다.
TEST(SplineMesh_CookedKeyFollowsDeform) {
    const SplineMeshParams base = ArchParams();
    const ContentHash key = SplineMeshCookedCollision::KeyOf(RowCurve(base), SlabAsset);
    CHECK(key == SplineMeshCookedCollision::KeyOf(RowCurve(base), SlabAsset));
    CHECK(key != SplineMeshCookedCollision::KeyOf(RowCurve(base), OtherAsset));

    using Change = void (*)(SplineMeshParams&) noexcept;
    const Change changes[] = {
        [](SplineMeshParams& value) noexcept { value.startPos.y += 1.0; },
        [](SplineMeshParams& value) noexcept { value.startTangent.z += 1.0; },
        [](SplineMeshParams& value) noexcept { value.startScale.x += 1.0; },
        [](SplineMeshParams& value) noexcept { value.startRoll += 1.0f; },
        [](SplineMeshParams& value) noexcept { value.startOffset.y += 1.0; },
        [](SplineMeshParams& value) noexcept { value.endPos.x += 1.0; },
        [](SplineMeshParams& value) noexcept { value.endTangent.x += 1.0; },
        [](SplineMeshParams& value) noexcept { value.endScale.y += 1.0; },
        [](SplineMeshParams& value) noexcept { value.endRoll += 1.0f; },
        [](SplineMeshParams& value) noexcept { value.endOffset.x += 1.0; },
    };
    for (const Change change : changes) {
        SplineMeshParams changed = base;
        change(changed);
        CHECK(key != SplineMeshCookedCollision::KeyOf(RowCurve(changed), SlabAsset));
    }

    const ComponentBounds box = RowBox(SlabLength);
    const auto keyOf = [&](const Vec3d& up, SplineMeshAxis axis, bool smooth, double low,
                           double high, const ComponentBounds& section,
                           const ComponentBounds& source) noexcept {
        return SplineMeshCookedCollision::KeyOf(
            SplineMeshCurve(base, up, axis, smooth, low, high, section, source), SlabAsset);
    };
    const Vec3d up = Vec3d::UnitZ();
    CHECK(key != keyOf(Vec3d::UnitY(), SplineMeshAxis::X, false, 0.0, 0.0, box, box));
    CHECK(key != keyOf(up, SplineMeshAxis::Y, false, 0.0, 0.0, box, box));
    CHECK(key != keyOf(up, SplineMeshAxis::X, true, 0.0, 0.0, box, box));
    CHECK(key != keyOf(up, SplineMeshAxis::X, false, 0.0, 50.0, box, box));
    CHECK(key != keyOf(up, SplineMeshAxis::X, false, 0.0, 0.0, box, RowBox(50.0)));
    // 단면 상자는 bounds만 바꾼다.
    CHECK(key == keyOf(up, SplineMeshAxis::X, false, 0.0, 0.0, RowBox(50.0), box));
    SplineMeshParams cluster = base;
    cluster.polyteClusterBoundsScale += 1.0f;
    CHECK(key == SplineMeshCookedCollision::KeyOf(RowCurve(cluster), SlabAsset));
}

// 행의 byte는 원소와 형상을 그대로 되돌린다. 잘린 byte와 남는 byte는 손상이고 새 판은 거부한다.
TEST(SplineMesh_CookedRowBytes) {
    SystemAllocator allocator;
    StaticMeshLoadInfo info(allocator);
    REQUIRE(MakeSlabInfo(allocator, true, true, info));
    BodyShapeElement capsule = BodyShapeElement::Capsule(2.0, 10.0);
    capsule.center = Vec3d(25.0, 0.0, 5.0);
    capsule.collisionEnabled = CollisionEnabled::QueryOnly;
    capsule.contributeToMass = false;
    REQUIRE(info.collisionElements.TryPushBack(capsule));
    SplineMeshCookedCollision row(allocator);
    REQUIRE(MakeRow(allocator, RowCurve(ArchParams()), info, SlabAsset, row));
    // 물리가 거부한 껍질은 빈 자리다.
    BodyShapeElement refused;
    refused.kind = BodyGeometryKind::Convex;
    REQUIRE(row.elements.TryPushBack(refused));
    row.skippedElements = 3;
    Array<uint8> bytes(allocator);
    REQUIRE(row.TryWrite(bytes));

    auto read = SplineMeshCookedCollision::TryRead(bytes.View(), allocator);
    REQUIRE(read);
    const SplineMeshCookedCollision& copy = *read.Value();
    CHECK(copy.key == row.key);
    REQUIRE(copy.elements.Size() == 3u);
    REQUIRE(copy.elements[0].kind == BodyGeometryKind::Convex && copy.elements[0].cooked);
    CHECK(copy.elements[0].cooked->hash == row.elements[0].cooked->hash);
    CHECK(copy.elements[1].kind == BodyGeometryKind::Capsule);
    CHECK(copy.elements[1].center == row.elements[1].center);
    CHECK(copy.elements[1].rotation == row.elements[1].rotation);
    CHECK(copy.elements[1].radius == row.elements[1].radius);
    CHECK(copy.elements[1].halfHeight == row.elements[1].halfHeight);
    CHECK(copy.elements[1].collisionEnabled == CollisionEnabled::QueryOnly);
    CHECK(!copy.elements[1].contributeToMass);
    CHECK(copy.elements[2].kind == BodyGeometryKind::Convex && !copy.elements[2].cooked);
    REQUIRE(copy.triangles);
    CHECK(copy.triangles->hash == row.triangles->hash);
    CHECK(!copy.hasRefusedTriangles && copy.skippedElements == 3u);

    const usize sizes[] = {0, 3, 8, 40, bytes.Size() / 2, bytes.Size() - 1};
    for (const usize size : sizes) {
        auto cut = SplineMeshCookedCollision::TryRead(bytes.View().Slice(0, size), allocator);
        CHECK(!cut && cut.Error() == ErrorCode::CorruptData);
    }

    REQUIRE(bytes.TryPushBack(uint8{0}));
    auto longer = SplineMeshCookedCollision::TryRead(bytes.View(), allocator);
    CHECK(!longer && longer.Error() == ErrorCode::CorruptData);
    // 네 글자 표식 뒤가 판이다.
    bytes[4] = static_cast<uint8>(SplineMeshCookedCollision::Version + 1);
    auto newer = SplineMeshCookedCollision::TryRead(bytes.View(), allocator);
    CHECK(!newer && newer.Error() == ErrorCode::Unsupported);

    // 상자는 휘면 convex다. 행에 들 수 없다.
    SplineMeshCookedCollision wrong(allocator);
    REQUIRE(wrong.elements.TryPushBack(BodyShapeElement::Box(Vec3d(1.0, 1.0, 1.0))));
    Array<uint8> unused(allocator);
    CHECK(wrong.TryWrite(unused).Error() == ErrorCode::InvalidArgument);

    // 거부된 삼각형은 형상이 없다. 메시에 삼각형이 없는 것과 구별된다.
    row.hasRefusedTriangles = true;
    unused.Clear();
    CHECK(row.TryWrite(unused).Error() == ErrorCode::InvalidArgument);
    row.triangles.Reset();
    unused.Clear();
    REQUIRE(row.TryWrite(unused));
    auto refusedRow = SplineMeshCookedCollision::TryRead(unused.View(), allocator);
    REQUIRE(refusedRow);
    CHECK(refusedRow.Value()->hasRefusedTriangles && !refusedRow.Value()->triangles);
}

// 거울상 삼각형의 번호는 행에 남고, 행을 쓰는 컴포넌트의 UV는 그 번호로 차례를 맞춘다. 커지지 않는
// 번호와 형상 없는 번호, 메시에 없는 번호는 받지 않는다.
TEST(SplineMesh_CookedRowMirroredTriangles) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    constexpr uint32 Triangles = SlabSegments * 2;
    StaticMeshLoadInfo info(scene.allocator);
    REQUIRE(MakeSlabInfo(scene.allocator, false, true, info));
    info.triangleUvs = MakeCornerUvs(scene.allocator, Triangles);
    REQUIRE(info.triangleUvs);
    SplineMeshParams params = ArchParams();
    params.startScale = params.endScale = Vec2d(-1.0, 1.0);
    SplineMeshCookedCollision row(scene.allocator);
    REQUIRE(MakeRow(scene.allocator, RowCurve(params), info, SlabAsset, row));
    REQUIRE(row.mirroredTriangles.Size() == Triangles);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(row.TryWrite(bytes));
    auto read = SplineMeshCookedCollision::TryRead(bytes.View(), scene.allocator);
    REQUIRE(read && read.Value()->mirroredTriangles.Size() == Triangles);
    for (uint32 triangle = 0; triangle < Triangles; ++triangle) {
        CHECK(read.Value()->mirroredTriangles[triangle] == triangle);
    }

    for (const usize cut : {usize{1}, sizeof(uint32), sizeof(uint32) * Triangles}) {
        auto shorter = SplineMeshCookedCollision::TryRead(bytes.View().Slice(0, bytes.Size() - cut),
                                                          scene.allocator);
        CHECK(!shorter && shorter.Error() == ErrorCode::CorruptData);
    }

    // 마지막 번호를 0으로 바꾼다.
    Array<uint8> broken(scene.allocator);
    REQUIRE(broken.TryAppend(bytes.View()));
    broken[broken.Size() - sizeof(uint32)] = 0;
    auto unordered = SplineMeshCookedCollision::TryRead(broken.View(), scene.allocator);
    CHECK(!unordered && unordered.Error() == ErrorCode::CorruptData);

    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        SoftObjectRef<StaticMesh> reference(scene.allocator);
        REQUIRE(reference.TryAssign(SlabAsset, {}));
        REQUIRE(mesh.SetStaticMesh(reference));
        REQUIRE(ReadRow(mesh, bytes.View()));
        REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
        CHECK(mesh.SetSpline(params));
        const PrimitiveComponent& primitive = mesh;
        BodyGeometry geometry(scene.allocator);
        REQUIRE(primitive.BuildBodyGeometry(geometry));
        REQUIRE(geometry.View().Size() == 1u && geometry.View()[0].cooked);
        REQUIRE(geometry.View()[0].triangleUvs);
        const TriangleUvData& uvs = *geometry.View()[0].triangleUvs;
        for (uint32 triangle = 0; triangle < Triangles; ++triangle) {
            CHECK(uvs.At(1, triangle, 0) == info.triangleUvs->At(1, triangle, 0));
            CHECK(uvs.At(1, triangle, 1) == info.triangleUvs->At(1, triangle, 2));
            CHECK(uvs.At(1, triangle, 2) == info.triangleUvs->At(1, triangle, 1));
        }
    }));

    // 메시의 삼각형보다 큰 번호다. 형식은 맞지만 쓸 수 없다.
    row.mirroredTriangles[Triangles - 1] = Triangles;
    bytes.Clear();
    REQUIRE(row.TryWrite(bytes));
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        REQUIRE(ReadRow(mesh, bytes.View()));
        const PrimitiveComponent& primitive = mesh;
        BodyGeometry geometry(scene.allocator);
        CHECK(primitive.BuildBodyGeometry(geometry).Error() == ErrorCode::CorruptData);
    }));

    bytes.Clear();
    row.mirroredTriangles[Triangles - 1] = 0;
    CHECK(row.TryWrite(bytes).Error() == ErrorCode::InvalidArgument);
    row.mirroredTriangles[Triangles - 1] = Triangles - 1;
    row.triangles.Reset();
    CHECK(row.TryWrite(bytes).Error() == ErrorCode::InvalidArgument);
}

// 쿠킹이 거부한 껍질은 메시에 소스 점이 있어도 다시 만들지 않는다. 다시 만들면 body 전체가
// 실패한다.
TEST(SplineMesh_RefusedRowElementStaysOut) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    StaticMeshLoadInfo info(scene.allocator);
    REQUIRE(MakeSlabInfo(scene.allocator, true, false, info));
    SplineMeshCookedCollision row(scene.allocator);
    REQUIRE(MakeRow(scene.allocator, RowCurve(ArchParams()), info, SlabAsset, row));
    BodyShapeElement refused;
    refused.kind = BodyGeometryKind::Convex;
    REQUIRE(row.elements.TryPushBack(refused));
    Array<uint8> bytes(scene.allocator);
    REQUIRE(row.TryWrite(bytes));
    // 네 점이 같은 껍질이다. 물리가 거부한다.
    auto points = SharedPtr<ConvexHullPoints>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(points && points.Value()->points.TryResize(4));
    REQUIRE(info.collisionElements.TryPushBack(BodyShapeElement::Convex(Move(points.Value()))));
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        SoftObjectRef<StaticMesh> reference(scene.allocator);
        REQUIRE(reference.TryAssign(SlabAsset, {}));
        REQUIRE(mesh.SetStaticMesh(reference));
        REQUIRE(ReadRow(mesh, bytes.View()));
        REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
        CHECK(mesh.SetSpline(ArchParams()));
        const PrimitiveComponent& primitive = mesh;
        BodyGeometry geometry(scene.allocator);
        CHECK(primitive.BuildBodyGeometry(geometry));
        REQUIRE(geometry.View().Size() == 1u);
        CHECK(geometry.View()[0].cooked);
    }));
    REQUIRE(scene.world->Tick(1.0 / 60.0));
    HitResult hit;
    CHECK(RowTrace(*scene.world, 450.0, false, hit) && hit.component == handle);
}

// 행은 구운 때의 곡선과 메시일 때만 쓰고, 값을 되돌리면 다시 쓴다. 손상된 행은 없는 것과 같다.
TEST(SplineMesh_CookedRowFollowsCurveAndMesh) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    Array<uint8> bytes(scene.allocator);
    REQUIRE(ArchRowBytes(scene.allocator, bytes));
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        REQUIRE(ReadRow(mesh, bytes.View()));
        REQUIRE(ApplySlab(mesh, scene.allocator, true, true));
        CHECK(mesh.SetSpline(ArchParams()));
        // 껍질과 삼각형이다.
        CHECK(CookedElements(mesh, scene.allocator) == 2u);

        SplineMeshParams moved = ArchParams();
        moved.endPos.y = 10.0;
        CHECK(mesh.SetSpline(moved));
        CHECK(CookedElements(mesh, scene.allocator) == 0u);
        CHECK(mesh.SetSpline(ArchParams()));
        CHECK(CookedElements(mesh, scene.allocator) == 2u);

        REQUIRE(ApplySlab(mesh, scene.allocator, true, true, OtherAsset));
        CHECK(CookedElements(mesh, scene.allocator) == 0u);
        REQUIRE(ApplySlab(mesh, scene.allocator, true, true));
        CHECK(CookedElements(mesh, scene.allocator) == 2u);

        CHECK(ReadRow(mesh, bytes.View().Slice(0, bytes.Size() - 1)).Error() ==
              ErrorCode::CorruptData);
        CHECK(CookedElements(mesh, scene.allocator) == 0u);
    }));
}

// 구운 형상으로도 광선이 휜 도로에 맞는다. 메시에 소스 삼각형이 없고 구운 삼각형만 있어도(전용
// 서버) 행의 삼각형으로 부딪힌다.
TEST(SplineMesh_CookedRowCollides) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    Array<uint8> bytes(scene.allocator);
    REQUIRE(ArchRowBytes(scene.allocator, bytes));
    for (const bool triangles : {true, false}) {
        REQUIRE(
            scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
                REQUIRE(ReadRow(mesh, bytes.View()));
                REQUIRE(ApplySlab(mesh, scene.allocator, true, triangles));
                CHECK(mesh.SetSpline(ArchParams()));
                CHECK(CookedElements(mesh, scene.allocator) == 2u);
            }));
        REQUIRE(scene.world->Tick(1.0 / 60.0));
        HitResult hit;
        REQUIRE(RowTrace(*scene.world, 450.0, true, hit));
        CHECK(hit.component == handle);
        CHECK(hit.impactPoint.z > 490.0 && hit.impactPoint.z < 496.0);
        REQUIRE(RowTrace(*scene.world, 450.0, false, hit));
        CHECK(fabs(hit.impactPoint.z) < 10.0);
    }
}

// 휠 수 없는 형상이 있으면 한 번 알린다. 쿠킹한 충돌이 필요 없다고 한 컴포넌트는 알리지 않는다.
TEST(SplineMesh_MissingRowIsReportedOnce) {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    SystemAllocator logAllocator;
    // sink는 LogSystem보다 오래 산다.
    SplineWarningCounter counter("SplineMeshCollisionNotCooked");
    LogSystem logs(logAllocator, config);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const auto applyCookedOnly = [&](SplineMeshComponent& mesh) noexcept {
        SoftObjectRef<StaticMesh> reference(scene.allocator);
        REQUIRE(reference.TryAssign(SlabAsset, {}));
        REQUIRE(mesh.SetStaticMesh(reference));
        StaticMeshLoadInfo info(scene.allocator);
        REQUIRE(MakeSlabInfo(scene.allocator, false, false, info));
        auto shape = SharedPtr<CookedShape>::TryMake(scene.allocator, scene.allocator);
        REQUIRE(shape);
        info.cookedTriangles = Move(shape.Value());
        REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
        CHECK(CookedElements(mesh, scene.allocator) == 0u);
    };
    const ObjectHandle quiet = scene.Add();
    REQUIRE(!quiet.IsNull());
    REQUIRE(scene.world->With<SplineMeshComponent>(quiet, [&](SplineMeshComponent& mesh) noexcept {
        mesh.SetNeverNeedsCookedCollisionData(true);
        applyCookedOnly(mesh);
    }));
    (void)logs.Pump();
    CHECK(counter.warnings == 0u);

    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        applyCookedOnly(mesh);
        CHECK(mesh.SetSpline(ArchParams()));
        CHECK(CookedElements(mesh, scene.allocator) == 0u);
    }));
    (void)logs.Pump();
    CHECK(counter.warnings == 1u);
}

} // namespace spline_mesh_cooked_collision_tests_file
