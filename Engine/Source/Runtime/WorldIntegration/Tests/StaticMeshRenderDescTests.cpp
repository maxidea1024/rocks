#include <Base/Endian.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Meshes/StaticMeshRenderDesc.h>

// 쿠킹 정적 메시 LOD → 렌더 메시 기술 변환 시험이다(Docs/Design/Renderer 23.7절 RS0b4a).
using namespace rocks;

namespace static_mesh_render_desc_tests_file {

constexpr render::RenderBufferRef Bulk{SlotHandle{3, 1}};

uint32 Number(graphics::VertexFormat format) noexcept {
    return static_cast<uint32>(format);
}

MeshRenderStream Stream(uint32 format, uint64 offset, uint64 bytes) noexcept {
    MeshRenderStream stream;
    stream.vertexFormat = format;
    stream.offset = offset;
    stream.byteSize = bytes;
    return stream;
}

// 정점 4개: 위치 48 byte, tangent 기저 Byte4Snorm 32, UV Half4(채널 0·1) 32·Half2(채널 2) 16, 색
// UByte4Unorm 16, index UInt16 6개 12 byte(삼각형 둘), section 둘.
struct LodFixture {
    explicit LodFixture(Allocator& allocator) noexcept : lod(allocator) {
        lod.vertexCount = 4;
        lod.data.bulkId = 1;
        lod.data.rawBytes = 160;
        lod.positions = Stream(Number(graphics::VertexFormat::Float3), 0, 48);
        lod.tangentBasis = Stream(Number(graphics::VertexFormat::Byte4Snorm), 48, 32);
        (void)lod.texCoords.TryPushBack(Stream(Number(graphics::VertexFormat::Half4), 80, 32));
        (void)lod.texCoords.TryPushBack(Stream(Number(graphics::VertexFormat::Half2), 112, 16));
        lod.colors = Stream(Number(graphics::VertexFormat::UByte4Unorm), 128, 16);
        lod.indexFormat = static_cast<uint32>(graphics::IndexFormat::UInt16);
        lod.indices = Stream(MeshRenderStreamNone, 144, 12);
        MeshRenderSection first;
        first.firstIndex = 0;
        first.triangleCount = 1;
        MeshRenderSection second;
        second.firstIndex = 3;
        second.triangleCount = 1;
        (void)lod.sections.TryPushBack(first);
        (void)lod.sections.TryPushBack(second);
        bounds.box.min = Vec3d(-50.0, -50.0, 0.0);
        bounds.box.max = Vec3d(50.0, 50.0, 10.0);
        bounds.sphereRadius = 71.0;
    }

