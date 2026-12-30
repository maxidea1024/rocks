#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/LinkedIndexList.h>
#include <Renderer/RadiaCardLevel.h>
#include <Renderer/RadiaPageAllocator.h>
#include <Renderer/RadiaSettings.h>
#include <TestSupport/Test.h>

// 카드 단계의 배치와 surface cache atlas 할당자 시험이다(Docs/Design/Renderer 37.5f절 5).
using namespace rocks;
using namespace rocks::render;

namespace radia_page_allocator_tests_file {

RadiaCardLevel SquareLevel(uint32 level) noexcept {
    return RadiaCardLevelOf(level, RadiaCardLevelBias{});
}

// atlas의 8 texel 칸마다 쓰는가를 적는 전수 표다.
struct CellMap {
    CellMap(Allocator& allocator, uint32 pagesPerSide) noexcept
        : side(pagesPerSide * (RadiaPhysicalPageSize / RadiaMinAllocationSize)), used(allocator) {
        ready = used.TryResize(usize{side} * side).IsOk();
    }

    // 자리를 칠한다. 이미 칠한 칸이 있거나 밖이면 거짓이다.
    bool Fill(const RadiaAtlasRect& rect, bool value) noexcept {
        bool valid = rect.x % RadiaMinAllocationSize == 0 && rect.y % RadiaMinAllocationSize == 0;
        for (uint32 y = rect.y; y < rect.y + rect.height; y += RadiaMinAllocationSize) {
            for (uint32 x = rect.x; x < rect.x + rect.width; x += RadiaMinAllocationSize) {
                const uint32 column = x / RadiaMinAllocationSize;
                const uint32 row = y / RadiaMinAllocationSize;
                if (column >= side || row >= side || used[usize{row} * side + column] == value) {
                    valid = false;
                    continue;
                }

                used[usize{row} * side + column] = value;
            }
        }

        return valid;
    }

