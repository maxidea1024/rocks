// weightmap 텍스처 나누기와 채널 쓰기 시험이다(Docs/Design/Terrain 14.7.2절): 배치에서 채널 집합
// 읽기, 겹치지 않는 채널 모으기, 병합 배치와 같은 장수, 채널 하나씩 쓴 사슬 = 한 번에 만든 사슬.
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/RenderData/TerrainWeightmapLayout.h>
#include <TerrainTools/RenderData/TerrainWeightmapSharing.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_weightmap_sharing_tests_file {

namespace {

constexpr int32 SharingQuads = 7;
constexpr int32 SharingGrid = 12;
constexpr uint32 SharingMaxLayers = 7;
constexpr uint32 SharingRounds = 20;

struct SharingSlot {
    int32 texture;
    int32 channel;
};

bool SharingAllocations(Span<const SharingSlot> slots,
                        Array<TerrainWeightmapAllocation>& out) noexcept {
    for (const SharingSlot& slot : slots) {
        TerrainWeightmapAllocation allocation(TerrainAllocator());
        allocation.textureIndex = slot.texture;
        allocation.channel = slot.channel;
        if (!out.TryPushBack(Move(allocation))) {
            return false;
        }
    }

    return true;
}

ErrorCode SharingReadError(Span<const SharingSlot> slots) noexcept {
    Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
    Array<uint8> channels(TerrainAllocator());
    if (!SharingAllocations(slots, allocations) || !channels.TryPushBack(uint8{9})) {
        return ErrorCode::OutOfMemory;
    }

    auto read = TerrainWeightmapSharing::ReadChannels(allocations.View(), channels);
    return !read && channels.IsEmpty() ? read.Error() : ErrorCode::None;
}

} // namespace

TEST(TerrainWeightmapSharing_ReadChannels) {
    const SharingSlot slots[] = {{0, 2}, {1, 0}, {0, 3}, {0, 0}};
    Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
    REQUIRE(SharingAllocations(slots, allocations));
    Array<uint8> channels(TerrainAllocator());
    REQUIRE(TerrainWeightmapSharing::ReadChannels(allocations.View(), channels));
    REQUIRE(channels.Size() == 2);
    CHECK(channels[0] == 0b1101 && channels[1] == 0b0001);
    REQUIRE(TerrainWeightmapSharing::ReadChannels({}, channels));
    CHECK(channels.IsEmpty());

    const SharingSlot twice[] = {{0, 1}, {0, 1}};
    const SharingSlot gap[] = {{0, 1}, {2, 1}, {2, 2}};
    const SharingSlot noFirst[] = {{1, 1}, {1, 2}};
    const SharingSlot negativeTexture[] = {{-1, 1}};
    const SharingSlot largeTexture[] = {{1 << 30, 1}};
    const SharingSlot negativeChannel[] = {{0, -1}};
    const SharingSlot largeChannel[] = {{0, 4}};
    CHECK(SharingReadError(twice) == ErrorCode::InvalidArgument);
    CHECK(SharingReadError(gap) == ErrorCode::InvalidArgument);
    CHECK(SharingReadError(noFirst) == ErrorCode::InvalidArgument);
    CHECK(SharingReadError(negativeTexture) == ErrorCode::InvalidArgument);
    CHECK(SharingReadError(largeTexture) == ErrorCode::InvalidArgument);
    CHECK(SharingReadError(negativeChannel) == ErrorCode::InvalidArgument);
    CHECK(SharingReadError(largeChannel) == ErrorCode::InvalidArgument);
}

// 겹치지 않는 채널을 가장 많이 찬 텍스처에 모은다. 다 찬 텍스처는 새 채널을 받지 않는다.
TEST(TerrainWeightmapSharing_AssignsTheFullestTexture) {
    // 셋째는 두 텍스처에 모두 맞지만 더 찬 둘째로 간다. 끝의 둘은 남은 자리가 하나라 앞의 것만
    // 얻는다.
    const uint8 channels[] = {0b0001, 0b0011, 0b1100, 0b0010, 0b0100, 0b1111, 0b1000, 0b1000};
    const int32 expected[] = {0, 1, 1, 0, 0, 2, 0, 3};
    Array<int32> shared(TerrainAllocator());
    auto count = TerrainWeightmapSharing::Assign(channels, shared);
    REQUIRE(count);
    CHECK(count.Value() == 4);
    REQUIRE(shared.Size() == sizeof(channels));
    for (usize index = 0; index < shared.Size(); ++index) {
        CHECK(shared[index] == expected[index]);
    }

    const uint8 none[] = {0b0001, 0};
    CHECK(TerrainWeightmapSharing::Assign(none, shared).Error() == ErrorCode::InvalidArgument);
    CHECK(shared.IsEmpty());
    const uint8 large[] = {0b10000};
    CHECK(TerrainWeightmapSharing::Assign(large, shared).Error() == ErrorCode::InvalidArgument);
    auto empty = TerrainWeightmapSharing::Assign({}, shared);
    REQUIRE(empty);
    CHECK(empty.Value() == 0);
}

