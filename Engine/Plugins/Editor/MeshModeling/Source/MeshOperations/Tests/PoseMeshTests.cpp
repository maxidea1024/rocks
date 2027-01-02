#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <MeshOperations/PoseMesh.h>
#include <TestSupport/Test.h>

// 편집 중인 메시에 자세를 입히고 벗기는 시험이다(Docs/Design/MeshModeling 3.5절).
namespace pose_mesh_tests_file {

using namespace rocks;

namespace {

// 행 벡터 규약의 이동과 배율이다.
SkinningMatrix Moved(float x, float y, float z, float scale = 1.0f) noexcept {
    SkinningMatrix matrix;
    const float offset[3] = {x, y, z};
    for (usize column = 0; column < 3; ++column) {
        matrix.columns[column][column] = scale;
        matrix.columns[column][3] = offset[column];
    }

    return matrix;
}

// z를 축으로 90도 돌려 +x를 +y로 보낸다.
SkinningMatrix QuarterTurn() noexcept {
    SkinningMatrix matrix;
    matrix.columns[1][0] = 1.0f;
    matrix.columns[0][1] = -1.0f;
    matrix.columns[2][2] = 1.0f;
    return matrix;
}

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < 1.0e-4;
}

struct Fixture {
    bool Start() noexcept {
        if (!EnableStandardLayers(mesh) || !BuildCubeMesh(mesh, 10.0)) {
            return false;
        }

        auto layer = mesh.Attributes().AddSkinLayer("");
        auto morph = mesh.Attributes().AddMorphLayer("Smile");
        return layer && morph && posed.CopyFrom(mesh);
    }

    bool Bind(uint32 vertex, Span<const MeshBoneWeight> items) noexcept {
        return mesh.Attributes().SkinLayer(0)->Set(vertex, MeshBoneWeights::From(items)) ==
               MeshEditStatus::Ok;
    }

    SystemAllocator allocator;
    DynamicMesh mesh{allocator};
    DynamicMesh posed{allocator};
};

TEST(PoseMesh_RestPoseKeepsTheMesh) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const SkinningMatrix bones[] = {Moved(0.0f, 0.0f, 0.0f)};
    const MeshPose poses[] = {MeshPose{}, MeshPose{bones, {}}};
    for (const MeshPose& pose : poses) {
        REQUIRE(PoseMesh(fixture.mesh, pose, fixture.posed));
        for (const uint32 vertex : fixture.mesh.Vertices()) {
            CHECK(IsNear(fixture.posed.Position(vertex), fixture.mesh.Position(vertex)));
        }
    }
}

