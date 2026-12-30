#include "SectionTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <ProceduralMesh/ProceduralShapes.h>
#include <TestSupport/Test.h>

// 도형 함수 시험이다(Docs/Design/DynamicMesh 3.2·3.7절): UE와 같은 정점·번호, 앞면 방향, 빈 결과와
// 거부.
using namespace rocks;
namespace procedural_shapes_tests_file {
namespace {

bool IsEmptyGeometry(const ProceduralMeshGeometry& geometry) noexcept {
    return geometry.positions.IsEmpty() && geometry.indices.IsEmpty() &&
           geometry.normals.IsEmpty() && geometry.uvs.IsEmpty() && geometry.uv1s.IsEmpty() &&
           geometry.tangents.IsEmpty();
}

template <usize Count>
bool HasIndices(const Array<uint32>& indices, const uint32 (&expected)[Count]) noexcept {
    if (indices.Size() != Count) {
        return false;
    }
    for (usize index = 0; index < Count; ++index) {
        if (indices[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(ProceduralShapes_BoxFacesOutward) {
    SystemAllocator allocator;
    ProceduralMeshGeometry box(allocator);
    REQUIRE(GenerateBoxMesh(Vec3(10.0f, 20.0f, 30.0f), box));
    CHECK(box.positions.Size() == 24);
    CHECK(box.normals.Size() == 24);
    CHECK(box.uvs.Size() == 24);
    CHECK(box.tangents.Size() == 24);
    CHECK(box.indices.Size() == 36);
    CHECK(box.uv1s.IsEmpty());

    // UE의 첫 정점과 첫 두 삼각형이다.
    CHECK(box.positions[0] == Vec3(-10.0f, 20.0f, 30.0f));
    CHECK(box.uvs[2] == Vec2(1.0f, 1.0f));
    CHECK(box.indices[0] == 0);
    CHECK(box.indices[1] == 1);
    CHECK(box.indices[2] == 3);
    CHECK(box.indices[3] == 1);
    CHECK(box.indices[4] == 2);
    CHECK(box.indices[5] == 3);

    for (usize vertex = 0; vertex < box.normals.Size(); ++vertex) {
        CHECK(Dot(box.normals[vertex], box.tangents[vertex].direction) == 0.0f);
        // 정점은 자기 법선 쪽 면 위에 있다.
        CHECK(Dot(box.normals[vertex], box.positions[vertex]) > 0.0f);
    }

    ProceduralMeshSection section(allocator);
    REQUIRE(procedural_mesh_test::AppendGeometry(box, Vec3(), false, section));
    CHECK(procedural_mesh_test::FrontsMatchNormals(section, 0));
    CHECK(math::Abs(procedural_mesh_test::SignedVolume(section) - 48000.0) < 1.0e-3);
}

TEST(ProceduralShapes_BoxRejectsBadExtents) {
    SystemAllocator allocator;
    ProceduralMeshGeometry box(allocator);
    REQUIRE(GenerateBoxMesh(Vec3(1.0f, 1.0f, 1.0f), box));
    CHECK(GenerateBoxMesh(Vec3(1.0f, -1.0f, 1.0f), box).Error() == ErrorCode::InvalidArgument);
    CHECK(IsEmptyGeometry(box));
    CHECK(
        GenerateBoxMesh(Vec3(platform::PlatformMath::QuietNaN<float>(), 1.0f, 1.0f), box).Error() ==
        ErrorCode::InvalidArgument);
}

TEST(ProceduralShapes_QuadAppendsTwoTriangles) {
    SystemAllocator allocator;
    Array<uint32> indices(allocator);
    REQUIRE(indices.TryPushBack(9u));
    REQUIRE(AppendQuad(indices, 4, 5, 6, 7));
    const uint32 expected[] = {9, 4, 5, 7, 5, 6, 7};
    CHECK(HasIndices(indices, expected));
}

TEST(ProceduralShapes_GridTrianglesFollowWinding) {
    SystemAllocator allocator;
    Array<uint32> indices(allocator);
    REQUIRE(CreateGridTriangles(2, 3, true, indices));
    // 정점 번호는 x * 3 + y다.
    const uint32 forward[] = {0, 3, 1, 3, 4, 1, 1, 4, 2, 4, 5, 2};
    CHECK(HasIndices(indices, forward));

    REQUIRE(CreateGridTriangles(2, 2, false, indices));
    const uint32 backward[] = {0, 1, 2, 1, 3, 2};
    CHECK(HasIndices(indices, backward));
}

TEST(ProceduralShapes_WeldedGridIsCenteredAndFacesUp) {
    SystemAllocator allocator;
    ProceduralMeshGeometry grid(allocator);
    REQUIRE(CreateGridWelded(4, 3, 10.0f, grid));
    CHECK(grid.positions.Size() == 12);
    CHECK(grid.uvs.Size() == 12);
    CHECK(grid.indices.Size() == 36);
    CHECK(grid.positions[0] == Vec3(-15.0f, -10.0f, 0.0f));
    CHECK(grid.positions[1] == Vec3(-5.0f, -10.0f, 0.0f));
    CHECK(grid.positions[11] == Vec3(15.0f, 10.0f, 0.0f));
    CHECK(grid.uvs[0] == Vec2(0.0f, 0.0f));
    CHECK(grid.uvs[11] == Vec2(1.0f, 1.0f));

    ProceduralMeshSection section(allocator);
    REQUIRE(procedural_mesh_test::AppendGeometry(grid, Vec3(), false, section));
    // 정점의 기본 법선은 +Z다.
    CHECK(procedural_mesh_test::FrontsMatchNormals(section, 0));
    CHECK(math::Abs(procedural_mesh_test::TriangleArea(section, 0) - 600.0) < 1.0e-3);
}

TEST(ProceduralShapes_SplitGridKeepsUnrealLayout) {
    SystemAllocator allocator;
    ProceduralMeshGeometry grid(allocator);
    REQUIRE(CreateGridSplit(4, 3, 10.0f, grid));
    CHECK(grid.positions.Size() == 24);
    CHECK(grid.uv1s.Size() == 24);
    CHECK(grid.indices.Size() == 36);
    // 가운데를 정점 수로 잡고, 칸 번호를 5로 나눈 나머지가 높이다.
    CHECK(grid.positions[0] == Vec3(-20.0f, -15.0f, 0.0f));
    CHECK(grid.positions[2] == Vec3(-10.0f, -5.0f, 0.0f));
    CHECK(grid.positions[4 * 4] == Vec3(-10.0f, -5.0f, 40.0f));
    CHECK(grid.positions[5 * 4] == Vec3(0.0f, -5.0f, 0.0f));
    CHECK(grid.uvs[1] == Vec2(1.0f, 0.0f));
    CHECK(grid.uvs[3] == Vec2(0.0f, 1.0f));
    CHECK(grid.uv1s[0] == Vec2(0.5f / 4.0f, 0.5f / 3.0f));
    CHECK(grid.uv1s[0] == grid.uv1s[3]);
    CHECK(grid.indices[0] == 3);
    CHECK(grid.indices[1] == 1);
    CHECK(grid.indices[2] == 0);

    ProceduralMeshSection section(allocator);
    REQUIRE(procedural_mesh_test::AppendGeometry(grid, Vec3(), false, section));
    CHECK(procedural_mesh_test::FrontsMatchNormals(section, 0));
}

TEST(ProceduralShapes_GridSizeLimits) {
    SystemAllocator allocator;
    ProceduralMeshGeometry grid(allocator);
    Array<uint32> indices(allocator);
    REQUIRE(CreateGridWelded(3, 3, 1.0f, grid));
    REQUIRE(CreateGridWelded(1, 3, 1.0f, grid));
    CHECK(IsEmptyGeometry(grid));
    REQUIRE(CreateGridSplit(3, 0, 1.0f, grid));
    CHECK(IsEmptyGeometry(grid));
    REQUIRE(CreateGridTriangles(0, 0, true, indices));
    CHECK(indices.IsEmpty());

    CHECK(CreateGridWelded(-1, 3, 1.0f, grid).Error() == ErrorCode::InvalidArgument);
    CHECK(CreateGridSplit(3, -1, 1.0f, grid).Error() == ErrorCode::InvalidArgument);
    CHECK(CreateGridTriangles(100000, 100000, true, indices).Error() == ErrorCode::InvalidArgument);
    // 나눠 쓰면 들어가지만 칸마다 넷이면 uint32를 넘는다.
    CHECK(CreateGridSplit(40000, 40000, 1.0f, grid).Error() == ErrorCode::InvalidArgument);
    CHECK(CreateGridWelded(3, 3, platform::PlatformMath::Infinity<float>(), grid).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace procedural_shapes_tests_file