// 병합이 정한 배치에서 채널 집합만 읽어도 그 배치와 같은 장수로 나눈다. 채널은 겹치지 않는다.
TEST(TerrainWeightmapSharing_MatchesTheMergeLayout) {
    SystemAllocator allocator;
    auto texels = TerrainComponentTexels::Create(SharingQuads, 1);
    REQUIRE(texels);
    Array<uint8> painted(allocator);
    REQUIRE(painted.TryResize(texels.Value().VertexCount()));
    for (uint8& weight : painted) {
        weight = 1;
    }

    // 모든 layer가 같은 평면을 빌린다(배치는 0이 아닌지만 본다).
    Span<const uint8> planes[SharingMaxLayers];
    for (Span<const uint8>& plane : planes) {
        plane = painted.View();
    }

    uint32 random = 0x2545f491u;
    for (uint32 round = 0; round < SharingRounds; ++round) {
        Array<TerrainWeightmapComponentLayers> inputs(allocator);
        for (int32 y = 0; y < SharingGrid; ++y) {
            for (int32 x = 0; x < SharingGrid; ++x) {
                random = random * 1664525u + 1013904223u;
                TerrainWeightmapComponentLayers input;
                input.coordinate = IntVec2(x, y);
                input.layers = Span<const Span<const uint8>>(
                    planes, static_cast<usize>((random >> 16) % (SharingMaxLayers + 1)));
                REQUIRE(inputs.TryPushBack(input));
            }
        }

        auto layout = TerrainWeightmapLayout::Create(texels.Value(), inputs.View());
        REQUIRE(layout);
        Array<uint8> channels(allocator);
        for (const TerrainWeightmapComponentLayout& component : layout.Value().Components()) {
            Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
            for (const TerrainWeightmapLayerChannel& layer : component.layers) {
                const SharingSlot slot[] = {{layer.textureIndex, layer.channel}};
                REQUIRE(SharingAllocations(slot, allocations));
            }

            Array<uint8> own(allocator);
            REQUIRE(TerrainWeightmapSharing::ReadChannels(allocations.View(), own));
            REQUIRE(channels.TryAppend(own.View()));
        }

        Array<int32> shared(allocator);
        auto count = TerrainWeightmapSharing::Assign(channels.View(), shared);
        REQUIRE(count);
        CHECK(static_cast<usize>(count.Value()) == layout.Value().Textures().Size());
        Array<uint8> used(allocator);
        REQUIRE(used.TryResize(static_cast<usize>(count.Value())));
        for (usize index = 0; index < shared.Size(); ++index) {
            uint8& texture = used[static_cast<usize>(shared[index])];
            CHECK((texture & channels[index]) == 0);
            texture = static_cast<uint8>(texture | channels[index]);
        }
    }
}

// 채널을 하나씩 쓰고 mip을 만든 사슬이 한 번에 만든 사슬과 byte까지 같다. 다른 채널은 그대로다.
TEST(TerrainRenderData_WriteWeightmapChannel) {
    SystemAllocator allocator;
    auto made = TerrainComponentTexels::Create(SharingQuads, 2);
    REQUIRE(made);
    const TerrainComponentTexels& texels = made.Value();
    Array<uint8> weights[2] = {Array<uint8>(allocator), Array<uint8>(allocator)};
    for (usize layer = 0; layer < 2; ++layer) {
        REQUIRE(weights[layer].TryResize(texels.VertexCount()));
        for (usize vertex = 0; vertex < weights[layer].Size(); ++vertex) {
            weights[layer][vertex] = static_cast<uint8>(vertex * (layer + 3) + layer);
        }
    }

    const Span<const uint8> planes[] = {weights[0].View(), weights[1].View()};
    TerrainWeightmapComponentLayers input;
    input.layers = planes;
    TerrainWeightmapTexture texture;
    texture.channelsInUse = 2;
    texture.channels[0].componentIndex = 0;
    texture.channels[0].layerIndex = 1;
    texture.channels[1].componentIndex = 0;
    texture.channels[1].layerIndex = 0;
    Array<uint8> whole(allocator);
    Array<uint8> pieces(allocator);
    REQUIRE(whole.TryResize(texels.MipChainByteSize()) &&
            pieces.TryResize(texels.MipChainByteSize()));
    const TerrainWeightmapComponentLayers inputs[] = {input};
    REQUIRE(TerrainRenderData::BuildWeightmapMips(texels, texture, inputs, whole.View()));
    REQUIRE(TerrainRenderData::WriteWeightmapChannel(texels, 1, planes[0], pieces.View()));
    REQUIRE(TerrainRenderData::WriteWeightmapChannel(texels, 0, planes[1], pieces.View()));
    REQUIRE(TerrainRenderData::GenerateMips(texels, TerrainMipKind::Weightmap, pieces.View()));
    usize different = 0;
    for (usize index = 0; index < whole.Size(); ++index) {
        different += whole[index] != pieces[index] ? 1 : 0;
    }

    CHECK(different == 0);
    for (const int32 channel : {-1, 4}) {
        CHECK(TerrainRenderData::WriteWeightmapChannel(texels, channel, planes[0], pieces.View())
                  .Error() == ErrorCode::InvalidArgument);
    }

    CHECK(TerrainRenderData::WriteWeightmapChannel(texels, 0, planes[0].Left(1), pieces.View())
              .Error() == ErrorCode::InvalidArgument);
    CHECK(TerrainRenderData::WriteWeightmapChannel(texels, 0, planes[0],
                                                   pieces.View().Slice(0, pieces.Size() - 1))
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::terrain_weightmap_sharing_tests_file
