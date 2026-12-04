#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/MaterialVertexLayout.h>
#include <Renderer/RenderMeshTable.h>
#include <TestSupport/Test.h>

// 머티리얼 pass 정점 배치 시험이다(Docs/Design/Renderer 21.5절 location 표, 23.5절 개정 33): 메시
// stream이 있으면 그것, 셰이더가 더 읽는 UV는 마지막 UV stream 되풀이, 없는 색·UV는 공용 기본
// stream(정점 수 필요), 위치·tangent·법선 없음과 표 밖 location은 그리지 않는다.
using namespace rocks;
using namespace rocks::render;

namespace material_vertex_layout_tests_file {

// location마다 따로인 stream desc를 가진 메시다(버퍼 slot = location + 1).
struct Mesh {
    explicit Mesh(Allocator& allocator, std::initializer_list<uint32> locations,
                  uint32 vertexCount = 24) noexcept
        : mesh(allocator) {
        for (const uint32 location : locations) {
            RenderVertexStreamDesc stream;
            stream.buffer = RenderBufferRef{SlotHandle{location + 1, 1}};
            stream.location = location;
            stream.stride = location == 0 ? 12u : 4u;
            stream.format =
                location == 0 ? graphics::VertexFormat::Float3 : graphics::VertexFormat::Byte4Snorm;
            ready = ready && mesh.streams.TryPushBack(stream).IsOk();
        }

        mesh.vertexCount = vertexCount;
    }

    RenderMesh mesh;
    bool ready = true;
};

constexpr uint32 Bits(std::initializer_list<uint32> locations) noexcept {
    uint32 mask = 0;
    for (const uint32 location : locations) {
        mask |= 1u << location;
    }

    return mask;
}

const graphics::VertexAttribute* AttributeAt(const MaterialVertexLayout& layout,
                                             uint32 location) noexcept {
    for (uint32 index = 0; index < layout.attributeCount; ++index) {
        if (layout.attributes[index].location == location) {
            return &layout.attributes[index];
        }
    }

    return nullptr;
}

// 메시가 셰이더가 읽는 location을 모두 가지면 location마다 그 stream이다.
TEST(MaterialVertexLayout_UsesMeshStreams) {
    SystemAllocator allocator;
    Mesh full(allocator, {0, 1, 2, 3, MaterialColorLocation});
    REQUIRE(full.ready);
    MaterialVertexLayout layout;
    REQUIRE(BuildMaterialVertexLayout(full.mesh, Bits({0, 1, 2, 3, 7}), layout) ==
            MaterialLayoutResult::Ready);
    CHECK(layout.attributeCount == 5 && layout.streamCount == 5);
    for (uint32 index = 0; index < layout.streamCount; ++index) {
        CHECK(layout.sources[index] != DefaultStreamSource);
        CHECK(layout.attributes[index].offset == 0);
        CHECK(layout.streams[index].stride == full.mesh.streams[layout.sources[index]].stride);
    }
}

// 셰이더가 메시보다 많은 UV 쌍을 읽으면 마지막 UV stream을 되풀이한다(같은 장치 stream).
TEST(MaterialVertexLayout_RepeatsTheLastTexCoordStream) {
    SystemAllocator allocator;
    Mesh mesh(allocator, {0, 1, 2, 3, MaterialColorLocation});
    REQUIRE(mesh.ready);
    MaterialVertexLayout layout;
    REQUIRE(BuildMaterialVertexLayout(mesh.mesh, Bits({0, 1, 2, 3, 4, 5}), layout) ==
            MaterialLayoutResult::Ready);
    const graphics::VertexAttribute* first = AttributeAt(layout, 3);
    const graphics::VertexAttribute* second = AttributeAt(layout, 4);
    const graphics::VertexAttribute* third = AttributeAt(layout, 5);
    REQUIRE(first != nullptr && second != nullptr && third != nullptr);
    CHECK(first->stream == second->stream && second->stream == third->stream);
    CHECK(layout.streamCount == 4);
}

// 색·UV가 없으면 공용 기본 stream이다(흰색 UByte4Unorm offset 0, Float4 offset 4, stride 20).
TEST(MaterialVertexLayout_DefaultStreamFillsColorAndTexCoord) {
    SystemAllocator allocator;
    Mesh mesh(allocator, {0, 1, 2});
    REQUIRE(mesh.ready);
    MaterialVertexLayout layout;
    REQUIRE(BuildMaterialVertexLayout(mesh.mesh, Bits({0, 1, 2, 3, 7}), layout) ==
            MaterialLayoutResult::Ready);
    const graphics::VertexAttribute* uv = AttributeAt(layout, 3);
    const graphics::VertexAttribute* color = AttributeAt(layout, MaterialColorLocation);
    REQUIRE(uv != nullptr && color != nullptr);
    CHECK(uv->stream == color->stream);
    CHECK(layout.sources[uv->stream] == DefaultStreamSource &&
          layout.streams[uv->stream].stride == DefaultStreamStride);
    CHECK(uv->format == graphics::VertexFormat::Float4 &&
          uv->offset == DefaultStreamTexCoordOffset);
    CHECK(color->format == graphics::VertexFormat::UByte4Unorm &&
          color->offset == DefaultStreamColorOffset);
    CHECK(layout.streamCount == 4);
}

// 그릴 수 없는 메시·셰이더다: 정점 수 없는 기본 stream, tangent·법선 없음, 표 밖 location.
TEST(MaterialVertexLayout_RejectsUndrawableMeshes) {
    SystemAllocator allocator;
    Mesh noCount(allocator, {0, 1, 2}, 0);
    Mesh noTangent(allocator, {0, 2, 3});
    Mesh full(allocator, {0, 1, 2, 3});
    REQUIRE(noCount.ready && noTangent.ready && full.ready);
    MaterialVertexLayout layout;
    CHECK(BuildMaterialVertexLayout(noCount.mesh, Bits({0, 1, 2, 7}), layout) ==
          MaterialLayoutResult::MissingVertexCount);
    MaterialVertexLayout second;
    CHECK(BuildMaterialVertexLayout(noTangent.mesh, Bits({0, 1, 2, 3}), second) ==
          MaterialLayoutResult::MissingTangentBasis);
    MaterialVertexLayout third;
    CHECK(BuildMaterialVertexLayout(full.mesh, Bits({0, 1, 2, 8}), third) ==
          MaterialLayoutResult::Unsupported);
    // 정점 수가 없어도 기본 stream이 필요 없으면 그린다.
    MaterialVertexLayout fourth;
    CHECK(BuildMaterialVertexLayout(noCount.mesh, Bits({0, 1, 2}), fourth) ==
          MaterialLayoutResult::Ready);
    CHECK(MaterialLayoutResultName(MaterialLayoutResult::MissingTangentBasis)[0] != '\0');
}

} // namespace material_vertex_layout_tests_file
