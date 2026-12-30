#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Viewport/MeshDrawGeometry.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/IndexFormat.h>
#include <MeshTools/StaticMeshPacking.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// viewport가 쓰는 메시 풀기의 시험이다(Docs/Design/MeshEditor 16.6절 2): 쿠킹 형식으로 싼 값과 푼
// 값, index·접선·UV의 두 형식과 홀수 채널, 빈 섹션, 깨진 자료, 변 모으기.
namespace mesh_draw_geometry_tests_file {

using namespace rocks;
using editor::CollectMeshEdges;
using editor::DecodeMeshDrawGeometry;
using editor::MeshDrawGeometry;
using editor::MeshEdge;

namespace {

// 정점마다 다른 값을 갖는 메시다. 법선은 +Y, 접선은 +X이고 홀수 정점은 종법선이 뒤집혔다.
void FillMesh(StaticMeshBuildResult& built, uint32 vertices, uint32 channels) noexcept {
    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        const auto x = static_cast<float>(vertex);
        CHECK(built.positions.TryPushBack(Vec3(x, x * 2.0f, -x)));
        CHECK(built.normals.TryPushBack(Vec3(0.0f, 1.0f, 0.0f)));
        CHECK(built.tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)));
        CHECK(built.binormalSigns.TryPushBack(vertex % 2 == 0 ? 1.0f : -1.0f));
    }

    built.texCoordChannels = channels;
    for (uint32 channel = 0; channel < channels; ++channel) {
        for (uint32 vertex = 0; vertex < vertices; ++vertex) {
            CHECK(built.texCoords.TryPushBack(
                Vec2(static_cast<float>(channel) + 0.25f, static_cast<float>(vertex % 8) * 0.5f)));
        }
    }

    for (uint32 index = 0; index < vertices / 3 * 3; ++index) {
        CHECK(built.indices.TryPushBack(index));
    }
}

void AddSection(StaticMeshBuildResult& built, uint32 material, uint32 firstTriangle,
                uint32 triangles) noexcept {
    MeshBuildSection section;
    section.materialIndex = material;
    section.firstIndex = firstTriangle * 3;
    section.triangleCount = triangles;
    section.minVertex = triangles == 0 ? 0 : firstTriangle * 3;
    section.maxVertex = triangles == 0 ? 0 : (firstTriangle + triangles) * 3 - 1;
    CHECK(built.sections.TryPushBack(section));
}

struct PackedMesh {
    PackedMesh() noexcept : built(allocator), bytes(allocator), lod(allocator), shown(allocator) {
    }

    bool Pack(const MeshBuildSettings& settings = {}) noexcept {
        const bool packed =
            PackStaticMeshLod(built, settings, {}, MeshColorFormat::Bgra8Unorm, bytes, lod).IsOk();
        // 쿠킹이 덩어리를 둘 때 적는 크기다. 검증이 본다.
        lod.data.rawBytes = bytes.Size();
        return packed;
    }

    Result<void> Decode() noexcept {
        return DecodeMeshDrawGeometry(lod, 0, bytes.View(), shown);
    }

    // 푼 정점이 넣은 것과 같은지다. UV는 half로도 정확한 값이다.
    bool SameVertices(uint32 channels) const noexcept {
        const usize count = built.positions.Size();
        if (shown.positions.Size() != count || shown.normals.Size() != count ||
            shown.tangents.Size() != count || shown.binormals.Size() != count ||
            shown.uvChannels != channels) {
            return false;
        }

        for (usize vertex = 0; vertex < count; ++vertex) {
            // Cross(+Y, +X)는 -Z다.
            const Vec3 binormal(0.0f, 0.0f, vertex % 2 == 0 ? -1.0f : 1.0f);
            if (!(shown.positions[vertex] == built.positions[vertex]) ||
                !(shown.normals[vertex] == Vec3(0.0f, 1.0f, 0.0f)) ||
                !(shown.tangents[vertex] == Vec3(1.0f, 0.0f, 0.0f)) ||
                !(shown.binormals[vertex] == binormal)) {
                return false;
            }

            for (uint32 channel = 0; channel < channels; ++channel) {
                if (!(shown.Uvs(channel)[vertex] == built.texCoords[channel * count + vertex])) {
                    return false;
                }
            }
        }

        return true;
    }

    SystemAllocator allocator;
    StaticMeshBuildResult built;
    Array<uint8> bytes;
    StaticMeshRenderLod lod;
    MeshDrawGeometry shown;
};

} // namespace

// 싼 값이 두 가지 접선·UV 형식과 채널 수 0–4에서 그대로 돌아온다. 종법선은 셰이더처럼
// Cross(법선, 접선) × 부호다.
TEST(EditorMesh_DrawGeometryRoundTrip) {
    for (const bool precise : {false, true}) {
        for (uint32 channels = 0; channels <= 4; ++channels) {
            PackedMesh mesh;
            FillMesh(mesh.built, 9, channels);
            AddSection(mesh.built, 2, 0, 3);
            MeshBuildSettings settings;
            settings.useHighPrecisionTangentBasis = precise;
            settings.useFullPrecisionUVs = precise;
            REQUIRE(mesh.Pack(settings) && mesh.Decode());
            CHECK(mesh.SameVertices(channels));
            CHECK(mesh.shown.Uvs(channels).IsEmpty());
            REQUIRE(mesh.shown.triangles.Size() == 9u);
            for (uint32 index = 0; index < 9; ++index) {
                CHECK(mesh.shown.triangles[index] == index);
            }
        }
    }
}

