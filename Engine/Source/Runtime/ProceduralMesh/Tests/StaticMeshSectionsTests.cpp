// 정적 메시의 구간을 절차 메시 구간으로 바꾸는 시험이다(Docs/Design/DynamicMesh 4.5절).
#include <Core/Math/Shapes.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Mesh/StaticMesh/StaticMeshRenderData.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <Platform/PlatformMath.h>
#include <ProceduralMesh/StaticMeshSections.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace static_mesh_sections_tests_file {

using namespace static_mesh_lod_test_support;

namespace {

constexpr uint32 VertexTotal = 7;

// 구간 0은 정점 0–3, 구간 1은 정점 3–6을 쓴다. 정점 5는 아무 삼각형도 쓰지 않는다.
constexpr uint32 Indices[] = {2, 0, 1, 2, 1, 3, 6, 3, 4};

struct SectionScene {
    SectionScene() noexcept : data(allocator), bytes(allocator) {
        for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
            const auto step = static_cast<float>(vertex);
            vertices[vertex].position = Vec3(step, step * step, -step);
            vertices[vertex].binormalSign = vertex % 2 == 0 ? 1.0f : -1.0f;
            vertices[vertex].color = Color(static_cast<uint8>(vertex), 0, 0, 255);
            for (uint32 channel = 0; channel < MaxTestTexCoords; ++channel) {
                vertices[vertex].uvs[channel] = Vec2(step, static_cast<float>(channel));
            }
        }

        data.box = Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(50.0, 50.0, 50.0));
        data.sphereRadius = 100.0;
        ready = Write();
    }

    bool Write() noexcept {
        LodLayout layout;
        layout.texCoordChannels = 5;
        layout.colors = true;
        data.lods.Clear();
        auto lod = data.lods.TryEmplaceBack(allocator);
        MeshRenderSection first;
        first.triangleCount = 2;
        first.maxVertex = 3;
        MeshRenderSection second;
        second.firstIndex = 6;
        second.triangleCount = 1;
        second.minVertex = 3;
        second.maxVertex = 6;
        second.disabled = true;
        return lod &&
               WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices),
                        Span<const uint32>(Indices), layout) &&
               lod.Value()->sections.TryPushBack(first) &&
               lod.Value()->sections.TryPushBack(second);
    }

    SystemAllocator allocator;
    StaticMeshRenderData data;
    Array<uint8> bytes;
    LodVertex vertices[VertexTotal];
    bool ready = false;
};

} // namespace

// 쓰는 정점만 처음 나온 차례로 담고 값을 옮긴다.
TEST(StaticMeshSections_KeepOnlyTheUsedVertices) {
    SectionScene scene;
    REQUIRE(scene.ready);
    auto lod = StaticMeshLodVertices::Open(scene.data, 0, scene.bytes.View());
    REQUIRE(lod);
    ProceduralMeshSection section(scene.allocator);
    section.collisionEnabled = true;
    REQUIRE(SectionFromStaticMesh(lod.Value(), 0, section));
    REQUIRE(section.vertices.Size() == 4 && section.indices.Size() == 6);
    const uint32 expectedIndices[] = {0, 1, 2, 0, 2, 3};
    const uint32 sources[] = {2, 0, 1, 3};
    for (usize index = 0; index < section.indices.Size(); ++index) {
        CHECK(section.indices[index] == expectedIndices[index]);
    }
    for (usize index = 0; index < section.vertices.Size(); ++index) {
        const ProceduralMeshVertex& vertex = section.vertices[index];
        const LodVertex& source = scene.vertices[sources[index]];
        CHECK(vertex.position == source.position);
        CHECK(vertex.normal == Vec3(0.0f, 0.0f, 1.0f));
        CHECK(vertex.tangent.direction == Vec3(1.0f, 0.0f, 0.0f));
        CHECK(vertex.tangent.flipBitangent == (source.binormalSign < 0.0f));
        CHECK(vertex.color == source.color);
        CHECK(vertex.uv0 == source.uvs[0] && vertex.uv1 == source.uvs[1]);
        CHECK(vertex.uv2 == source.uvs[2] && vertex.uv3 == source.uvs[3]);
    }
    CHECK(section.visible && !section.collisionEnabled);

    // 앞 내용을 지우고, 그리지 않는 구간은 숨긴다.
    REQUIRE(SectionFromStaticMesh(lod.Value(), 1, section));
    REQUIRE(section.vertices.Size() == 3 && section.indices.Size() == 3);
    CHECK(section.vertices[0].position == scene.vertices[6].position);
    CHECK(section.vertices[2].position == scene.vertices[4].position);
    CHECK(!section.visible);
}

TEST(StaticMeshSections_ReportErrorsWithAnEmptySection) {
    SectionScene scene;
    REQUIRE(scene.ready);
    ProceduralMeshSection section(scene.allocator);
    {
        auto lod = StaticMeshLodVertices::Open(scene.data, 0, scene.bytes.View());
        REQUIRE(lod && SectionFromStaticMesh(lod.Value(), 0, section));
        CHECK(SectionFromStaticMesh(lod.Value(), 2, section).Error() == ErrorCode::NotFound);
        CHECK(section.vertices.IsEmpty() && section.indices.IsEmpty());
    }

    // 구간의 정점 범위 밖을 가리키는 번호다.
    scene.data.lods[0].sections[0].maxVertex = 2;
    {
        auto lod = StaticMeshLodVertices::Open(scene.data, 0, scene.bytes.View());
        REQUIRE(lod);
        CHECK(SectionFromStaticMesh(lod.Value(), 0, section).Error() == ErrorCode::CorruptData);
        CHECK(section.vertices.IsEmpty() && section.indices.IsEmpty());
    }

    scene.vertices[1].position.y = platform::PlatformMath::QuietNaN<float>();
    REQUIRE(scene.Write());
    auto lod = StaticMeshLodVertices::Open(scene.data, 0, scene.bytes.View());
    REQUIRE(lod);
    CHECK(SectionFromStaticMesh(lod.Value(), 0, section).Error() == ErrorCode::CorruptData);
    CHECK(section.vertices.IsEmpty() && section.indices.IsEmpty());
    REQUIRE(SectionFromStaticMesh(lod.Value(), 1, section));
}

TEST(StaticMeshSections_ReportAllocationFailures) {
    SectionScene scene;
    REQUIRE(scene.ready);
    auto lod = StaticMeshLodVertices::Open(scene.data, 0, scene.bytes.View());
    REQUIRE(lod);
    constexpr uint64 AttemptLimit = 100;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= AttemptLimit; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        failing.FailOnAttempt(attempt);
        ProceduralMeshSection section(failing);
        auto made = SectionFromStaticMesh(lod.Value(), 0, section);
        if (made) {
            break;
        }

        ++failures;
        CHECK(made.Error() == ErrorCode::OutOfMemory);
        CHECK(section.vertices.IsEmpty() && section.indices.IsEmpty());
    }

    CHECK(failures > 0 && failures < AttemptLimit);
}

} // namespace static_mesh_sections_tests_file
