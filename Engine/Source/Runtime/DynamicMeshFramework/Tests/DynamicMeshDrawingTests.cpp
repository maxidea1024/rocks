// 편집 메시를 그리는 장면 메시를 고치고 다시 만드는 시험이다(Docs/Design/DynamicMesh 6.4절).
#include "../Private/DynamicMeshDrawing.h"
#include "MeshConversionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <DynamicMesh/MeshNormals.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;

namespace dynamic_mesh_drawing_tests_file {

using namespace rocks::mesh_conversion_test;
using detail::DynamicMeshDrawChange;
using detail::DynamicMeshDrawing;
using detail::DynamicMeshDrawOptions;

// 새로 만든 장면 메시와 byte까지 같은지다.
bool DrawsLikeNew(const DynamicMeshDrawing& drawing, const DynamicMesh& mesh,
                  const DynamicMeshDrawOptions& options) noexcept {
    DynamicMeshDrawing fresh(mesh.GetAllocator());
    CHECK(fresh.Refresh(mesh, options));
    if (!drawing.Mesh() || !fresh.Mesh()) {
        return !drawing.Mesh() && !fresh.Mesh();
    }

    const Span<const uint8> left = drawing.Mesh()->BufferBytes();
    const Span<const uint8> right = fresh.Mesh()->BufferBytes();
    return drawing.Sections().Size() == fresh.Sections().Size() && left.Size() == right.Size() &&
           platform::MemoryEquals(left.Data(), right.Data(), left.Size());
}

DynamicMeshDrawChange RefreshOf(DynamicMeshDrawing& drawing, const DynamicMesh& mesh,
                                const DynamicMeshDrawOptions& options) noexcept {
    auto refreshed = drawing.Refresh(mesh, options);
    CHECK(refreshed);
    return refreshed ? refreshed.Value() : DynamicMeshDrawChange::MeshReplaced;
}

void FillLayers(DynamicMesh& mesh) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    CHECK(ComputeVertexNormals(mesh) && attributes.SetUvLayerCount(3));
    CHECK(attributes.EnableColors() && attributes.EnableMaterialIds());
    CHECK(attributes.Colors()->CreatePerVertex() && attributes.UvLayer(0)->CreatePerVertex());
    for (const uint32 element : attributes.UvLayer(0)->Elements()) {
        const Vec3d at = mesh.Position(attributes.UvLayer(0)->ElementVertex(element));
        (void)attributes.UvLayer(0)->SetValue(
            element, Vec2(static_cast<float>(at.x), static_cast<float>(at.y)));
    }
}

TEST(DynamicMeshDrawing_ReplacesOnlyWhenTrianglesChange) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 3, 2);
    FillLayers(mesh);
    DynamicMeshDrawOptions options;
    DynamicMeshDrawing drawing(allocator);
    CHECK(RefreshOf(drawing, mesh, options) == DynamicMeshDrawChange::MeshReplaced);
    REQUIRE(drawing.Mesh() && drawing.Mesh()->VertexCount() == 36);
    CHECK(drawing.Mesh()->SectionCount() == 1 && drawing.Mesh()->UvCount() == 3);
    const auto keeps = [&]() noexcept {
        const SceneMesh* const before = drawing.Mesh().Get();
        const uint64 revision = before->VertexRevision();
        return RefreshOf(drawing, mesh, options) == DynamicMeshDrawChange::VerticesUpdated &&
               drawing.Mesh().Get() == before && before->VertexRevision() > revision &&
               DrawsLikeNew(drawing, mesh, options);
    };
    const auto replaces = [&]() noexcept {
        const SharedPtr<SceneMesh> before = drawing.Mesh();
        return RefreshOf(drawing, mesh, options) == DynamicMeshDrawChange::MeshReplaced &&
               drawing.Mesh().Get() != before.Get() && DrawsLikeNew(drawing, mesh, options);
    };
    REQUIRE(mesh.SetPosition(5, Vec3d(1, 1, 2)) == MeshEditStatus::Ok &&
            ComputeVertexNormals(mesh));
    CHECK(keeps() && drawing.Mesh()->Bounds().box.max.z == 2.0);
    MeshEdgeFlip flip;
    REQUIRE(mesh.FlipEdge(mesh.FindEdge(1, 4), flip) == MeshEditStatus::Ok);
    CHECK(keeps());
    options.colorMode = DynamicMeshColorMode::Constant;
    options.constantColor = Color(10, 20, 30);
    options.flatShading = true;
    CHECK(keeps());

    REQUIRE(mesh.Attributes().MaterialIds()->Set(3, 2) == MeshEditStatus::Ok);
    CHECK(replaces() && drawing.Mesh()->SectionCount() == 2);
    MeshTrianglePoke poke;
    REQUIRE(mesh.PokeTriangle(4, Vec3d(0.2, 0.3, 0.5), poke) == MeshEditStatus::Ok);
    CHECK(replaces());
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    CHECK(replaces());
    REQUIRE(mesh.Attributes().SetUvLayerCount(1));
    CHECK(replaces() && drawing.Mesh()->UvCount() == 1);

    // 삼각형이 없으면 그릴 것도 없다. 다시 생기면 다시 그린다.
    DynamicMesh empty(allocator);
    CHECK(RefreshOf(drawing, empty, options) == DynamicMeshDrawChange::MeshReplaced);
    CHECK(!drawing.Mesh() && drawing.Sections().IsEmpty());
    CHECK(RefreshOf(drawing, mesh, options) == DynamicMeshDrawChange::MeshReplaced);
    CHECK(drawing.Mesh() && DrawsLikeNew(drawing, mesh, options));
}

