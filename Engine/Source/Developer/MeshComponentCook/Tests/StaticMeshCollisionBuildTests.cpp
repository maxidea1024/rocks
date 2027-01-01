#include "SplineMeshCookTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <MeshTools/StaticMeshCollisionBuild.h>

// 쿠킹 중에 만드는 정적 메시 충돌 소스의 시험이다(Docs/Design/EngineRuntime 46.6절). 쿠킹한 메시를
// 실행 중에 읽은 값과 대조한다. 휘는 메시 쿠커의 시험과 장면을 나누므로 이 모듈에 둔다.
namespace static_mesh_collision_build_tests_file {

using namespace rocks;

namespace {

using namespace rocks::test::spline_mesh_cook;

constexpr uint64 BuiltId = 5621;
constexpr uint64 EmptyId = 5622;
constexpr uint64 WideId = 5623;
constexpr uint64 HeightsId = 5624;

ErrorCode BuildError(SplineCookScene& scene, uint64 id, CookDependencyOpener* opener) noexcept {
    CookContext context = scene.Context(opener);
    StaticMeshCollisionBuild out(scene.env.allocator);
    auto built = BuildStaticMeshCollision(context, FixedId(id), out);
    return built ? ErrorCode::None : built.Error();
}

} // namespace

// 상자, 반지름, 기본 충돌, 삼각형이 쿠킹한 메시와 같다. 복잡 충돌 메시가 있으면 삼각형만 그 메시의
// 것이다.
TEST(StaticMeshCollisionBuild_MatchesCookedMesh) {
    SplineCookScene scene("static-mesh-collision-build");
    SplineCookMesh wide;
    wide.id = WideId;
    wide.scaleY[0] = 2.0;
    SplineCookMesh mesh;
    mesh.id = BuiltId;
    mesh.complex = WideId;
    mesh.profile = "OverlapAll";
    const SplineCookMesh meshes[] = {wide, mesh};
    REQUIRE(scene.Start(meshes));
    uint64 opens = 0;
    EditorDependencyOpener opener(*scene.set, opens);
    CookContext context = scene.Context(&opener);
    StaticMeshCollisionBuild built(scene.env.allocator);
    REQUIRE(BuildStaticMeshCollision(context, FixedId(BuiltId), built));
    StaticMeshLoadInfo info(scene.env.allocator);
    REQUIRE(scene.LoadCookedMesh(BuiltId, info));
    const ComponentBounds bounds = StaticMeshComponentBounds(built.box, built.sphereRadius);
    CHECK(bounds.origin == info.sourceBounds.origin);
    CHECK(bounds.boxExtent == info.sourceBounds.boxExtent);
    CHECK(bounds.sphereRadius == info.sourceBounds.sphereRadius);
    CHECK(built.defaultCollision.profileName.View() == "OverlapAll");
    CHECK(built.simpleCollision.boxes.Size() == 1u && built.convexes.IsEmpty());
    REQUIRE(built.triangles);
    CHECK(built.triangles->indices.Size() == 6u);
    double widest = 0.0;
    for (const Vec3d& vertex : built.triangles->vertices) {
        widest = vertex.y > widest ? vertex.y : widest;
    }

    CHECK(widest == QuadSide * 2.0);
}

// 높이 그림으로 미는 메시의 상자와 삼각형은 쿠킹한 메시처럼 민 모양이다. 상자는 밀기 전 모양도
// 담는다.
TEST(StaticMeshCollisionBuild_MatchesDisplacedMesh) {
    SplineCookScene scene("static-mesh-collision-build-displaced");
    SplineCookMesh mesh;
    mesh.id = BuiltId;
    mesh.heights = HeightsId;
    REQUIRE(scene.Start(Span<const SplineCookMesh>(&mesh, 1)));
    uint64 opens = 0;
    EditorDependencyOpener opener(*scene.set, opens);
    CookContext context = scene.Context(&opener);
    StaticMeshCollisionBuild built(scene.env.allocator);
    REQUIRE(BuildStaticMeshCollision(context, FixedId(BuiltId), built));
    CHECK(scene.warnings.IsEmpty());
    StaticMeshLoadInfo info(scene.env.allocator);
    REQUIRE(scene.LoadCookedMesh(BuiltId, info));
    const ComponentBounds bounds = StaticMeshComponentBounds(built.box, built.sphereRadius);
    CHECK(bounds.origin == info.sourceBounds.origin);
    CHECK(bounds.boxExtent == info.sourceBounds.boxExtent);
    CHECK(bounds.sphereRadius == info.sourceBounds.sphereRadius);
    CHECK(fabs(built.box.max.z - built.box.min.z - QuadPush) < 0.01);
    REQUIRE(built.triangles && !built.triangles->vertices.IsEmpty());
    for (const Vec3d& vertex : built.triangles->vertices) {
        CHECK(fabs(vertex.z + QuadPush) < 0.01);
    }
}

// 의존을 열 수 없거나, 정적 메시가 아니거나, 쓸 소스 LOD가 없으면 그 메시를 알리고 실패한다.
TEST(StaticMeshCollisionBuild_ReportsFailures) {
    SplineCookScene scene("static-mesh-collision-build-failures");
    SplineCookMesh mesh;
    mesh.id = BuiltId;
    SplineCookMesh empty;
    empty.id = EmptyId;
    empty.scaleY[0] = 0.0;
    const SplineCookMesh meshes[] = {mesh, empty};
    REQUIRE(scene.Start(meshes));
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/NotAMesh");
    REQUIRE(path);
    REQUIRE(NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, path.Value(),
                          FixedId(SplineCookLevelId)));
    uint64 opens = 0;
    EditorDependencyOpener opener(*scene.set, opens);
    CHECK(BuildError(scene, BuiltId, &opener) == ErrorCode::None);
    CHECK(BuildError(scene, BuiltId, nullptr) != ErrorCode::None);
    CHECK(scene.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(scene.failure.related == FixedId(BuiltId));
    CHECK(BuildError(scene, SplineCookLevelId, &opener) == ErrorCode::TypeMismatch);
    CHECK(scene.failure.code == AssetDiagnosticCode::TypeMismatch);
    CHECK(scene.failure.related == FixedId(SplineCookLevelId));
    CHECK(BuildError(scene, EmptyId, &opener) != ErrorCode::None);
    CHECK(scene.failure.code == AssetDiagnosticCode::InvalidSource);
    CHECK(scene.failure.related == FixedId(EmptyId));
    CHECK(BuildError(scene, NowhereId, &opener) != ErrorCode::None);
    CHECK(scene.failure.related == FixedId(NowhereId));
}

} // namespace static_mesh_collision_build_tests_file
