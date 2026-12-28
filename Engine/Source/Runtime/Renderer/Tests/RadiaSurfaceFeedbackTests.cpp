#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RadiaCardLevel.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RadiaSurfaceCache.h>
#include <Renderer/RadiaSurfaceFeedback.h>
#include <Renderer/ReadbackRing.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// surface cache 되먹임의 판 시험이다(Docs/Design/Renderer 37.5l절 5): 타일과 픽셀 고르기, 칸의
// 부호, 페이지 세기.
using namespace rocks;
using namespace rocks::render;

namespace radia_surface_feedback_tests_file {

constexpr RadiaCardLevelBias SquareCard{};

struct FeedbackBench {
    FeedbackBench() noexcept : cache(allocator), board(allocator), pages(allocator) {
        ready = cache.Reset(16, 8).IsOk() && cache.AddCard(0, SquareCard).IsOk() &&
                cache.AddCard(3, SquareCard).IsOk() && cache.AddCard(5, SquareCard).IsOk();
        const RadiaPageRequest requests[] = {{0, RadiaMinCardLevel, RadiaAllPages},
                                             {3, RadiaMinCardLevel + 2, RadiaAllPages}};
        ready = ready && cache.Process(1, requests, RadiaCaptureBudget{}).IsOk();
    }

    bool Write(uint32 card, uint32 level, uint32 u, uint32 v, uint32 count = 1) noexcept {
        const uint8 element[RadiaFeedbackElementBytes] = {static_cast<uint8>(card),
                                                          static_cast<uint8>(card >> 8),
                                                          static_cast<uint8>(card >> 16),
                                                          static_cast<uint8>(level),
                                                          static_cast<uint8>(u),
                                                          static_cast<uint8>(v),
                                                          0,
                                                          0};
        for (uint32 number = 0; number < count; ++number) {
            if (!board.TryAppend(Span<const uint8>(element, RadiaFeedbackElementBytes))) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    RadiaSurfaceCache cache;
    Array<uint8> board;
    RadiaFeedbackPages pages;
    bool ready = false;
};

TEST(RadiaFeedback_TileSizeFollowsSettings) {
    RadiaSettings settings;
    CHECK(RadiaFeedbackTileSizeOf(settings) == 16);
    settings.feedback.tileSize = 9;
    CHECK(RadiaFeedbackTileSizeOf(settings) == 16);
    settings.feedback.tileSize = 0;
    CHECK(RadiaFeedbackTileSizeOf(settings) == 1);
    settings.feedback.tileSize = 100000;
    CHECK(RadiaFeedbackTileSizeOf(settings) == 256);
    settings.freeze = true;
    CHECK(RadiaFeedbackTileSizeOf(settings) == 0);
    settings.freeze = false;
    settings.feedback.enabled = false;
    CHECK(RadiaFeedbackTileSizeOf(settings) == 0);

    CHECK(RadiaFeedbackTilesOf(IntVec2(1920, 1080), 16) == IntVec2(120, 68));
    CHECK(RadiaFeedbackTilesOf(IntVec2(1, 1), 16) == IntVec2(1, 1));
    CHECK(RadiaFeedbackTilesOf(IntVec2(32, 17), 16) == IntVec2(2, 2));
}

TEST(RadiaFeedback_JitterCoversEveryPixelOnce) {
    for (const uint32 side : {1u, 2u, 8u, 16u}) {
        bool seen[256] = {};
        for (uint64 frame = 1000; frame < 1000 + uint64{side} * side; ++frame) {
            const IntVec2 pixel = RadiaFeedbackJitter(frame, side);
            REQUIRE(pixel.x >= 0 && pixel.y >= 0 && pixel.x < static_cast<int32>(side) &&
                    pixel.y < static_cast<int32>(side));
            bool& mark = seen[pixel.y * static_cast<int32>(side) + pixel.x];
            CHECK(!mark);
            mark = true;
        }
    }

    // 잇따른 두 프레임은 타일의 반만큼 떨어져 있다.
    CHECK(RadiaFeedbackJitter(0, 16) == IntVec2(0, 0));
    CHECK(RadiaFeedbackJitter(1, 16) == IntVec2(8, 0));
    CHECK(RadiaFeedbackJitter(2, 16) == IntVec2(0, 8));
}

TEST(RadiaFeedback_DecodesElements) {
    const uint8 bytes[RadiaFeedbackElementBytes] = {0x56, 0x34, 0x12, 9, 200, 17, 0, 0};
    RadiaFeedbackElement element;
    REQUIRE(DecodeRadiaFeedbackElement(bytes, element));
    CHECK(element.card == 0x123456 && element.level == 9 && element.u == 200 && element.v == 17);
    // 0으로 지운 칸은 비었다.
    const uint8 empty[RadiaFeedbackElementBytes] = {};
    CHECK(!DecodeRadiaFeedbackElement(empty, element));
}

TEST(RadiaFeedback_CountsPages) {
    FeedbackBench bench;
    REQUIRE(bench.ready);
    const RadiaCardLevel fine = RadiaCardLevelOf(RadiaMaxCardLevel, SquareCard);
    REQUIRE(fine.pagesX > 1 && fine.pagesY > 1);
    // 오른쪽 아래 끝, 왼쪽 위, 다시 오른쪽 아래다. 순서는 처음 나온 순서다.
    REQUIRE(bench.Write(3, RadiaMaxCardLevel, 255, 255, 2));
    REQUIRE(bench.Write(0, RadiaMaxCardLevel, 0, 0, 3));
    REQUIRE(bench.Write(3, RadiaMaxCardLevel, 254, 254));
    REQUIRE(bench.pages.Count(bench.board.View(), bench.cache));
    const Span<const RadiaFeedbackPage> pages = bench.pages.Pages();
    REQUIRE(pages.Size() == 2);
    CHECK(pages[0].card == 3 && pages[0].level == RadiaMaxCardLevel && pages[0].hits == 3 &&
          pages[0].page == fine.PageCount() - 1);
    CHECK(pages[1].card == 0 && pages[1].page == 0 && pages[1].hits == 3);

    // 가로와 세로가 뒤바뀌지 않는다. 다시 세면 앞의 결과가 남지 않는다.
    bench.board.Clear();
    REQUIRE(bench.Write(0, RadiaMaxCardLevel, 255, 0));
    REQUIRE(bench.Write(0, RadiaMaxCardLevel, 0, 255));
    REQUIRE(bench.pages.Count(bench.board.View(), bench.cache));
    REQUIRE(bench.pages.Pages().Size() == 2);
    CHECK(bench.pages.Pages()[0].page == fine.pagesX - 1);
    CHECK(bench.pages.Pages()[1].page == (fine.pagesY - 1) * fine.pagesX);
}

TEST(RadiaFeedback_SkipsUnusableElements) {
    FeedbackBench bench;
    REQUIRE(bench.ready);
    // 빈 칸, 없는 카드, 표 밖의 카드, 자리가 없는 카드, 늘 있는 단계 이하, 잘린 칸이다.
    REQUIRE(bench.Write(0, 0, 10, 10));
    REQUIRE(bench.Write(1, RadiaMaxCardLevel, 10, 10));
    REQUIRE(bench.Write(0xFF'FFFFu, RadiaMaxCardLevel, 10, 10));
    REQUIRE(bench.Write(5, RadiaMaxCardLevel, 10, 10));
    REQUIRE(bench.Write(3, RadiaMinCardLevel + 2, 10, 10));
    REQUIRE(bench.Write(3, RadiaMinCardLevel, 10, 10));
    REQUIRE(bench.board.TryPushBack(uint8{1}));
    REQUIRE(bench.pages.Count(bench.board.View(), bench.cache));
    CHECK(bench.pages.Pages().IsEmpty());

    // 너무 고운 단계는 가장 고운 단계로 센다.
    bench.board.Clear();
    REQUIRE(bench.Write(0, 255, 0, 0));
    REQUIRE(bench.pages.Count(bench.board.View(), bench.cache));
    REQUIRE(bench.pages.Pages().Size() == 1);
    CHECK(bench.pages.Pages()[0].level == RadiaMaxCardLevel);

    REQUIRE(bench.pages.Count(Span<const uint8>(), bench.cache));
    CHECK(bench.pages.Pages().IsEmpty());
}

// 원한 단계가 무엇이든 그 자리의 가장 고운 페이지를 읽었다고 낸다.
TEST(RadiaFeedback_ReportsReadPages) {
    FeedbackBench bench;
    REQUIRE(bench.ready);
    // 고운 페이지가 없으면 늘 있는 페이지를 읽으므로 낼 것이 없다.
    REQUIRE(bench.Write(3, RadiaMaxCardLevel, 0, 0));
    REQUIRE(bench.pages.Count(bench.board.View(), bench.cache));
    CHECK(bench.pages.ReadPages().IsEmpty() && bench.pages.Pages().Size() == 1);

    // 9단계의 첫 페이지와 11단계의 마지막 페이지만 놓는다.
    const uint32 last = RadiaCardLevelOf(RadiaMaxCardLevel, SquareCard).PageCount() - 1;
    const RadiaPageRequest requests[] = {{3, 9, 0}, {3, RadiaMaxCardLevel, last}};
    REQUIRE(bench.cache.Process(2, requests, RadiaCaptureBudget{}));
    REQUIRE(bench.cache.DetailPageCount() == 2);
    const uint32 middle = bench.cache.Level(3, 9).firstPage;
    const uint32 fine = bench.cache.Level(3, RadiaMaxCardLevel).firstPage + last;

    bench.board.Clear();
    // 늘 있는 단계를 원해도 고운 페이지를 읽는다.
    REQUIRE(bench.Write(3, RadiaMinCardLevel, 255, 255));
    // 11단계에 자리가 없으면 9단계의 것을 읽는다. 원한 것은 11단계다.
    REQUIRE(bench.Write(3, RadiaMaxCardLevel, 0, 0));
    // 둘 다 없는 자리는 늘 있는 페이지를 읽는다.
    REQUIRE(bench.Write(3, 9, 255, 0));
    // 자리가 없는 카드와 없는 카드다.
    REQUIRE(bench.Write(5, 9, 0, 0));
    REQUIRE(bench.Write(1, 9, 0, 0));
    REQUIRE(bench.pages.Count(bench.board.View(), bench.cache));
    const Span<const uint32> reads = bench.pages.ReadPages();
    REQUIRE(reads.Size() == 2);
    CHECK(reads[0] == fine && reads[1] == middle);
    REQUIRE(bench.pages.Pages().Size() == 2);
    CHECK(bench.pages.Pages()[0].level == RadiaMaxCardLevel && bench.pages.Pages()[1].level == 9);

    REQUIRE(bench.pages.Count(Span<const uint8>(), bench.cache));
    CHECK(bench.pages.ReadPages().IsEmpty());
}

TEST(RadiaFeedback_RecoversFromAllocationFailure) {
    FeedbackBench bench;
    REQUIRE(bench.ready);
    const RadiaPageRequest detail[] = {{0, RadiaMaxCardLevel, 0}};
    REQUIRE(bench.cache.Process(2, detail, RadiaCaptureBudget{}));
    for (uint32 step = 0; step < 16; ++step) {
        REQUIRE(bench.Write(0, RadiaMaxCardLevel, step * 16, step * 16));
    }

    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 8; ++attempt) {
        test::NFailAllocator allocator(bench.allocator);
        RadiaFeedbackPages pages(allocator);
        allocator.FailOnAttempt(attempt);
        if (const auto counted = pages.Count(bench.board.View(), bench.cache); !counted) {
            ++failures;
            CHECK(counted.Error() == ErrorCode::OutOfMemory && pages.Pages().IsEmpty() &&
                  pages.ReadPages().IsEmpty());
        }

        allocator.DisableFailure();
        REQUIRE(pages.Count(bench.board.View(), bench.cache));
        CHECK(!pages.Pages().IsEmpty() && pages.ReadPages().Size() == 1);
    }

    CHECK(failures >= 3);
}

TEST(RadiaFeedback_ReadbackKeepsTheSizes) {
    SizedReadbackRing state;
    // 고리를 한 바퀴 넘게 돌아도 가장 오래된 판의 크기가 나온다.
    for (usize number = 1; number <= 3 * ReadbackRingSize; ++number) {
        state.Push(graphics::ReadbackHandle{}, number * 8);
        state.Push(graphics::ReadbackHandle{}, number * 8 + 1);
        CHECK(state.OldestBytes() == number * 8);
        state.ring.PopOldest();
        CHECK(state.OldestBytes() == number * 8 + 1);
        state.ring.PopOldest();
    }
}

} // namespace radia_surface_feedback_tests_file