// 어떤 차례로 고쳐도 새로 만든 것과 같다. 한 번에 고치는 삼각형의 수(4096)를 넘는 메시다.
TEST(DynamicMeshDrawing_RandomEditsMatchANewMesh) {
    SystemAllocator allocator;
    RandomStream random(31);
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 60, 45);
    FillLayers(mesh);
    DynamicMeshDrawOptions options;
    options.tangents = DynamicMeshTangentMode::Computed;
    options.isSecondary = Delegate<bool(const DynamicMesh&, uint32)>::CreateLambda(
        [](const DynamicMesh& from, uint32 triangle) noexcept {
            return from.TriangleVertices(triangle)[0] % 5 == 0;
        });
    DynamicMeshDrawing drawing(allocator);
    REQUIRE(drawing.Refresh(mesh, options));
    REQUIRE(mesh.TriangleCount() > 4096);
    uint32 updated = 0;
    uint32 replaced = 0;
    for (uint32 round = 0; round < 60; ++round) {
        const uint32 triangle = random.NextUInt32Below(mesh.TriangleIdLimit());
        const uint32 vertex = random.NextUInt32Below(mesh.VertexIdLimit());
        const uint32 edge = random.NextUInt32Below(mesh.EdgeIdLimit());
        MeshEdgeFlip flip;
        MeshEdgeSplit split;
        switch (random.NextUInt32Below(6)) {
        case 0:
            (void)mesh.FlipEdge(edge, flip);
            break;
        case 1:
            (void)mesh.SplitEdge(edge, 0.4, split);
            break;
        case 2:
            (void)mesh.RemoveTriangle(triangle);
            break;
        case 3:
            (void)mesh.Attributes().UvLayer(0)->UnsetTriangle(triangle);
            break;
        default:
            (void)mesh.SetPosition(vertex, Vec3d(random.NextDouble01(), random.NextDouble01(), 3));
            break;
        }

        const bool kept =
            RefreshOf(drawing, mesh, options) == DynamicMeshDrawChange::VerticesUpdated;
        updated += kept ? 1 : 0;
        replaced += kept ? 0 : 1;
        REQUIRE(DrawsLikeNew(drawing, mesh, options));
    }

    CHECK(updated > 10 && replaced > 10);
}

TEST(DynamicMeshDrawing_IndicesFollowTheVertices) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().EnableMaterialIds());
    REQUIRE(mesh.Attributes().MaterialIds()->Set(1, 3) == MeshEditStatus::Ok);
    DynamicMeshDrawOptions options;
    DynamicMeshDrawing drawing(allocator);
    REQUIRE(drawing.Refresh(mesh, options) && drawing.Mesh());
    const SceneMesh& scene = *drawing.Mesh();
    CHECK(scene.VertexCount() == 6 && scene.SectionCount() == 2);
    render::RenderVertexStreamDesc streams[SceneMesh::MaxStreams];
    const render::RenderMeshDesc desc = scene.MakeRenderDesc({}, streams);
    REQUIRE(desc.sections.Size() == 2);
    CHECK(desc.sections[1].firstIndex == 3 && desc.sections[1].indexCount == 3);
    const uint32 expected[] = {0, 1, 2, 3, 4, 5};
    const Span<const uint8> bytes = scene.BufferBytes();
    REQUIRE(bytes.Size() >= sizeof(expected));
    // index는 버퍼의 끝에 있다.
    CHECK(platform::MemoryEquals(bytes.Data() + bytes.Size() - sizeof(expected), expected,
                                 sizeof(expected)));
    CHECK(drawing.Sections()[1].material == 3 && drawing.Sections()[1].triangleCount == 1);
}

