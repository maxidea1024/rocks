#include "SplineMeshCookTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <MeshTools/StaticMeshBoundsBuild.h>

// 쿠킹하지 않고 구하는 정적 메시 상자의 시험이다(Docs/Design/Terrain 8.13.6절). 쿠킹한 메시를 실행
// 중에 읽은 값과 대조한다. 높이 그림으로 민 메시는 MeshTools의 시험이 본다
// (StaticMeshCookPolyteTests.cpp).
namespace static_mesh_bounds_build_tests_file {

using namespace rocks;

namespace {

using namespace rocks::test::spline_mesh_cook;

constexpr uint64 BuiltId = 5631;
constexpr uint64 EmptyId = 5632;
constexpr uint64 WideId = 5633;

ErrorCode BoundsError(SplineCookScene& scene, uint64 id, CookDependencyOpener* opener) noexcept {
    CookContext context = scene.Context(opener);
    return BuildStaticMeshBounds(context, FixedId(id)).Error();
}

} // namespace

// LOD 0의 상자와 반지름이 쿠킹한 메시와 같다. 뒤의 LOD가 더 커도 LOD 0의 것이다. 빈 메시는 0이다.
TEST(StaticMeshBoundsBuild_MatchesCookedMesh) {
    SplineCookScene scene("static-mesh-bounds-build");
    SplineCookMesh plain;
    plain.id = BuiltId;
    SplineCookMesh wide;
    wide.id = WideId;
    wide.scaleY[0] = 2.0;
    wide.scaleY[1] = 3.0;
    SplineCookMesh empty;
    empty.id = EmptyId;
    empty.scaleY[0] = 0.0;
    const SplineCookMesh meshes[] = {plain, wide, empty};
    REQUIRE(scene.Start(meshes));
    uint64 opens = 0;
    EditorDependencyOpener opener(*scene.set, opens);
    const double widths[] = {QuadSide, QuadSide * 2.0, 0.0};
    for (usize index = 0; index < 3; ++index) {
        const uint64 id = meshes[index].id;
        CookContext context = scene.Context(&opener);
        auto built = BuildStaticMeshBounds(context, FixedId(id));
        REQUIRE(built);
        StaticMeshLoadInfo info(scene.env.allocator);
        REQUIRE(scene.LoadCookedMesh(id, info));
        const MeshBuildBounds& value = built.Value();
        const ComponentBounds bounds =
            StaticMeshComponentBounds(Box<double>(value.boxMin, value.boxMax), value.sphereRadius);
        CHECK(bounds.origin == info.sourceBounds.origin);
        CHECK(bounds.boxExtent == info.sourceBounds.boxExtent);
        CHECK(bounds.sphereRadius == info.sourceBounds.sphereRadius);
        CHECK(value.boxMax.y == widths[index]);
    }
}

// 의존을 열 수 없거나 정적 메시가 아니면 그 에셋을 알리고 실패한다.
TEST(StaticMeshBoundsBuild_ReportsFailures) {
    SplineCookScene scene("static-mesh-bounds-build-failures");
    SplineCookMesh mesh;
    mesh.id = BuiltId;
    REQUIRE(scene.Start(Span<const SplineCookMesh>(&mesh, 1)));
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/NotAMesh");
    REQUIRE(path);
    REQUIRE(NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, path.Value(),
                          FixedId(SplineCookLevelId)));
    uint64 opens = 0;
    EditorDependencyOpener opener(*scene.set, opens);
    CHECK(BoundsError(scene, BuiltId, &opener) == ErrorCode::None);
    CHECK(BoundsError(scene, BuiltId, nullptr) == ErrorCode::InvalidArgument);
    CHECK(scene.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(scene.failure.related == FixedId(BuiltId));
    CHECK(BoundsError(scene, SplineCookLevelId, &opener) == ErrorCode::TypeMismatch);
    CHECK(scene.failure.code == AssetDiagnosticCode::TypeMismatch);
    CHECK(scene.failure.related == FixedId(SplineCookLevelId));
    CHECK(BoundsError(scene, NowhereId, &opener) != ErrorCode::None);
    CHECK(scene.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(scene.failure.related == FixedId(NowhereId));
}

} // namespace static_mesh_bounds_build_tests_file