    StaticMeshRenderLod lod;
    MeshBounds bounds;
};

// 정상 LOD는 21.5절 location 표대로 stream을 만들고, section·index·bounds·UV 채널 수·정점 수를
// 옮긴다.
TEST(WorldIntegration_StaticMeshRenderDescMapsStreams) {
    SystemAllocator allocator;
    LodFixture fixture(allocator);
    StaticMeshRenderStreams out(allocator);
    REQUIRE(MakeStaticMeshRenderDesc(fixture.lod, Bulk, fixture.bounds, out));
    const render::RenderMeshDesc& desc = out.desc;
    REQUIRE(desc.streams.Size() == 6);
    const struct {
        uint64 offset;
        uint32 stride;
        graphics::VertexFormat format;
        uint32 location;
    } expected[] = {{0, 12, graphics::VertexFormat::Float3, 0},
                    {48, 8, graphics::VertexFormat::Byte4Snorm, 1},
                    {52, 8, graphics::VertexFormat::Byte4Snorm, 2},
                    {80, 8, graphics::VertexFormat::Half4, 3},
                    {112, 4, graphics::VertexFormat::Half2, 4},
                    {128, 4, graphics::VertexFormat::UByte4Unorm, 7}};
    for (usize index = 0; index < desc.streams.Size(); ++index) {
        const render::RenderVertexStreamDesc& stream = desc.streams[index];
        CHECK(stream.buffer == Bulk);
        CHECK(stream.offset == expected[index].offset);
        CHECK(stream.stride == expected[index].stride);
        CHECK(stream.format == expected[index].format);
        CHECK(stream.location == expected[index].location);
    }

    CHECK(desc.indices.buffer == Bulk && desc.indices.offset == 144 &&
          desc.indices.format == graphics::IndexFormat::UInt16);
    REQUIRE(desc.sections.Size() == 2);
    CHECK(desc.sections[0].firstIndex == 0 && desc.sections[0].indexCount == 3);
    CHECK(desc.sections[1].firstIndex == 3 && desc.sections[1].indexCount == 3);
    CHECK(desc.sections[0].castShadow && desc.sections[0].visibleInRayTracing);
    CHECK(!desc.sections[0].disabled);
    CHECK(desc.texCoordCount == 3);
    CHECK(desc.vertexCount == 4);
    CHECK(desc.bounds.center == Vec3d(0.0, 0.0, 5.0));
    CHECK(desc.bounds.extent == Vec3d(50.0, 50.0, 5.0));
    CHECK(desc.bounds.sphereRadius == 71.0);

    // 섹션의 설정은 저마다 따로 옮긴다.
    for (uint32 setting = 0; setting < 3; ++setting) {
        fixture.lod.sections[1].castShadow = setting != 0;
        fixture.lod.sections[1].visibleInRayTracing = setting != 1;
        fixture.lod.sections[1].disabled = setting == 2;
        REQUIRE(MakeStaticMeshRenderDesc(fixture.lod, Bulk, fixture.bounds, out));
        const render::RenderMeshSection& section = out.desc.sections[1];
        CHECK(section.castShadow == (setting != 0));
        CHECK(section.visibleInRayTracing == (setting != 1));
        CHECK(section.disabled == (setting == 2) && out.desc.sections[0].castShadow);
    }

    // Short4Snorm 기저는 stride 16, 법선 offset +8이다. 색이 없으면 stream이 하나 준다.
    fixture.lod.data.rawBytes = 224;
    fixture.lod.tangentBasis = Stream(Number(graphics::VertexFormat::Short4Snorm), 160, 64);
    fixture.lod.colors = MeshRenderStream{};
    REQUIRE(MakeStaticMeshRenderDesc(fixture.lod, Bulk, fixture.bounds, out));
    REQUIRE(out.desc.streams.Size() == 5);
    CHECK(out.desc.streams[1].offset == 160 && out.desc.streams[1].stride == 16);
    CHECK(out.desc.streams[2].offset == 168 && out.desc.streams[2].location == 2);
}

// 쿠킹 계약 위반은 InvalidArgument다.
TEST(WorldIntegration_StaticMeshRenderDescRejectsContractViolations) {
    SystemAllocator allocator;
    StaticMeshRenderStreams out(allocator);
    const auto rejects = [&](void (*mutate)(StaticMeshRenderLod&)) noexcept {
        LodFixture fixture(allocator);
        mutate(fixture.lod);
        auto made = MakeStaticMeshRenderDesc(fixture.lod, Bulk, fixture.bounds, out);
        return !made && made.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept { lod.vertexCount = 0; }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept {
        lod.positions.vertexFormat = Number(graphics::VertexFormat::Float4);
    }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept {
        lod.tangentBasis.vertexFormat = Number(graphics::VertexFormat::Float4);
    }));
    // 한 채널 원소가 마지막이 아니다.
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept {
        lod.texCoords[0].vertexFormat = Number(graphics::VertexFormat::Half2);
        lod.texCoords[0].byteSize = 16;
    }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept {
        lod.texCoords[1].vertexFormat = Number(graphics::VertexFormat::UByte4);
    }));
    // UV 원소 다섯(채널 열 이상)이다.
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept {
        lod.texCoords[1] = lod.texCoords[0];
        for (int extra = 0; extra < 3; ++extra) {
            (void)lod.texCoords.TryPushBack(lod.texCoords[0]);
        }
    }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept {
        lod.colors.vertexFormat = Number(graphics::VertexFormat::Float4);
    }));
    // stream 구간이 덩어리 밖이거나 크기가 정점 수와 맞지 않는다.
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept { lod.positions.offset = 150; }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept { lod.positions.byteSize = 36; }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept { lod.indexFormat = 9; }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept { lod.indices.byteSize = 10; }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept { lod.indices.offset = 155; }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept { lod.sections.Clear(); }));
    CHECK(rejects([](StaticMeshRenderLod& lod) noexcept { lod.sections[1].firstIndex = 4; }));
}

// 삼각형 묶음 상자(Renderer 36.7.2절 VC8b)는 덩어리의 stream에서 읽어 desc에 둔다. stream이 없으면
// 비우고, 덩어리 밖이거나 상자 배수가 아니면 InvalidArgument다.
TEST(WorldIntegration_StaticMeshRenderDescReadsClusters) {
    constexpr usize ClusterOffset = 160;
    constexpr usize BlockBytes = ClusterOffset + 48;
    SystemAllocator allocator;
    LodFixture fixture(allocator);
    StaticMeshRenderStreams out(allocator);
    uint8 bytes[BlockBytes] = {};
    for (uint32 value = 0; value < 12; ++value) {
        StoreLittleEndian<uint32>(bytes + ClusterOffset + value * sizeof(uint32),
                                  platform::BitCast<uint32>(static_cast<float>(value) - 2.5f));
    }

    const Span<const uint8> block(bytes, BlockBytes);
    fixture.lod.data.rawBytes = BlockBytes;
    REQUIRE(MakeStaticMeshRenderDesc(fixture.lod, Bulk, fixture.bounds, out));
    REQUIRE(MakeStaticMeshRenderClusters(fixture.lod, block, out));
    CHECK(out.desc.clusters.IsEmpty());

    fixture.lod.clusters = Stream(MeshRenderStreamNone, ClusterOffset, 48);
    REQUIRE(MakeStaticMeshRenderClusters(fixture.lod, block, out));
    REQUIRE(out.desc.clusters.Size() == 2);
    CHECK(out.desc.clusters[0].min == Vec3(-2.5f, -1.5f, -0.5f));
    CHECK(out.desc.clusters[0].max == Vec3(0.5f, 1.5f, 2.5f));
    CHECK(out.desc.clusters[1].max == Vec3(6.5f, 7.5f, 8.5f));

    CHECK(MakeStaticMeshRenderClusters(fixture.lod, block.Slice(0, BlockBytes - 1), out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(out.desc.clusters.IsEmpty());
    fixture.lod.clusters.byteSize = 47;
    CHECK(MakeStaticMeshRenderClusters(fixture.lod, block, out).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace static_mesh_render_desc_tests_file
