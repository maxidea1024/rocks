#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMappingCodec.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Meshes/SkinnedMeshRenderDesc.h>

// 쿠킹 skinned 메시 LOD → 렌더 메시 기술·morph CSR 변환 시험이다(Docs/Design/Renderer 38.5d절
// RS12d1). 천 섹션 변환은 38.5e절 RS12e1이다.
using namespace rocks;

namespace skinned_mesh_render_desc_tests_file {

constexpr render::RenderBufferRef Bulk{SlotHandle{7, 1}};
constexpr uint32 Vertices = 4;
constexpr uint32 MorphEntriesPerTarget = 2;
// 쿠킹 morph 항목의 half 값이다(위치 1·2·3, 법선 0.5·−0.5·0.25 — w는 0).
constexpr uint16 HalfOne = 0x3C00;
constexpr uint16 HalfTwo = 0x4000;
constexpr uint16 HalfThree = 0x4200;
constexpr uint16 HalfHalf = 0x3800;
constexpr uint16 HalfMinusHalf = 0xB800;
constexpr uint16 HalfQuarter = 0x3400;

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

// 정점 4개: 위치 48 byte, 기저 Byte4Snorm 32, UV Half4 32, 영향 번호·가중치(영향 4개면 UByte4 16·
// UByte4Unorm 16, 8개면 UShort4·UShort4Unorm 원소 둘 64씩), index UInt16 6개 12(삼각형 둘, section
// 하나), morph 둘(항목 둘씩 — morph 0은 정점 1·3, morph 1은 정점 0·1). bytes는 LOD 덩어리다.
struct LodFixture {
    LodFixture(Allocator& allocator, uint32 influences) noexcept
        : lod(allocator), bytes(allocator) {
        const bool high = influences == 8;
        const uint64 influenceBytes = high ? 64 : 16;
        lod.vertexCount = Vertices;
        lod.positions = Stream(Number(graphics::VertexFormat::Float3), 0, 48);
        lod.tangentBasis = Stream(Number(graphics::VertexFormat::Byte4Snorm), 48, 32);
        (void)lod.texCoords.TryPushBack(Stream(Number(graphics::VertexFormat::Half4), 80, 32));
        lod.influencesPerVertex = influences;
        lod.boneIndices =
            Stream(Number(high ? graphics::VertexFormat::UShort4 : graphics::VertexFormat::UByte4),
                   112, influenceBytes);
        lod.boneWeights = Stream(Number(high ? graphics::VertexFormat::UShort4Unorm
                                             : graphics::VertexFormat::UByte4Unorm),
                                 112 + influenceBytes, influenceBytes);
        const uint64 indexOffset = 112 + 2 * influenceBytes;
        lod.indexFormat = static_cast<uint32>(graphics::IndexFormat::UInt16);
        lod.indices = Stream(MeshRenderStreamNone, indexOffset, 12);
        MeshRenderSection section;
        section.firstIndex = 0;
        section.triangleCount = 2;
        section.materialIndex = 3;
        (void)lod.sections.TryPushBack(section);
        const uint16 boneMap[] = {0, 2, 5};
        for (const uint16 bone : boneMap) {
            (void)lod.boneMap.TryPushBack(bone);
        }

        // morph 항목 구간(16 byte 정렬)이다.
        const uint64 morphOffset = (indexOffset + 12 + 15) / 16 * 16;
        const uint32 morphVertices[2][MorphEntriesPerTarget] = {{1, 3}, {0, 1}};
        lod.data.rawBytes = morphOffset + 2 * MorphEntriesPerTarget * SkinnedMorphDeltaBytes;
        (void)bytes.TryResize(static_cast<usize>(lod.data.rawBytes));
        platform::MemoryZero(bytes.Data(), bytes.Size());
        for (uint32 morph = 0; morph < 2; ++morph) {
            SkinnedMorphTarget target;
            target.deltaCount = MorphEntriesPerTarget;
            target.deltas =
                Stream(MeshRenderStreamNone,
                       morphOffset + morph * MorphEntriesPerTarget * SkinnedMorphDeltaBytes,
                       MorphEntriesPerTarget * SkinnedMorphDeltaBytes);
            for (uint32 entry = 0; entry < MorphEntriesPerTarget; ++entry) {
                uint8* at = bytes.Data() + target.deltas.offset + entry * SkinnedMorphDeltaBytes;
                // 위치 (1, 2, 3, 0)·법선 (0.5, −0.5, 0.25, 0)이고 morph 1은 위치 x를 3으로 바꿔
                // 구별한다.
                const uint16 halves[8] = {morph == 0 ? HalfOne : HalfThree,
                                          HalfTwo,
                                          HalfThree,
                                          0,
                                          HalfHalf,
                                          HalfMinusHalf,
                                          HalfQuarter,
                                          0};
                platform::MemoryCopy(at, &morphVertices[morph][entry], sizeof(uint32));
                platform::MemoryCopy(at + 4, halves, sizeof(halves));
            }

            (void)lod.morphTargets.TryPushBack(target);
        }

        bounds.box.min = Vec3d(-50.0, -50.0, 0.0);
        bounds.box.max = Vec3d(50.0, 50.0, 180.0);
        bounds.sphereRadius = 200.0;
    }

