#include <Core/Memory/SystemAllocator.h>
#include <Core/Containers/Array.h>
#include <Renderer/VirtualTextureSampling.h>
#include <TestSupport/Test.h>

// 가상 텍스처를 읽고 피드백을 적는 셰이더 상수의 시험이다(Docs/Design/VirtualTexture 4.4절, 7.2절).
using namespace rocks;
using namespace rocks::render;

namespace {

// Math/IntegerHash.rsh와 VirtualTexture/VirtualTextureFeedback.rsh의 식이다.
uint32 HashPcg(uint32 value) noexcept {
    const uint32 state = value * 747796405u + 2891336453u;
    const uint32 word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

uint32 HashMix32(uint32 h) noexcept {
    h ^= h >> 16u;
    h *= 0x85ebca6bu;
    h ^= h >> 13u;
    h *= 0xc2b2ae35u;
    h ^= h >> 16u;
    return h;
}

uint32 HashCombineLikeShader(uint32 seed, uint32 value) noexcept {
    return seed ^ (HashMix32(value) + 0x9e3779b9u + (seed << 6u) + (seed >> 2u));
}

uint32 FeedbackHash(uint32 frame, uint32 key) noexcept {
    return HashPcg(HashCombineLikeShader(HashPcg(key), frame));
}

uint32 FeedbackChoice(uint32 frame, IntVec2 pixel, uint32 count) noexcept {
    const uint32 place = static_cast<uint32>(pixel.x) | (static_cast<uint32>(pixel.y) << 16u);
    return FeedbackHash(frame, HashCombineLikeShader(count, place)) % count;
}

// 한 픽셀이 요청을 requests개 만났을 때 남는 것의 번호다(RecordMaterialVirtualTextureRequest).
uint32 KeptRequest(uint32 frame, IntVec2 pixel, uint32 requests) noexcept {
    uint32 kept = 0;
    for (uint32 count = 1; count <= requests; ++count) {
        if (FeedbackChoice(frame, pixel, count) == 0) {
            kept = count - 1;
        }
    }

    return kept;
}

} // namespace

// 픽셀마다 가상 텍스처를 여러 번 읽어도, 화면 타일 하나는 한 바퀴 동안 그 모두를 적는다. 한 픽셀은
// 바퀴마다 하나만 적는다.
TEST(VirtualTextureFeedbackReachesEveryRequestOfATile) {
    constexpr uint32 Requests = 4;
    constexpr uint32 TileSize = 16;
    constexpr uint32 Round = TileSize * TileSize;
    const IntVec2 tiles[] = {IntVec2(0, 0), IntVec2(5, 3), IntVec2(119, 66), IntVec2(239, 134)};
    for (const IntVec2& tile : tiles) {
        for (uint32 round = 0; round < 4; ++round) {
            uint32 seen[Requests] = {};
            for (uint32 step = 0; step < Round; ++step) {
                const uint32 frame = round * Round + step;
                const IntVec2 offset = VirtualTextureFeedbackOffset(frame, TileSize);
                const IntVec2 pixel(tile.x * static_cast<int32>(TileSize) + offset.x,
                                    tile.y * static_cast<int32>(TileSize) + offset.y);
                ++seen[KeptRequest(frame, pixel, Requests)];
            }

            // 고르게 나뉘면 64다.
            for (const uint32 count : seen) {
                CHECK(count > Round / Requests / 2);
            }
        }
    }
}

TEST(VirtualTextureFeedbackOffsetVisitsEveryPixelOnce) {
    SystemAllocator allocator;
    for (uint32 tileSize = 4; tileSize <= VirtualTextureMaxFeedbackTileSize; tileSize *= 2) {
        Array<uint32> visits(allocator);
        REQUIRE(visits.TryResize(usize{tileSize} * tileSize).IsOk());
        bool inside = true;
        for (uint64 frame = 7; frame < 7 + uint64{tileSize} * tileSize; ++frame) {
            const IntVec2 offset = VirtualTextureFeedbackOffset(frame, tileSize);
            const int32 side = static_cast<int32>(tileSize);
            const bool valid = offset.x >= 0 && offset.y >= 0 && offset.x < side && offset.y < side;
            inside = inside && valid;
            if (valid) {
                ++visits[static_cast<usize>(offset.y) * tileSize + static_cast<usize>(offset.x)];
            }
        }

        CHECK(inside);
        bool once = true;
        for (const uint32 count : visits) {
            once = once && count == 1;
        }

        CHECK(once);
    }
}

TEST(VirtualTextureFeedbackOffsetSpreadsNeighboringFrames) {
    // 네 프레임이면 타일의 네 사분면을 모두 지난다.
    for (uint64 first = 0; first < 64; first += 4) {
        uint32 quadrants = 0;
        for (uint64 frame = first; frame < first + 4; ++frame) {
            const IntVec2 offset = VirtualTextureFeedbackOffset(frame, 16);
            quadrants |= 1u << ((offset.x >= 8 ? 1 : 0) + (offset.y >= 8 ? 2 : 0));
        }

        CHECK(quadrants == 0xFu);
    }
}

TEST(VirtualTextureFeedbackTilesCoverPartialTiles) {
    const IntVec2 exact = VirtualTextureFeedbackTiles(IntVec2(64, 16), 16);
    CHECK(exact.x == 4);
    CHECK(exact.y == 1);
    const IntVec2 partial = VirtualTextureFeedbackTiles(IntVec2(65, 1), 16);
    CHECK(partial.x == 5);
    CHECK(partial.y == 1);
}

TEST(VirtualTextureFeedbackConstantsFollowTheFrame) {
    constexpr uint64 Frame = 256 * 3 + 5;
    const VirtualTextureFeedbackConstants constants =
        MakeVirtualTextureFeedbackConstants(Frame, 16, 9);
    const IntVec2 offset = VirtualTextureFeedbackOffset(Frame, 16);
    CHECK(constants.virtualTextureFeedbackSelection.x == 16);
    CHECK(constants.virtualTextureFeedbackSelection.y == static_cast<uint32>(offset.x));
    CHECK(constants.virtualTextureFeedbackSelection.z == static_cast<uint32>(offset.y));
    CHECK(constants.virtualTextureFeedbackSelection.w == 3);
    CHECK(constants.virtualTextureFeedbackPlace.x == 9);
    CHECK(constants.virtualTextureFeedbackPlace.y == Frame);
    // 32 bit를 넘는 프레임도 받는다.
    const VirtualTextureFeedbackConstants late =
        MakeVirtualTextureFeedbackConstants((uint64{1} << 32) + 2, 16, 0);
    CHECK(late.virtualTextureFeedbackPlace.y == 2);
}

TEST(VirtualTextureLookupConstantsDescribeThePool) {
    VirtualTextureDesc desc;
    desc.columns = 64;
    desc.rows = 32;
    desc.maxLevel = 5;
    VirtualTexturePoolLayout layout;
    layout.tileSize = 128;
    layout.border = 4;
    const VirtualTextureLookupConstants constants =
        MakeVirtualTextureLookupConstants(desc, layout, IntVec2(2, 4), 11, 0.5f, 4);
    CHECK(constants.pages.x == 64.0f);
    CHECK(constants.pages.y == 32.0f);
    CHECK(constants.pages.z == 5.0f);
    CHECK(constants.pages.w == 0.5f);
    CHECK(constants.tile.x == 128.0f);
    CHECK(constants.tile.y == 136.0f);
    CHECK(constants.tile.z == 11.0f);
    CHECK(constants.tile.w == 1.0f);
    CHECK(constants.pool.x == 1.0f / 272.0f);
    CHECK(constants.pool.y == 1.0f / 544.0f);
    CHECK(constants.pool.z == 4.0f);
    CHECK(constants.pool.w == 0.0f);

    // 칸으로 나누는 가상 텍스처만 칸 하나의 level 수를 준다.
    desc.columns = 1u << 14;
    desc.rows = 1u << 13;
    desc.maxLevel = 14;
    CHECK(MakeVirtualTextureLookupConstants(desc, layout, IntVec2(2, 4), 11, 0.5f, 4).pool.w ==
          0.0f);
    desc.isAdaptive = true;
    CHECK(MakeVirtualTextureLookupConstants(desc, layout, IntVec2(2, 4), 11, 0.5f, 4).pool.w ==
          8.0f);
    desc.columns = 1024;
    desc.rows = 1024;
    CHECK(MakeVirtualTextureLookupConstants(desc, layout, IntVec2(2, 4), 11, 0.5f, 4).pool.w ==
          0.0f);
}
