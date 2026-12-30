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

// 라이트맵 UV location은 그 채널이 든 UV 쌍의 stream을 한 번 더 읽는다(장치 stream은 늘지 않는다).
TEST(MaterialVertexLayout_LightmapTexCoordReadsItsPair) {
    SystemAllocator allocator;
    Mesh mesh(allocator, {0, 1, 2, 3, 4, MaterialColorLocation});
    REQUIRE(mesh.ready);
    const uint32 mask = Bits({0, 1, 2, 3, 4, MaterialLightmapTexCoordLocation});
    for (uint32 pair = 0; pair < 2; ++pair) {
        MaterialVertexLayout layout;
        REQUIRE(BuildMaterialVertexLayout(mesh.mesh, mask, layout, pair) ==
                MaterialLayoutResult::Ready);
        const graphics::VertexAttribute* source =
            AttributeAt(layout, MaterialFirstTexCoordLocation + pair);
        const graphics::VertexAttribute* lightmap =
            AttributeAt(layout, MaterialLightmapTexCoordLocation);
        REQUIRE(source != nullptr && lightmap != nullptr);
        CHECK(lightmap->stream == source->stream);
        CHECK(lightmap->offset == source->offset && lightmap->format == source->format);
        CHECK(layout.streamCount == 5);
    }
}

// 머티리얼이 UV를 읽지 않아도 라이트맵 UV stream은 묶인다.
TEST(MaterialVertexLayout_LightmapTexCoordAlone) {
    SystemAllocator allocator;
    Mesh mesh(allocator, {0, 1, 2, 3, 4});
    REQUIRE(mesh.ready);
    MaterialVertexLayout layout;
    REQUIRE(BuildMaterialVertexLayout(mesh.mesh, Bits({0, 1, 2, MaterialLightmapTexCoordLocation}),
                                      layout, 1) == MaterialLayoutResult::Ready);
    const graphics::VertexAttribute* lightmap =
        AttributeAt(layout, MaterialLightmapTexCoordLocation);
    REQUIRE(lightmap != nullptr);
    CHECK(mesh.mesh.streams[layout.sources[lightmap->stream]].location == 4);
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
    CHECK(BuildMaterialVertexLayout(full.mesh, Bits({0, 1, 2, MaterialLocationCount}), third) ==
          MaterialLayoutResult::Unsupported);
    // 정점 수가 없어도 기본 stream이 필요 없으면 그린다.
    MaterialVertexLayout fourth;
    CHECK(BuildMaterialVertexLayout(noCount.mesh, Bits({0, 1, 2}), fourth) ==
          MaterialLayoutResult::Ready);
    CHECK(MaterialLayoutResultName(MaterialLayoutResult::MissingTangentBasis)[0] != '\0');
}

// skin 메시(38.5a절 RS12a): 영향 4개 메시의 둘째 벌(10·11)은 공용 기본 stream의 0(번호 UByte4
// offset 4·가중치 UByte4Unorm offset 8)이고, 같은 버퍼·stride의 interleave 영향(쿠킹 영향 8개)은
// 장치 stream 하나에 묶여 attribute offset이 정점 안 위치다.
TEST(MaterialVertexLayout_SkinnedInfluences) {
    SystemAllocator allocator;
    const uint32 skinned = Bits({0, 1, 2, 8, 9, 10, 11});
    Mesh low(allocator, {0, 1, 2, 8, 9});
    REQUIRE(low.ready);
    MaterialVertexLayout layout;
    REQUIRE(BuildMaterialVertexLayout(low.mesh, skinned, layout) == MaterialLayoutResult::Ready);
    const graphics::VertexAttribute* extraIndices =
        AttributeAt(layout, MaterialBoneIndicesExtraLocation);
    const graphics::VertexAttribute* extraWeights =
        AttributeAt(layout, MaterialBoneWeightsExtraLocation);
    REQUIRE(extraIndices != nullptr && extraWeights != nullptr);
    CHECK(layout.sources[extraIndices->stream] == DefaultStreamSource);
    CHECK(extraIndices->stream == extraWeights->stream);
    CHECK(extraIndices->format == graphics::VertexFormat::UByte4 &&
          extraIndices->offset == DefaultStreamBoneIndicesOffset);
    CHECK(extraWeights->format == graphics::VertexFormat::UByte4Unorm &&
          extraWeights->offset == DefaultStreamBoneWeightsOffset);
    CHECK(layout.streamCount == 6);

    // 영향 8개: 번호 8·10이 한 버퍼(stride 8, offset 0·4), 가중치 9·11이 한 버퍼(offset 16·20).
    Mesh high(allocator, {0, 1, 2});
    const RenderBufferRef indicesBuffer{SlotHandle{20, 1}};
    const RenderBufferRef weightsBuffer{SlotHandle{21, 1}};
    const struct {
        uint32 location;
        RenderBufferRef buffer;
        uint64 offset;
        graphics::VertexFormat format;
    } influences[] = {{8, indicesBuffer, 0, graphics::VertexFormat::UByte4},
                      {9, weightsBuffer, 16, graphics::VertexFormat::UByte4Unorm},
                      {10, indicesBuffer, 4, graphics::VertexFormat::UByte4},
                      {11, weightsBuffer, 20, graphics::VertexFormat::UByte4Unorm}};
    for (const auto& influence : influences) {
        RenderVertexStreamDesc stream;
        stream.buffer = influence.buffer;
        stream.offset = influence.offset;
        stream.stride = 8;
        stream.format = influence.format;
        stream.location = influence.location;
        REQUIRE(high.mesh.streams.TryPushBack(stream));
    }

    MaterialVertexLayout interleaved;
    REQUIRE(BuildMaterialVertexLayout(high.mesh, skinned, interleaved) ==
            MaterialLayoutResult::Ready);
    CHECK(interleaved.streamCount == 5);
    const graphics::VertexAttribute* indices = AttributeAt(interleaved, 8);
    const graphics::VertexAttribute* indicesExtra = AttributeAt(interleaved, 10);
    const graphics::VertexAttribute* weights = AttributeAt(interleaved, 9);
    const graphics::VertexAttribute* weightsExtra = AttributeAt(interleaved, 11);
    REQUIRE(indices != nullptr && indicesExtra != nullptr && weights != nullptr &&
            weightsExtra != nullptr);
    CHECK(indices->stream == indicesExtra->stream && indices->offset == 0 &&
          indicesExtra->offset == 4);
    CHECK(weights->stream == weightsExtra->stream && weights->offset == 0 &&
          weightsExtra->offset == 4);
    CHECK(interleaved.streams[indices->stream].stride == 8);
    // 장치 stream 원천은 가장 앞 offset의 메시 stream이다(묶을 때 그 offset).
    CHECK(high.mesh.streams[interleaved.sources[weights->stream]].offset == 16);
}

} // namespace material_vertex_layout_tests_file