    uint32 side;
    Array<bool> used;
    bool ready = false;
};

TEST(RadiaCardLevel_LayoutFollowsTheAspect) {
    struct Case {
        uint32 level;
        RadiaCardLevelBias bias;
        RadiaCardLevel expected;
    };
    const Case cases[] = {
        {3, {0, 0}, {3, 3, 1, 1, 8, 8}},
        {3, {0, 3}, {3, 3, 1, 1, 8, 8}},
        {6, {1, 0}, {5, 6, 1, 1, 32, 64}},
        {7, {0, 0}, {7, 7, 1, 1, 128, 128}},
        {7, {0, 4}, {7, 3, 1, 1, 128, 8}},
        {8, {0, 0}, {8, 8, 2, 2, 128, 128}},
        // 페이지가 여럿이면 짧은 축도 페이지 하나를 채운다.
        {8, {0, 2}, {8, 7, 2, 1, 128, 128}},
        {9, {3, 0}, {7, 9, 1, 4, 128, 128}},
        {11, {0, 0}, {11, 11, 16, 16, 128, 128}},
    };
    for (const Case& value : cases) {
        const RadiaCardLevel level = RadiaCardLevelOf(value.level, value.bias);
        CHECK(level == value.expected);
        CHECK(level.PageCount() == value.expected.pagesX * value.expected.pagesY);
        CHECK(level.SharesPage() == (level.pageWidth < 128 || level.pageHeight < 128));
    }

    CHECK(RadiaCardLevelBiasOf(100.0f, 100.0f) == RadiaCardLevelBias{});
    CHECK(RadiaCardLevelBiasOf(100.0f, 70.0f) == RadiaCardLevelBias{});
    CHECK(RadiaCardLevelBiasOf(100.0f, 50.0f) == (RadiaCardLevelBias{0, 1}));
    CHECK(RadiaCardLevelBiasOf(100.0f, 60.0f) == (RadiaCardLevelBias{0, 1}));
    CHECK(RadiaCardLevelBiasOf(10.0f, 85.0f) == (RadiaCardLevelBias{3, 0}));
    CHECK(RadiaCardLevelBiasOf(1.0f, 100000.0f) == (RadiaCardLevelBias{8, 0}));
    CHECK(RadiaCardLevelBiasOf(1.0f, 0.0f) == (RadiaCardLevelBias{0, 8}));
}

TEST(RadiaCardLevel_PageRectsOverlapByHalfATexel) {
    CHECK(RadiaCardPageRect(SquareLevel(5), 0) == (RadiaCardRect{0.0f, 0.0f, 1.0f, 1.0f}));
    const RadiaCardLevel level = RadiaCardLevelOf(9, RadiaCardLevelBias{0, 1});
    REQUIRE(level.pagesX == 4 && level.pagesY == 2);
    constexpr float BorderX = 0.5f / 128.0f / 4.0f;
    constexpr float BorderY = 0.5f / 128.0f / 2.0f;
    CHECK(RadiaCardPageRect(level, 0) ==
          (RadiaCardRect{0.0f, 0.0f, 0.25f + BorderX, 0.5f + BorderY}));
    CHECK(RadiaCardPageRect(level, 5) ==
          (RadiaCardRect{0.25f - BorderX, 0.5f - BorderY, 0.5f + BorderX, 1.0f}));
    CHECK(RadiaCardPageRect(level, 7) ==
          (RadiaCardRect{0.75f - BorderX, 0.5f - BorderY, 1.0f, 1.0f}));
}

TEST(RadiaPageAllocator_SharesAPageBetweenEqualSizes) {
    SystemAllocator allocator;
    RadiaPageAllocator atlas(allocator);
    // 자리가 없는 할당자다.
    CHECK(!atlas.HasSpace(SquareLevel(3), true) && !atlas.HasSpace(SquareLevel(8), false));
    REQUIRE(atlas.Reset(2));
    CHECK(atlas.FreePageCount() == 4 && atlas.PagesPerSide() == 2);
    CHECK(atlas.HasSpace(SquareLevel(8), false) && !atlas.HasSpace(SquareLevel(9), false));
    CHECK(atlas.HasSpace(SquareLevel(9), true));

    // 64 × 32는 페이지 하나에 여덟 개다.
    RadiaAtlasRect rects[9];
    for (RadiaAtlasRect& rect : rects) {
        rect = atlas.Allocate(64, 32);
    }

    CHECK(rects[0] == (RadiaAtlasRect{0, 0, 64, 32}) &&
          rects[1] == (RadiaAtlasRect{64, 0, 64, 32}));
    CHECK(rects[7] == (RadiaAtlasRect{64, 96, 64, 32}) &&
          rects[8] == (RadiaAtlasRect{128, 0, 64, 32}));
    CHECK(atlas.FreePageCount() == 2);
    // 크기가 다르면 다른 페이지다.
    CHECK(atlas.Allocate(32, 64) == (RadiaAtlasRect{0, 128, 32, 64}));
    CHECK(atlas.Allocate(128, 128) == (RadiaAtlasRect{128, 128, 128, 128}));
    CHECK(atlas.FreePageCount() == 0 && !atlas.HasSpace(SquareLevel(7), true));
    CHECK(!atlas.HasSpace(SquareLevel(3), true));
    CHECK(atlas.HasSpace(RadiaCardLevelOf(6, RadiaCardLevelBias{0, 1}), true));

    // 찬 페이지에서 놓은 칸을 다시 준다. 칸을 모두 놓은 페이지는 빈 페이지가 된다.
    atlas.Free(rects[3]);
    CHECK(atlas.Allocate(64, 32) == rects[3]);
    atlas.Free(rects[8]);
    CHECK(atlas.FreePageCount() == 1 && atlas.HasSpace(SquareLevel(7), false));
    CHECK(atlas.Allocate(8, 8) == (RadiaAtlasRect{128, 0, 8, 8}));

    REQUIRE(atlas.Reset(2));
    CHECK(atlas.FreePageCount() == 4 && atlas.Allocate(8, 8) == (RadiaAtlasRect{0, 0, 8, 8}));
}

// 무작위로 주고 놓으며 전수 표와 맞춘다: 겹치지 않고, 있는 자리는 준다.
TEST(RadiaPageAllocator_MatchesAnExhaustiveMap) {
    SystemAllocator allocator;
    constexpr uint32 Pages = 5;
    RadiaPageAllocator atlas(allocator);
    CellMap map(allocator, Pages);
    Array<RadiaAtlasRect> live(allocator);
    REQUIRE(atlas.Reset(Pages) && map.ready);
    LcgFractionStream random(7);
    uint32 refused = 0;
    for (uint32 step = 0; step < 20000; ++step) {
        // 앞의 절반은 채우고 뒤의 절반은 비우는 쪽이 많다.
        const float fill = step % 4000 < 2000 ? 0.7f : 0.3f;
        if (random.NextFraction() < fill) {
            const uint32 width = 8u << static_cast<uint32>(random.NextFraction() * 4.99f);
            const uint32 height = 8u << static_cast<uint32>(random.NextFraction() * 4.99f);
            const RadiaCardLevel level{0, 0, 1, 1, width, height};
            if (!atlas.HasSpace(level, false)) {
                ++refused;
                CHECK(atlas.FreePageCount() == 0);
                continue;
            }

            const RadiaAtlasRect rect = atlas.Allocate(width, height);
            CHECK(rect.width == width && rect.height == height);
            REQUIRE(map.Fill(rect, true));
            REQUIRE(live.TryPushBack(rect));
        } else if (!live.IsEmpty()) {
            const usize at =
                static_cast<usize>(random.NextFraction() * static_cast<float>(live.Size())) %
                live.Size();
            REQUIRE(map.Fill(live[at], false));
            atlas.Free(live[at]);
            REQUIRE(live.TryRemoveAtSwap(at));
        }
    }

    CHECK(refused > 100);
    for (const RadiaAtlasRect& rect : live) {
        REQUIRE(map.Fill(rect, false));
        atlas.Free(rect);
    }

    CHECK(atlas.FreePageCount() == Pages * Pages);
    for (uint32 page = 0; page < Pages * Pages; ++page) {
        REQUIRE(map.Fill(atlas.Allocate(128, 128), true));
    }

    CHECK(atlas.FreePageCount() == 0);
}

TEST(RadiaSettings_AtlasSizes) {
    RadiaSettings settings;
    CHECK(RadiaAtlasPagesOf(settings, 1.0f) == 32);
    // 4096 ÷ √64 = 512 texel = 네 페이지다.
    CHECK(RadiaCapturePagesOf(settings, 1.0f) == 4);
    CHECK(RadiaMaxCardResolutionOf(settings, 1.0f) == 512);
    CHECK(RadiaAtlasPagesOf(settings, 0.5f) == 16 && RadiaAtlasPagesOf(settings, 4.0f) == 64);
    // 가장 큰 카드 하나는 들어간다.
    CHECK(RadiaCapturePagesOf(settings, 0.5f) == 2);
    settings.captureFactor = 1024.0f;
    CHECK(RadiaCapturePagesOf(settings, 1.0f) == 4);
    settings.maxResolution = 2048;
    settings.atlasSize = 1024;
    CHECK(RadiaCapturePagesOf(settings, 1.0f) == 8);
    settings.fastCamera = true;
    settings.maxResolution = 512;
    CHECK(RadiaMaxCardResolutionOf(settings, 1.0f) == 256 &&
          RadiaCapturePagesOf(settings, 1.0f) == 2);
    settings.recaptureEveryFrame = true;
    CHECK(RadiaCapturePagesOf(settings, 1.0f) == 8);
    settings.atlasSize = 1;
    CHECK(RadiaAtlasPagesOf(settings, 1.0f) == 1 && RadiaCapturePagesOf(settings, 1.0f) == 1);
}

TEST(LinkedIndexList_KeepsTheOrder) {
    SystemAllocator allocator;
    LinkedIndexList list(allocator);
    CHECK(list.First() == LinkedIndexList::NoIndex && !list.Contains(0));
    list.Remove(3);
    REQUIRE(list.Reserve(6));
    for (const uint32 index : {4u, 1u, 5u, 0u}) {
        list.PushBack(index);
    }

    const auto matches = [&](Span<const uint32> expected) noexcept {
        uint32 index = list.First();
        for (const uint32 value : expected) {
            if (index != value || !list.Contains(value)) {
                return false;
            }

            index = list.Next(index);
        }

        return index == LinkedIndexList::NoIndex && list.Size() == expected.Size();
    };
    const uint32 first[] = {4, 1, 5, 0};
    CHECK(matches(first) && !list.Contains(2) && !list.Contains(100));
    // 이미 있는 것은 끝으로 간다. 가운데·앞·뒤를 뺀다.
    list.PushBack(1);
    list.PushBack(0);
    const uint32 second[] = {4, 5, 1, 0};
    CHECK(!matches(first) && matches(second));
    list.Remove(5);
    list.Remove(5);
    list.Remove(4);
    list.Remove(0);
    const uint32 third[] = {1};
    CHECK(matches(third));
    REQUIRE(list.Reserve(20));
    list.PushBack(19);
    const uint32 fourth[] = {1, 19};
    CHECK(matches(fourth));
    list.Clear();
    CHECK(matches({}) && !list.Contains(19));
}

} // namespace radia_page_allocator_tests_file
