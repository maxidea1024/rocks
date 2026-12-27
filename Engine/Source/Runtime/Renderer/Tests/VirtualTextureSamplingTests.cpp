#include <Core/Memory/SystemAllocator.h>
#include <Core/Containers/Array.h>
#include <Renderer/VirtualTextureSampling.h>
#include <TestSupport/Test.h>

// 가상 텍스처를 읽고 피드백을 적는 셰이더 상수의 시험이다(Docs/Design/VirtualTexture 4.4절, 7.2절).
using namespace rocks;
using namespace rocks::render;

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
    CHECK(constants.selection.x == 16);
    CHECK(constants.selection.y == static_cast<uint32>(offset.x));
    CHECK(constants.selection.z == static_cast<uint32>(offset.y));
    CHECK(constants.selection.w == 3);
    CHECK(constants.board.x == 9);
    CHECK(constants.board.y == Frame);
    // 32 bit를 넘는 프레임도 받는다.
    const VirtualTextureFeedbackConstants late =
        MakeVirtualTextureFeedbackConstants((uint64{1} << 32) + 2, 16, 0);
    CHECK(late.board.y == 2);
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
}
