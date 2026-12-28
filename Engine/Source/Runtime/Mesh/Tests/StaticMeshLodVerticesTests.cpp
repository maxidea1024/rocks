// 정적 메시 LOD의 정점 읽기 시험이다: 배치마다 쓴 값이 그대로 나오는지와 열기의 오류.
#include "StaticMeshLodTestSupport.h"

#include <Core/Math/Shapes.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Mesh/StaticMesh/StaticMeshRenderData.h>
#include <TestSupport/Test.h>

namespace static_mesh_lod_vertices_tests_file {

using namespace static_mesh_lod_test_support;

namespace {

constexpr uint32 VertexTotal = 5;
constexpr uint32 Indices[] = {0, 1, 2, 4, 3, 1};
constexpr float ByteTolerance = 0.005f;
constexpr float ShortTolerance = 0.00005f;

// 정점마다 다른 값을 가진 LOD 하나다.
struct LodScene {
    explicit LodScene(const LodLayout& layout) noexcept : data(allocator), bytes(allocator) {
        for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
            const auto step = static_cast<float>(vertex);
            LodVertex& value = vertices[vertex];
            value.position = Vec3(step, -2.0f * step, 0.5f * step + 1.0f);
            value.tangent = Vec3(0.6f, vertex % 2 == 0 ? 0.8f : -0.8f, 0.0f);
            value.normal = vertex % 2 == 0 ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(0.0f, 0.0f, -1.0f);
            value.binormalSign = vertex % 3 == 0 ? -1.0f : 1.0f;
            value.color = Color(static_cast<uint8>(10 + vertex), static_cast<uint8>(20 + vertex),
                                static_cast<uint8>(30 + vertex), static_cast<uint8>(40 + vertex));
            for (uint32 channel = 0; channel < MaxTestTexCoords; ++channel) {
                // half로도 정확한 값이다.
                value.uvs[channel] = Vec2(step + 0.25f * static_cast<float>(channel),
                                          -step - 0.5f * static_cast<float>(channel));
            }
        }

        auto lod = data.lods.TryEmplaceBack(allocator);
        MeshRenderSection section;
        section.triangleCount = 2;
        section.maxVertex = VertexTotal - 1;
        ready = lod &&
                WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices),
                         Span<const uint32>(Indices), layout) &&
                lod.Value()->sections.TryPushBack(section);
        data.box = Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(10.0, 10.0, 10.0));
        data.sphereRadius = 20.0;
    }

    SystemAllocator allocator;
    StaticMeshRenderData data;
    Array<uint8> bytes;
    LodVertex vertices[VertexTotal];
    bool ready = false;
};

bool Near(const Vec3& value, const Vec3& expected, float tolerance) noexcept {
    return (value - expected).Length() <= tolerance;
}

void CheckLayout(const LodLayout& layout) noexcept {
    LodScene scene(layout);
    REQUIRE(scene.ready);
    auto opened = StaticMeshLodVertices::Open(scene.data, 0, scene.bytes.View());
    REQUIRE(opened);
    const StaticMeshLodVertices& lod = opened.Value();
    CHECK(lod.VertexCount() == VertexTotal && lod.IndexCount() == 6);
    CHECK(lod.TexCoordChannels() == layout.texCoordChannels);
    CHECK(lod.HasColors() == layout.colors && lod.Sections().Size() == 1);
    const float tolerance = layout.wideTangents ? ShortTolerance : ByteTolerance;
    for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
        const LodVertex& expected = scene.vertices[vertex];
        CHECK(lod.Position(vertex) == expected.position);
        CHECK(Near(lod.Tangent(vertex), expected.tangent, tolerance));
        CHECK(Near(lod.Normal(vertex), expected.normal, tolerance));
        CHECK(lod.BinormalSign(vertex) == expected.binormalSign);
        CHECK(lod.VertexColor(vertex) ==
              (layout.colors ? expected.color : Color(255, 255, 255, 255)));
        for (uint32 channel = 0; channel < layout.texCoordChannels; ++channel) {
            CHECK(lod.TexCoord(channel, vertex) == expected.uvs[channel]);
        }
    }

    for (usize position = 0; position < lod.IndexCount(); ++position) {
        CHECK(lod.Index(position) == Indices[position]);
    }
}

} // namespace

TEST(StaticMeshLodVertices_DecodeEveryLayout) {
    for (uint32 channels = 0; channels <= MaxTestTexCoords; ++channels) {
        LodLayout layout;
        layout.texCoordChannels = channels;
        CheckLayout(layout);
        layout.fullTexCoords = true;
        CheckLayout(layout);
    }

    LodLayout layout;
    layout.colors = true;
    CheckLayout(layout);
    layout.blueFirst = false;
    layout.wideTangents = true;
    layout.wideIndices = true;
    CheckLayout(layout);
}

TEST(StaticMeshLodVertices_OpenReportsWhatIsMissing) {
    SystemAllocator allocator;
    // 렌더 데이터가 없는 에디터 패키지다.
    const StaticMeshRenderData editorOnly(allocator);
    CHECK(StaticMeshLodVertices::Open(editorOnly, 0, {}).Error() == ErrorCode::Unsupported);

    LodScene scene(LodLayout{});
    REQUIRE(scene.ready);
    CHECK(StaticMeshLodVertices::Open(scene.data, 1, scene.bytes.View()).Error() ==
          ErrorCode::NotFound);
    // byte가 모자라거나 index가 범위를 벗어난 데이터다.
    CHECK(StaticMeshLodVertices::Open(scene.data, 0, scene.bytes.View().Left(16)).Error() ==
          ErrorCode::CorruptData);
    scene.bytes[scene.data.lods[0].indices.offset] = VertexTotal;
    CHECK(StaticMeshLodVertices::Open(scene.data, 0, scene.bytes.View()).Error() ==
          ErrorCode::CorruptData);
    // 정점 없이 쿠킹한 LOD다.
    StaticMeshRenderLod stripped(allocator);
    REQUIRE(scene.data.lods.TryPushBack(Move(stripped)));
    CHECK(StaticMeshLodVertices::Open(scene.data, 1, {}).Error() == ErrorCode::Unsupported);
}

// 메시 LOD 스트리밍 전에는 모든 LOD가 inline이다(정점 없이 쿠킹한 LOD도 센다 — Plume 9.20.4절).
TEST(StaticMeshLodVertices_InlinedLodCount) {
    SystemAllocator allocator;
    const StaticMeshRenderData editorOnly(allocator);
    CHECK(StaticMeshInlinedLodCount(editorOnly) == 0);
    LodScene scene(LodLayout{});
    REQUIRE(scene.ready);
    CHECK(StaticMeshInlinedLodCount(scene.data) == 1);
    StaticMeshRenderLod stripped(allocator);
    REQUIRE(scene.data.lods.TryPushBack(Move(stripped)));
    CHECK(StaticMeshInlinedLodCount(scene.data) == 2);
}

} // namespace static_mesh_lod_vertices_tests_file
