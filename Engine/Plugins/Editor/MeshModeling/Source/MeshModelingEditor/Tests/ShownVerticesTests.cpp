#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ShownVertices.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <TestSupport/Test.h>

// 도구와 미리보기가 바뀐 정점만 주고받는 것의 시험이다(Docs/Design/MeshModeling 6.6절).
namespace shown_vertices_tests_file {

using namespace rocks;

// 그린 뒤에야 자리가 있고, 읽은 뒤에 바뀐 것만 다시 준다.
TEST(ShownVertices_ReadsWhatMoved) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildCubeMesh(mesh, 10.0));
    editor::ShownVertices shown(allocator);
    Array<Vec3d> positions(allocator);
    Array<uint32> moved(allocator);
    CHECK(shown.Read(0, positions, moved).Error() == ErrorCode::NotReady);

    REQUIRE(shown.SetPositions(mesh));
    auto read = shown.Read(0, positions, moved);
    REQUIRE(read);
    const uint64 first = read.Value();
    CHECK(moved.Size() == mesh.VertexCount() && positions[3] == mesh.Position(3));
    read = shown.Read(first, positions, moved);
    REQUIRE(read);
    CHECK(read.Value() == first && moved.IsEmpty());

    // 두 번에 나눠 바뀐 것을 한꺼번에 읽는다.
    (void)mesh.SetPosition(3, {1.0, 2.0, 3.0});
    const uint32 three[] = {3};
    shown.UpdatePositions(mesh, three);
    (void)mesh.SetPosition(5, {4.0, 5.0, 6.0});
    REQUIRE(shown.SetPositions(mesh));
    read = shown.Read(first, positions, moved);
    REQUIRE(read);
    REQUIRE(moved.Size() == 2u);
    CHECK(moved[0] == 3u && moved[1] == 5u && positions[3] == mesh.Position(3) &&
          positions[5] == mesh.Position(5));
    const uint64 second = read.Value();
    CHECK(second > first);

    // 메시가 바뀌면 다시 그릴 때까지 없고, 그 뒤에는 모두 다시 읽는다.
    shown.Reset();
    CHECK(shown.Read(second, positions, moved).Error() == ErrorCode::NotReady);
    REQUIRE(shown.SetPositions(mesh));
    REQUIRE(shown.Read(second, positions, moved));
    CHECK(moved.Size() == mesh.VertexCount());
}

// 그리기를 건너뛴 프레임의 것도 거둘 때까지 모인다.
TEST(ShownVertices_KeepsChangesUntilDrawn) {
    SystemAllocator allocator;
    editor::ShownVertices shown(allocator);
    const uint32 first[] = {1, 2};
    const uint32 second[] = {2, 7};
    REQUIRE(shown.AddWeights(first));
    REQUIRE(shown.AddWeights(second));
    REQUIRE(shown.AddColors(second));
    CHECK(shown.Weights().Size() == 4u && shown.Weights()[3] == 7u && shown.Colors().Size() == 2u);
    shown.ClearChanges();
    CHECK(shown.Weights().IsEmpty() && shown.Colors().IsEmpty());
    REQUIRE(shown.AddWeights(first));
    shown.Reset();
    CHECK(shown.Weights().IsEmpty());
}

} // namespace shown_vertices_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