TEST(PoseMesh_PoseVerticesMatchesTheWholeMesh) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const SkinningMatrix bones[] = {Moved(5.0f, 0.0f, 0.0f), QuarterTurn()};
    const MeshPose pose{bones, {}};
    REQUIRE(PoseMesh(fixture.mesh, pose, fixture.posed));
    const Vec3d before = fixture.posed.Position(4);

    const MeshBoneWeight turned[] = {{1, 1}};
    REQUIRE(fixture.Bind(1, turned));
    REQUIRE(fixture.Bind(2, turned));
    const uint32 changed[] = {1, 2};
    REQUIRE(PoseVertices(fixture.mesh, pose, changed, fixture.posed));
    CHECK(IsNear(fixture.posed.Position(4), before));

    DynamicMesh whole(fixture.allocator);
    REQUIRE(whole.CopyFrom(fixture.mesh));
    REQUIRE(PoseMesh(fixture.mesh, pose, whole));
    for (const uint32 vertex : whole.Vertices()) {
        CHECK(IsNear(fixture.posed.Position(vertex), whole.Position(vertex)));
    }

    const MeshNormalOverlay& normals = *whole.Attributes().Normals();
    for (const uint32 element : normals.Elements()) {
        CHECK(IsNear(Vec3d(fixture.posed.Attributes().Normals()->GetValue(element)),
                     Vec3d(normals.GetValue(element))));
    }

    const uint32 missing[] = {whole.VertexIdLimit()};
    CHECK(PoseVertices(fixture.mesh, pose, missing, fixture.posed).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(PoseMesh_BlendsBonesAndMorphs) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const MeshBoneWeight one[] = {{1, 1}};
    const MeshBoneWeight half[] = {{0, 1}, {1, 1}};
    REQUIRE(fixture.Bind(1, one));
    REQUIRE(fixture.Bind(2, half));
    REQUIRE(fixture.mesh.Attributes().MorphLayer(0)->Set(3, {0.0f, 0.0f, 4.0f}) ==
            MeshEditStatus::Ok);
    const SkinningMatrix bones[] = {Moved(100.0f, 0.0f, 0.0f), Moved(0.0f, 0.0f, 50.0f)};
    const float morphs[] = {0.5f};
    const MeshPose pose{bones, morphs};
    REQUIRE(PoseMesh(fixture.mesh, pose, fixture.posed));
    const auto offset = [&](uint32 vertex) noexcept {
        return fixture.posed.Position(vertex) - fixture.mesh.Position(vertex);
    };
    // 가중치가 없는 정점은 루트 본을 따른다.
    CHECK(IsNear(offset(0), {100.0, 0.0, 0.0}));
    CHECK(IsNear(offset(1), {0.0, 0.0, 50.0}));
    CHECK(math::Abs(offset(2).x - 50.0) < 0.01 && math::Abs(offset(2).z - 25.0) < 0.01);
    CHECK(IsNear(offset(3), {100.0, 0.0, 2.0}));

    // 벗기면 원래 자리다.
    for (const uint32 vertex : fixture.mesh.Vertices()) {
        const Optional<Vec3d> rest =
            UnposePosition(fixture.mesh, pose, vertex, fixture.posed.Position(vertex));
        REQUIRE(rest.HasValue());
        CHECK(IsNear(*rest, fixture.mesh.Position(vertex)));
    }
}

TEST(PoseMesh_TurnsNormalsAndTangents) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const SkinningMatrix bones[] = {QuarterTurn()};
    REQUIRE(PoseMesh(fixture.mesh, {bones, {}}, fixture.posed));
    const MeshNormalOverlay& normals = *fixture.mesh.Attributes().Normals();
    const MeshNormalOverlay& turned = *fixture.posed.Attributes().Normals();
    REQUIRE(normals.ElementCount() > 0);
    for (const uint32 element : normals.Elements()) {
        const Vec3 before = normals.GetValue(element);
        const Vec3 after = turned.GetValue(element);
        CHECK(IsNear(Vec3d(after), Vec3d(Vec3(-before.y, before.x, before.z))));
    }

    const Vec3d corner = fixture.mesh.Position(1);
    CHECK(IsNear(fixture.posed.Position(1), {-corner.y, corner.x, corner.z}));
}

TEST(PoseMesh_RefusesWhatItCannotPose) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const MeshBoneWeight missing[] = {{7, 1}};
    const SkinningMatrix flat[] = {Moved(0.0f, 0.0f, 0.0f, 0.0f)};
    CHECK(!UnposePosition(fixture.mesh, {flat, {}}, 0, {}).HasValue());
    CHECK(!UnposePosition(fixture.mesh, {}, 12345, {}).HasValue());
    // 크기를 0으로 한 본은 접힌 채 그린다.
    REQUIRE(PoseMesh(fixture.mesh, {flat, {}}, fixture.posed));
    CHECK(IsNear(fixture.posed.Position(0), {}));

    REQUIRE(fixture.Bind(0, missing));
    CHECK(PoseMesh(fixture.mesh, {flat, {}}, fixture.posed).Error() == ErrorCode::InvalidArgument);
    CHECK(!UnposePosition(fixture.mesh, {flat, {}}, 0, {}).HasValue());

    DynamicMesh other(fixture.allocator);
    CHECK(PoseMesh(fixture.mesh, {}, other).Error() == ErrorCode::InvalidArgument);
}

} // namespace

} // namespace pose_mesh_tests_file