// 정점이 많으면 index가 32비트이고, 그것도 풀린다.
TEST(EditorMesh_DrawGeometryWideIndices) {
    constexpr uint32 Vertices = 65538;
    PackedMesh mesh;
    FillMesh(mesh.built, Vertices, 1);
    AddSection(mesh.built, 0, 0, Vertices / 3);
    REQUIRE(mesh.Pack());
    CHECK(mesh.lod.indexFormat == graphics::IndexFormatNumber(graphics::IndexFormat::UInt32));
    REQUIRE(mesh.Decode());
    REQUIRE(mesh.shown.triangles.Size() == usize{Vertices});
    CHECK(mesh.shown.triangles[Vertices - 1] == Vertices - 1);
    CHECK(mesh.SameVertices(1));
}

// 섹션은 머티리얼과 삼각형 구간을 갖고, 빈 섹션은 빠진다.
TEST(EditorMesh_DrawGeometrySections) {
    PackedMesh mesh;
    FillMesh(mesh.built, 12, 1);
    AddSection(mesh.built, 3, 0, 1);
    AddSection(mesh.built, 1, 1, 0);
    AddSection(mesh.built, 5, 1, 3);
    REQUIRE(mesh.Pack() && mesh.Decode());
    REQUIRE(mesh.shown.sections.Size() == 2u);
    CHECK(mesh.shown.sections[0].material == 3u && mesh.shown.sections[0].firstTriangle == 0u &&
          mesh.shown.sections[0].triangleCount == 1u);
    CHECK(mesh.shown.sections[1].material == 5u && mesh.shown.sections[1].firstTriangle == 1u &&
          mesh.shown.sections[1].triangleCount == 3u);
    CHECK(mesh.shown.triangles.Size() == 12u);
}

// 정점 밖의 index와 index 밖의 섹션은 CorruptData이고 앞에 푼 것도 남지 않는다.
TEST(EditorMesh_DrawGeometryRejectsDamage) {
    PackedMesh mesh;
    FillMesh(mesh.built, 6, 1);
    AddSection(mesh.built, 0, 0, 2);
    REQUIRE(mesh.Pack() && mesh.Decode());
    CHECK(!mesh.shown.positions.IsEmpty());

    mesh.bytes[mesh.lod.indices.offset] = 200;
    const auto outside = mesh.Decode();
    CHECK(!outside && outside.Error() == ErrorCode::CorruptData);
    CHECK(mesh.shown.positions.IsEmpty() && mesh.shown.triangles.IsEmpty() &&
          mesh.shown.uvChannels == 0u);

    mesh.bytes[mesh.lod.indices.offset] = 0;
    REQUIRE(mesh.Decode());
    mesh.lod.sections[0].triangleCount = 3;
    const auto beyond = mesh.Decode();
    CHECK(!beyond && beyond.Error() == ErrorCode::CorruptData);
    CHECK(mesh.shown.sections.IsEmpty());
}

// 할당이 몇 번째에 실패해도 OutOfMemory이고 out은 빈다.
TEST(EditorMesh_DrawGeometryOutOfMemory) {
    PackedMesh mesh;
    FillMesh(mesh.built, 6, 3);
    AddSection(mesh.built, 0, 0, 2);
    REQUIRE(mesh.Pack());
    bool completed = false;
    for (uint64 attempt = 1; attempt < 64 && !completed; ++attempt) {
        test::NFailAllocator failing(mesh.allocator);
        failing.FailOnAttempt(attempt);
        MeshDrawGeometry shown(failing);
        const auto read = DecodeMeshDrawGeometry(mesh.lod, 0, mesh.bytes.View(), shown);
        completed = read.IsOk();
        CHECK(completed || (read.Error() == ErrorCode::OutOfMemory && shown.positions.IsEmpty() &&
                            shown.uvs.IsEmpty() && shown.triangles.IsEmpty()));
    }

    CHECK(completed);
}

// 두 삼각형이 함께 쓰는 변은 하나이고, 같은 정점을 두 번 쓴 삼각형은 변이 하나다. 번호 차례다.
TEST(EditorMesh_CollectEdges) {
    SystemAllocator allocator;
    Array<MeshEdge> edges(allocator);
    const uint32 quad[] = {2, 1, 0, 2, 3, 1, 5, 4, 5};
    REQUIRE(CollectMeshEdges(quad, edges));
    const MeshEdge expected[] = {{0, 1}, {0, 2}, {1, 2}, {1, 3}, {2, 3}, {4, 5}};
    REQUIRE(edges.Size() == 6u);
    for (usize index = 0; index < 6; ++index) {
        CHECK(edges[index] == expected[index]);
    }

    REQUIRE(CollectMeshEdges({}, edges));
    CHECK(edges.IsEmpty());
}

} // namespace mesh_draw_geometry_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