    SkinnedRenderLod lod;
    Array<uint8> bytes;
    MeshBounds bounds;
};

const render::RenderVertexStreamDesc* AtLocation(const render::RenderMeshDesc& desc,
                                                 uint32 location) noexcept {
    for (const render::RenderVertexStreamDesc& stream : desc.streams) {
        if (stream.location == location) {
            return &stream;
        }
    }

    return nullptr;
}

// 영향 4개: 공통 stream(위치·기저 둘·UV)에 영향 번호·가중치 location 8·9(stride 4)를 더하고 bone
// map 크기·영향 수·morph 구간을 옮긴다.
TEST(WorldIntegration_SkinnedMeshRenderDescMapsInfluences) {
    SystemAllocator allocator;
    LodFixture fixture(allocator, 4);
    SkinnedMorphCsr csr(allocator);
    REQUIRE(BuildSkinnedMorphCsr(fixture.lod, fixture.bytes.View(), csr));
    const SkinnedMeshUploadLayout layout =
        SkinnedMeshUploadLayoutOf(fixture.lod.data.rawBytes, csr);
    SkinnedMeshRenderStreams out(allocator);
    REQUIRE(MakeSkinnedMeshRenderDesc(fixture.lod, Bulk, layout, fixture.bounds, out));
    const render::RenderMeshDesc& desc = out.desc;
    CHECK(desc.streams.Size() == 6);
    const render::RenderVertexStreamDesc* indices =
        AtLocation(desc, render::RenderMeshBoneIndicesLocation);
    const render::RenderVertexStreamDesc* weights =
        AtLocation(desc, render::RenderMeshBoneWeightsLocation);
    REQUIRE(indices != nullptr && weights != nullptr);
    CHECK(indices->offset == 112 && indices->stride == 4 &&
          indices->format == graphics::VertexFormat::UByte4 && indices->buffer == Bulk);
    CHECK(weights->offset == 128 && weights->stride == 4 &&
          weights->format == graphics::VertexFormat::UByte4Unorm);
    CHECK(AtLocation(desc, render::RenderMeshBoneIndicesExtraLocation) == nullptr);
    CHECK(desc.boneCount == 3 && desc.influencesPerVertex == 4 && desc.vertexCount == Vertices);
    CHECK(desc.sections.Size() == 1 && desc.sections[0].indexCount == 6 &&
          out.sectionMaterialIndices[0] == 3);
    CHECK(desc.morphTargetCount == 2);
    CHECK(desc.morphOffsets.buffer == Bulk && desc.morphOffsets.offset == layout.offsetsByte);
    CHECK(desc.morphEntries.buffer == Bulk && desc.morphEntries.offset == layout.entriesByte);
    CHECK(layout.offsetsByte % SkinnedMeshMorphAlignment == 0 &&
          layout.offsetsByte >= fixture.lod.data.rawBytes);
    CHECK(layout.entriesByte % render::RenderMorphEntryBytes == 0 &&
          layout.entriesByte >= layout.offsetsByte + (Vertices + 1) * sizeof(uint32));
    CHECK(layout.totalBytes == layout.entriesByte + csr.entries.Size() * sizeof(uint32));
}

// 영향 8개: 같은 stream의 둘째 원소를 location 10·11에 둔다(stride 원소 × 2, UShort 폭).
TEST(WorldIntegration_SkinnedMeshRenderDescMapsEightInfluences) {
    SystemAllocator allocator;
    LodFixture fixture(allocator, 8);
    SkinnedMorphCsr csr(allocator);
    REQUIRE(BuildSkinnedMorphCsr(fixture.lod, fixture.bytes.View(), csr));
    SkinnedMeshRenderStreams out(allocator);
    REQUIRE(MakeSkinnedMeshRenderDesc(fixture.lod, Bulk,
                                      SkinnedMeshUploadLayoutOf(fixture.lod.data.rawBytes, csr),
                                      fixture.bounds, out));
    CHECK(out.desc.streams.Size() == 8);
    const render::RenderVertexStreamDesc* first =
        AtLocation(out.desc, render::RenderMeshBoneIndicesLocation);
    const render::RenderVertexStreamDesc* extra =
        AtLocation(out.desc, render::RenderMeshBoneIndicesExtraLocation);
    const render::RenderVertexStreamDesc* weights =
        AtLocation(out.desc, render::RenderMeshBoneWeightsLocation);
    const render::RenderVertexStreamDesc* extraWeights =
        AtLocation(out.desc, render::RenderMeshBoneWeightsExtraLocation);
    REQUIRE(first != nullptr && extra != nullptr && weights != nullptr && extraWeights != nullptr);
    CHECK(first->offset == 112 && first->stride == 16 &&
          first->format == graphics::VertexFormat::UShort4);
    CHECK(extra->offset == 120 && extra->stride == 16);
    CHECK(weights->offset == 176 && weights->stride == 16 &&
          weights->format == graphics::VertexFormat::UShort4Unorm);
    CHECK(extraWeights->offset == 184);
    CHECK(out.desc.influencesPerVertex == 8);
}

// CSR: 정점마다 morph 번호 오름차순 항목, half 값 배치(x morph, y 위치 x·y, z 위치 z·법선 x, w 법선
// y·z), offsets prefix다. morph가 없으면 비었고 기술에도 morph가 없다.
TEST(WorldIntegration_SkinnedMorphCsrOrdersByVertex) {
    SystemAllocator allocator;
    LodFixture fixture(allocator, 4);
    SkinnedMorphCsr csr(allocator);
    REQUIRE(BuildSkinnedMorphCsr(fixture.lod, fixture.bytes.View(), csr));
    // 정점 0: morph 1, 정점 1: morph 0·1, 정점 2: 없음, 정점 3: morph 0.
    const uint32 expectedOffsets[] = {0, 1, 3, 3, 4};
    REQUIRE(csr.offsets.Size() == Vertices + 1);
    for (usize index = 0; index < csr.offsets.Size(); ++index) {
        CHECK(csr.offsets[index] == expectedOffsets[index]);
    }

    REQUIRE(csr.entries.Size() == 4 * SkinnedMorphCsrEntryWords);
    const uint32 expectedMorphs[] = {1, 0, 1, 0};
    for (uint32 entry = 0; entry < 4; ++entry) {
        const uint32* words = csr.entries.Data() + entry * SkinnedMorphCsrEntryWords;
        const uint16 positionX = expectedMorphs[entry] == 0 ? HalfOne : HalfThree;
        CHECK(words[0] == expectedMorphs[entry]);
        CHECK(words[1] == (static_cast<uint32>(positionX) | (uint32{HalfTwo} << 16)));
        CHECK(words[2] == (static_cast<uint32>(HalfThree) | (uint32{HalfHalf} << 16)));
        CHECK(words[3] == (static_cast<uint32>(HalfMinusHalf) | (uint32{HalfQuarter} << 16)));
    }

    fixture.lod.morphTargets.Clear();
    REQUIRE(BuildSkinnedMorphCsr(fixture.lod, fixture.bytes.View(), csr));
    CHECK(csr.offsets.IsEmpty() && csr.entries.IsEmpty());
    const SkinnedMeshUploadLayout layout =
        SkinnedMeshUploadLayoutOf(fixture.lod.data.rawBytes, csr);
    CHECK(layout.totalBytes == fixture.lod.data.rawBytes);
    SkinnedMeshRenderStreams out(allocator);
    REQUIRE(MakeSkinnedMeshRenderDesc(fixture.lod, Bulk, layout, fixture.bounds, out));
    CHECK(out.desc.morphTargetCount == 0 && out.desc.morphOffsets.buffer.IsNull());
}

// 계약 위반은 InvalidArgument다.
TEST(WorldIntegration_SkinnedMeshRenderDescRejectsContractViolations) {
    SystemAllocator allocator;
    const auto descFails = [&](auto&& mutate) noexcept {
        LodFixture fixture(allocator, 4);
        SkinnedMorphCsr csr(allocator);
        SkinnedMeshUploadLayout layout;
        if (BuildSkinnedMorphCsr(fixture.lod, fixture.bytes.View(), csr)) {
            layout = SkinnedMeshUploadLayoutOf(fixture.lod.data.rawBytes, csr);
        }

        mutate(fixture.lod, layout);
        SkinnedMeshRenderStreams out(allocator);
        auto made = MakeSkinnedMeshRenderDesc(fixture.lod, Bulk, layout, fixture.bounds, out);
        return !made && made.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(descFails([](SkinnedRenderLod& lod, SkinnedMeshUploadLayout&) noexcept {
        lod.influencesPerVertex = 6;
    }));
    CHECK(descFails([](SkinnedRenderLod& lod, SkinnedMeshUploadLayout&) noexcept {
        lod.boneIndices.vertexFormat = Number(graphics::VertexFormat::UByte4Unorm);
    }));
    CHECK(descFails([](SkinnedRenderLod& lod, SkinnedMeshUploadLayout&) noexcept {
        lod.boneWeights.vertexFormat = Number(graphics::VertexFormat::UByte4);
    }));
    CHECK(descFails([](SkinnedRenderLod& lod, SkinnedMeshUploadLayout&) noexcept {
        lod.boneWeights.byteSize = 8;
    }));
    CHECK(descFails(
        [](SkinnedRenderLod& lod, SkinnedMeshUploadLayout&) noexcept { lod.boneMap.Clear(); }));
    CHECK(descFails([](SkinnedRenderLod&, SkinnedMeshUploadLayout& layout) noexcept {
        layout.entriesByte += 4;
    }));

    const auto csrFails = [&](auto&& mutate) noexcept {
        LodFixture fixture(allocator, 4);
        mutate(fixture.lod, fixture.bytes);
        SkinnedMorphCsr csr(allocator);
        auto built = BuildSkinnedMorphCsr(fixture.lod, fixture.bytes.View(), csr);
        return !built && built.Error() == ErrorCode::InvalidArgument && csr.offsets.IsEmpty();
    };
    CHECK(csrFails([](SkinnedRenderLod& lod, Array<uint8>&) noexcept {
        lod.morphTargets[0].deltas.byteSize -= 1;
    }));
    CHECK(csrFails([](SkinnedRenderLod& lod, Array<uint8>&) noexcept {
        lod.morphTargets[1].deltas.offset = lod.data.rawBytes;
    }));
    CHECK(csrFails([](SkinnedRenderLod& lod, Array<uint8>& bytes) noexcept {
        const uint32 outside = Vertices;
        platform::MemoryCopy(bytes.Data() + lod.morphTargets[0].deltas.offset, &outside,
                             sizeof(outside));
    }));
}

// 천 섹션 fixture: section 0(정점 0–3)을 dataIndex 2 천에 얹고 매핑 stream을 덩어리 끝에 붙인다
// (정점마다 영향 influences개). sources[정점]은 각 정점 영향의 번호 칸 넷이다(영향 모두 같은 값).
void AddClothSection(LodFixture& fixture, uint32 influences,
                     const uint16 (&sources)[Vertices][4]) noexcept {
    fixture.lod.sections[0].minVertex = 0;
    fixture.lod.sections[0].maxVertex = Vertices - 1;
    const uint64 offset = fixture.lod.data.rawBytes;
    const uint64 bytes = uint64{Vertices} * influences * ClothRenderMappingBytes;
    fixture.lod.data.rawBytes = offset + bytes;
    (void)fixture.bytes.TryResize(static_cast<usize>(fixture.lod.data.rawBytes));
    for (uint32 vertex = 0; vertex < Vertices; ++vertex) {
        for (uint32 influence = 0; influence < influences; ++influence) {
            ClothRenderMapping mapping;
            for (uint32 slot = 0; slot < 4; ++slot) {
                mapping.sourceIndices[slot] = sources[vertex][slot];
            }

            WriteClothRenderMapping(mapping, fixture.bytes.Data() + offset +
                                                 (uint64{vertex} * influences + influence) *
                                                     ClothRenderMappingBytes);
        }
    }

    SkinnedClothSection cloth;
    cloth.sectionIndex = 0;
    cloth.dataIndex = 2;
    cloth.influenceCount = influences;
    cloth.mappings = Stream(MeshRenderStreamNone, offset, bytes);
    (void)fixture.lod.clothSections.TryPushBack(cloth);
}

// 천 섹션: section 번호·정점 구간·영향 수·매핑 시작 byte를 옮기고, requiredSimVertices는 skin만인
// 정점·영향(비율 칸 0xFFFF)을 빼고 쓰는 번호의 최댓값 + 1이다.
TEST(WorldIntegration_SkinnedClothRenderSections) {
    SystemAllocator allocator;
    // 정점 1은 skin만(번호 100은 세지 않음), 정점 2는 부분 천(비율 0x8000 — 번호 9까지).
    const uint16 sources[Vertices][4] = {
        {0, 1, 2, 0}, {100, 100, 100, ClothRenderMappingSkinOnly}, {3, 4, 9, 0x8000}, {1, 1, 1, 0}};
    LodFixture fixture(allocator, 4);
    AddClothSection(fixture, ClothRenderInfluencesSingle, sources);
    SkinnedMorphCsr csr(allocator);
    REQUIRE(BuildSkinnedMorphCsr(fixture.lod, fixture.bytes.View(), csr));
    const SkinnedMeshUploadLayout layout =
        SkinnedMeshUploadLayoutOf(fixture.lod.data.rawBytes, csr);
    SkinnedMeshRenderStreams out(allocator);
    REQUIRE(MakeSkinnedMeshRenderDesc(fixture.lod, Bulk, layout, fixture.bounds, out));
    CHECK(out.desc.clothSections.IsEmpty());
    REQUIRE(MakeSkinnedClothRenderSections(fixture.lod, fixture.bytes.View(), Bulk, out));
    REQUIRE(out.desc.clothSections.Size() == 1);
    const render::RenderMeshClothSection& cloth = out.desc.clothSections[0];
    CHECK(cloth.section == 0 && cloth.dataIndex == 2 && cloth.firstVertex == 0 &&
          cloth.vertexCount == Vertices && cloth.influenceCount == 1);
    CHECK(cloth.requiredSimVertices == 10);
    CHECK(cloth.mappingsBuffer == Bulk &&
          cloth.mappingsOffset == fixture.lod.clothSections[0].mappings.offset);

    // 영향 다섯: 첫 영향이 skin만이면 그 정점은 보지 않는다(뒤 영향의 번호 100도 세지 않음).
    const uint16 skinFirst[Vertices][4] = {
        {0, 1, 2, 0}, {100, 100, 100, ClothRenderMappingSkinOnly}, {0, 0, 4, 0}, {1, 1, 1, 0}};
    LodFixture multiple(allocator, 4);
    AddClothSection(multiple, ClothRenderInfluencesMultiple, skinFirst);
    // 정점 1의 영향 1만 번호 50인 천 영향으로 바꾼다(첫 영향이 skin만이라 무시).
    ClothRenderMapping hidden;
    hidden.sourceIndices[0] = 50;
    WriteClothRenderMapping(hidden,
                            multiple.bytes.Data() + multiple.lod.clothSections[0].mappings.offset +
                                (1u * ClothRenderInfluencesMultiple + 1) * ClothRenderMappingBytes);
    SkinnedMeshRenderStreams five(allocator);
    REQUIRE(MakeSkinnedClothRenderSections(multiple.lod, multiple.bytes.View(), Bulk, five));
    REQUIRE(five.clothSections.Size() == 1);
    CHECK(five.clothSections[0].influenceCount == ClothRenderInfluencesMultiple &&
          five.clothSections[0].requiredSimVertices == 5);

    // 거부: section 범위 밖, 영향 수, 매핑 크기, 매핑 시작 정렬, 정점 구간 밖, 덩어리 밖.
    const auto clothFails = [&](auto&& mutate) noexcept {
        LodFixture bad(allocator, 4);
        AddClothSection(bad, ClothRenderInfluencesSingle, sources);
        mutate(bad.lod);
        SkinnedMeshRenderStreams result(allocator);
        auto made = MakeSkinnedClothRenderSections(bad.lod, bad.bytes.View(), Bulk, result);
        return !made && made.Error() == ErrorCode::InvalidArgument &&
               result.clothSections.IsEmpty();
    };
    CHECK(
        clothFails([](SkinnedRenderLod& lod) noexcept { lod.clothSections[0].sectionIndex = 1; }));
    CHECK(clothFails(
        [](SkinnedRenderLod& lod) noexcept { lod.clothSections[0].influenceCount = 2; }));
    CHECK(clothFails(
        [](SkinnedRenderLod& lod) noexcept { lod.clothSections[0].mappings.byteSize -= 64; }));
    CHECK(clothFails(
        [](SkinnedRenderLod& lod) noexcept { lod.clothSections[0].mappings.offset -= 2; }));
    CHECK(clothFails([](SkinnedRenderLod& lod) noexcept { lod.sections[0].maxVertex = Vertices; }));
    CHECK(clothFails(
        [](SkinnedRenderLod& lod) noexcept { lod.clothSections[0].mappings.offset += 64; }));
}

} // namespace skinned_mesh_render_desc_tests_file