TEST(DynamicMeshDrawing_FailuresDrawNothing) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    FillLayers(mesh);
    DynamicMeshDrawOptions options;
    DynamicMeshDrawing drawing(allocator);
    REQUIRE(drawing.Refresh(mesh, options));
    // 실수 64 bit 위치는 있지만 그릴 32 bit로는 담지 못한다. 정점만 바뀌는 길과 새로 만드는 길이다.
    REQUIRE(mesh.SetPosition(8, Vec3d(1.0e300, 0, 0)) == MeshEditStatus::Ok);
    for (uint32 attempt = 0; attempt < 2; ++attempt) {
        CHECK(drawing.Refresh(mesh, options).Error() == ErrorCode::Overflow);
        CHECK(!drawing.Mesh() && drawing.Sections().IsEmpty());
    }

    REQUIRE(mesh.SetPosition(8, Vec3d(2, 2, 0)) == MeshEditStatus::Ok);
    CHECK(RefreshOf(drawing, mesh, options) == DynamicMeshDrawChange::MeshReplaced);
    CHECK(DrawsLikeNew(drawing, mesh, options));
    drawing.Release();
    CHECK(!drawing.Mesh() && drawing.Sections().IsEmpty());
}

// 정점은 4096 삼각형씩 고친다. 뒤쪽 묶음에서 실패해도 반만 바뀐 메시를 남기지 않는다.
TEST(DynamicMeshDrawing_LateFailuresLeaveNothingHalfDone) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 60, 45);
    DynamicMeshDrawOptions options;
    DynamicMeshDrawing drawing(allocator);
    REQUIRE(drawing.Refresh(mesh, options) && mesh.TriangleCount() > 4096);
    const uint32 last = mesh.TriangleVertices(mesh.TriangleIdLimit() - 1)[2];
    const Vec3d place = mesh.Position(last);
    REQUIRE(mesh.SetPosition(last, Vec3d(1.0e300, 0, 0)) == MeshEditStatus::Ok);
    CHECK(drawing.TryUpdate(mesh, options).Error() == ErrorCode::Overflow);
    CHECK(!drawing.Mesh() && drawing.Sections().IsEmpty());
    REQUIRE(mesh.SetPosition(last, place) == MeshEditStatus::Ok);
    CHECK(RefreshOf(drawing, mesh, options) == DynamicMeshDrawChange::MeshReplaced);
    CHECK(DrawsLikeNew(drawing, mesh, options));
}

// TryUpdate는 정점만 바꾼다. 삼각형이 달라졌으면 앞 메시를 그대로 두고 거짓이다.
TEST(DynamicMeshDrawing_TryUpdateNeverReplaces) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    DynamicMeshDrawOptions options;
    DynamicMeshDrawing drawing(allocator);
    const auto update = [&]() noexcept {
        auto updated = drawing.TryUpdate(mesh, options);
        CHECK(updated);
        return updated && updated.Value();
    };
    CHECK(!update() && !drawing.Mesh());
    REQUIRE(drawing.Refresh(mesh, options));
    const SharedPtr<SceneMesh> first = drawing.Mesh();
    REQUIRE(mesh.SetPosition(4, Vec3d(1, 1, 3)) == MeshEditStatus::Ok);
    CHECK(update() && drawing.Mesh() == first && DrawsLikeNew(drawing, mesh, options));

    const uint64 revision = first->VertexRevision();
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    CHECK(!update() && drawing.Mesh() == first && first->VertexRevision() == revision);
    CHECK(first->VertexCount() == 24 && drawing.Sections()[0].triangleCount == 8);
}

TEST(DynamicMeshDrawing_OutOfMemoryDrawsNothing) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 3, 3);
    FillLayers(mesh);
    REQUIRE(mesh.Attributes().MaterialIds()->Set(3, 2) == MeshEditStatus::Ok);
    DynamicMeshDrawOptions options;
    options.tangents = DynamicMeshTangentMode::Computed;
    for (const bool updates : {false, true}) {
        bool finished = false;
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt <= 100 && !finished; ++attempt) {
            DynamicMeshDrawing drawing(allocator);
            REQUIRE(!updates || drawing.Refresh(mesh, options));
            allocator.FailOnAttempt(attempt);
            auto refreshed = drawing.Refresh(mesh, options);
            allocator.DisableFailure();
            finished = refreshed.IsOk();
            failures += finished ? 0 : 1;
            CHECK(finished || refreshed.Error() == ErrorCode::OutOfMemory);
            CHECK(static_cast<bool>(drawing.Mesh()) == finished);
            // 다음에는 다시 그린다.
            CHECK(RefreshOf(drawing, mesh, options) == (finished
                                                            ? DynamicMeshDrawChange::VerticesUpdated
                                                            : DynamicMeshDrawChange::MeshReplaced));
            CHECK(DrawsLikeNew(drawing, mesh, options));
        }

        CHECK(finished && failures > 8);
    }
}

} // namespace dynamic_mesh_drawing_tests_file
