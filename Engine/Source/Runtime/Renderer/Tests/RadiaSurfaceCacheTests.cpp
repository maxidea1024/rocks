#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/RadiaSurfaceCache.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// surface cache 자리 배정 시험이다(Docs/Design/Renderer 37.5f절 5).
using namespace rocks;
using namespace rocks::render;

namespace radia_surface_cache_tests_file {

constexpr uint64 PageTexels = uint64{RadiaPhysicalPageSize} * RadiaPhysicalPageSize;

// 갱신을 하지 않는 한도다.
RadiaCaptureBudget NoRefresh(uint32 captures = 1000) noexcept {
    RadiaCaptureBudget budget;
    budget.captures = captures;
    budget.refreshPages = 0;
    return budget;
}

struct Bench {
    explicit Bench(uint32 atlasPages = 8, uint32 capturePages = 8) noexcept
        : cache(allocator), requests(allocator) {
        ready = cache.Reset(atlasPages, capturePages).IsOk();
    }

    bool Add(uint32 count, RadiaCardLevelBias bias = {}) noexcept {
        for (uint32 card = 0; card < count; ++card) {
            if (!cache.AddCard(card, bias)) {
                return false;
            }
        }

        return true;
    }

    void Want(uint32 card, uint32 level, uint32 page = RadiaAllPages) noexcept {
        (void)requests.TryPushBack(RadiaPageRequest{card, level, page});
    }

    bool Step(const RadiaCaptureBudget& budget = NoRefresh()) noexcept {
        ++frame;
        const bool processed = cache.Process(frame, requests.View(), budget).IsOk();
        requests.Clear();
        return processed && IsConsistent();
    }

    // 헤더의 불변식과 표·목록의 일치를 전수로 본다.
    bool IsConsistent() noexcept {
        const uint32 side = cache.AtlasPages() * (RadiaPhysicalPageSize / RadiaMinAllocationSize);
        Array<bool> cells(allocator);
        Array<bool> owned(allocator);
        if (!cells.TryResize(usize{side} * side) || !owned.TryResize(cache.PageCount())) {
            return false;
        }

        uint32 mapped = 0;
        uint32 detail = 0;
        bool valid = true;
        for (uint32 card = 0; cache.HasCard(card) || card < 64; ++card) {
            if (!cache.HasCard(card)) {
                continue;
            }

            uint32 coarsest = 0;
            uint32 finest = 0;
            for (uint32 level = RadiaMinCardLevel; level <= RadiaMaxCardLevel; ++level) {
                const RadiaResidentLevel& resident = cache.Level(card, level);
                if (resident.pageCount == 0) {
                    continue;
                }

                coarsest = coarsest == 0 ? level : coarsest;
                finest = level;
                valid = valid && resident.pageCount == resident.layout.PageCount();
                uint32 levelMapped = 0;
                for (uint32 index = 0; index < resident.pageCount; ++index) {
                    const uint32 number = resident.firstPage + index;
                    if (number >= cache.PageCount() || owned[number]) {
                        return false;
                    }

                    owned[number] = true;
                    const RadiaSurfacePage& page = cache.Page(number);
                    valid = valid && page.card == card && page.level == level &&
                            page.pageInLevel == index &&
                            page.cardRect == RadiaCardPageRect(resident.layout, index);
                    valid = valid && IsSampleValid(number, resident.layout);
                    if (page.mapped) {
                        ++levelMapped;
                        valid = valid && Occupy(cells, side, page.atlas) &&
                                page.atlas.width == resident.layout.pageWidth &&
                                page.atlas.height == resident.layout.pageHeight;
                    }
                }

                mapped += levelMapped;
                if (level == coarsest) {
                    valid = valid && levelMapped == resident.pageCount;
                } else {
                    valid = valid && levelMapped > 0;
                    detail += levelMapped;
                }
            }

            valid = valid && cache.BaseLevel(card) == coarsest && cache.FinestLevel(card) == finest;
        }

        // 카드가 갖지 않은 표 칸은 비어 있다.
        for (uint32 number = 0; number < cache.PageCount(); ++number) {
            valid = valid && (owned[number] ||
                              (!cache.Page(number).mapped && cache.Page(number).sampleLevelX == 0));
        }

        return valid && mapped == cache.MappedPageCount() && detail == cache.DetailPageCount();
    }

    // 읽을 자리가 자리를 가진 같은 카드의 페이지이고, 카드 평면에서 이 페이지를 덮는가다.
    bool IsSampleValid(uint32 number, const RadiaCardLevel& layout) const noexcept {
        const RadiaSurfacePage& page = cache.Page(number);
        const RadiaSurfacePage& sample = cache.Page(page.samplePage);
        const RadiaCardLevel& other = cache.Level(sample.card, sample.level).layout;
        const float centerX = (static_cast<float>(page.pageInLevel % layout.pagesX) + 0.5f) /
                              static_cast<float>(layout.pagesX);
        const float centerY = (static_cast<float>(page.pageInLevel / layout.pagesX) + 0.5f) /
                              static_cast<float>(layout.pagesY);
        return sample.mapped && sample.card == page.card &&
               (page.mapped ? page.samplePage == number : sample.level < page.level) &&
               page.sampleX * RadiaMinAllocationSize == sample.atlas.x &&
               page.sampleY * RadiaMinAllocationSize == sample.atlas.y &&
               page.sampleLevelX == other.levelX && page.sampleLevelY == other.levelY &&
               centerX > sample.cardRect.minX && centerX < sample.cardRect.maxX &&
               centerY > sample.cardRect.minY && centerY < sample.cardRect.maxY;
    }

    static bool Occupy(Array<bool>& cells, uint32 side, const RadiaAtlasRect& rect) noexcept {
        for (uint32 y = rect.y / 8; y < (rect.y + rect.height) / 8; ++y) {
            for (uint32 x = rect.x / 8; x < (rect.x + rect.width) / 8; ++x) {
                if (x >= side || y >= side || cells[usize{y} * side + x]) {
                    return false;
                }

                cells[usize{y} * side + x] = true;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    RadiaSurfaceCache cache;
    Array<RadiaPageRequest> requests;
    uint64 frame = 0;
    bool ready = false;
};

TEST(RadiaSurfaceCache_BaseLevelOwnsEveryPage) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(2, RadiaCardLevelBias{0, 1}));
    CHECK(bench.cache.BaseLevel(0) == 0 && bench.cache.AcceptedLevel(0) == 0);
    bench.Want(0, 9);
    bench.Want(1, 5);
    REQUIRE(bench.Step());
    REQUIRE(bench.cache.Captures().Size() == 9);
    CHECK(bench.cache.BaseLevel(0) == 9 && bench.cache.AcceptedLevel(0) == 9);
    const RadiaResidentLevel& level = bench.cache.Level(0, 9);
    for (uint32 index = 0; index < 8; ++index) {
        const RadiaCapture& capture = bench.cache.Captures()[index];
        const RadiaSurfacePage& page = bench.cache.Page(level.firstPage + index);
        CHECK(capture.card == 0 && capture.page == level.firstPage + index);
        CHECK(capture.cardRect == page.cardRect && capture.target == page.atlas);
        CHECK(capture.source.width == 128 && capture.source.height == 128);
        CHECK(capture.lighting == RadiaLightingSource::None);
    }

    const RadiaCapture& small = bench.cache.Captures()[8];
    CHECK(small.card == 1 && small.target.width == 32 && small.target.height == 16);
    CHECK(small.source.width == 32 && small.source.height == 16);

    // 받아들인 단계면 아무것도 하지 않는다. 카드를 빼면 자리가 돌아온다.
    bench.Want(0, 9);
    REQUIRE(bench.Step());
    CHECK(bench.cache.Captures().IsEmpty());
    REQUIRE(bench.cache.RemoveCard(0) && bench.cache.ReleasePages(1));
    CHECK(!bench.cache.HasCard(0) && bench.cache.HasCard(1) && bench.cache.BaseLevel(1) == 0);
    CHECK(bench.cache.MappedPageCount() == 0 && bench.cache.PageCount() == 0);
    CHECK(bench.cache.Atlas().FreePageCount() == 64);
    CHECK(bench.IsConsistent());
}

TEST(RadiaSurfaceCache_ChangingTheBaseLevelKeepsTheLighting) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(1));
    for (const uint32 level : {5u, 8u, 4u, 9u, 3u}) {
        // 바꾸기 전 단계의 자리다.
        const uint32 previous = bench.cache.BaseLevel(0);
        const bool first = previous == 0;
        Array<RadiaAtlasRect> places(bench.allocator);
        for (uint32 page = 0; !first && page < bench.cache.Level(0, previous).pageCount; ++page) {
            REQUIRE(places.TryPushBack(
                bench.cache.Page(bench.cache.Level(0, previous).firstPage + page).atlas));
        }

        bench.Want(0, level);
        REQUIRE(bench.Step());
        const RadiaCardLevel layout = RadiaCardLevelOf(level, {});
        REQUIRE(bench.cache.Captures().Size() == layout.PageCount());
        REQUIRE(bench.cache.PreviousLevels().Size() == (first ? 0u : 1u));
        for (const RadiaCapture& capture : bench.cache.Captures()) {
            CHECK(capture.lighting ==
                  (first ? RadiaLightingSource::None : RadiaLightingSource::PreviousLevel));
            CHECK(capture.previousLevel == 0);
        }

        if (!first) {
            const RadiaPreviousLevel& kept = bench.cache.PreviousLevels()[0];
            CHECK(kept.firstPage == 0 && kept.layout == RadiaCardLevelOf(previous, {}));
            REQUIRE(bench.cache.PreviousPages().Size() == places.Size());
            for (usize page = 0; page < places.Size(); ++page) {
                CHECK(bench.cache.PreviousPages()[page] == places[page]);
            }
        }

        CHECK(bench.cache.BaseLevel(0) == level && bench.cache.FinestLevel(0) == level);
        CHECK(bench.cache.MappedPageCount() == layout.PageCount());
    }
}

TEST(RadiaSurfaceCache_DetailPagesFallBackToTheBase) {
    Bench bench(16);
    REQUIRE(bench.ready && bench.Add(1));
    // 늘 있는 단계가 없으면 고해상도 페이지를 두지 않는다.
    bench.Want(0, 8, 3);
    REQUIRE(bench.Step());
    CHECK(bench.cache.Captures().IsEmpty());
    bench.Want(0, 5);
    REQUIRE(bench.Step());

    bench.Want(0, 8, 3);
    bench.Want(0, 8, 3);
    bench.Want(0, 5, 0);
    bench.Want(0, 8, 4);
    bench.Want(0, 9, 5);
    REQUIRE(bench.Step());
    REQUIRE(bench.cache.Captures().Size() == 2);
    // 고해상도 페이지는 늘 있는 단계의 조명을 물려받는다.
    CHECK(bench.cache.DetailPageCount() == 2 && bench.cache.PreviousLevels().Size() == 2);
    for (const RadiaCapture& capture : bench.cache.Captures()) {
        REQUIRE(capture.lighting == RadiaLightingSource::PreviousLevel);
        const RadiaPreviousLevel& kept = bench.cache.PreviousLevels()[capture.previousLevel];
        CHECK(kept.layout == RadiaCardLevelOf(5, {}));
        CHECK(bench.cache.PreviousPages()[kept.firstPage] ==
              bench.cache.Page(bench.cache.Level(0, 5).firstPage).atlas);
    }

    const uint32 base = bench.cache.Level(0, 5).firstPage;
    const uint32 middle = bench.cache.Level(0, 8).firstPage;
    const uint32 fine = bench.cache.Level(0, 9).firstPage;
    CHECK(bench.cache.Page(middle).samplePage == base);
    CHECK(bench.cache.Page(middle + 3).samplePage == middle + 3);
    // 9단계의 (3, 3)은 8단계의 (1, 1) 안, (0, 0)은 없는 (0, 0) 안이다.
    CHECK(bench.cache.Page(fine + 15).samplePage == middle + 3);
    CHECK(bench.cache.Page(fine).samplePage == base);
    CHECK(bench.cache.Page(fine + 5).mapped);

    // 늘 있는 단계가 8로 오르면 이미 있던 페이지는 다시 찍지 않고 버려지지도 않는다.
    bench.Want(0, 8);
    REQUIRE(bench.Step());
    CHECK(bench.cache.Captures().Size() == 3 && bench.cache.BaseLevel(0) == 8);
    CHECK(bench.cache.DetailPageCount() == 1 && bench.cache.FinestLevel(0) == 9);
    // 더 고운 단계가 있어도 낮출 수 있다.
    bench.Want(0, 4);
    REQUIRE(bench.Step());
    CHECK(bench.cache.BaseLevel(0) == 4 && bench.cache.FinestLevel(0) == 9);
    CHECK(bench.cache.Level(0, 8).pageCount == 0);
    // 9보다 높은 단계가 되면 그 아래는 모두 없어진다.
    bench.Want(0, 10);
    REQUIRE(bench.Step());
    CHECK(bench.cache.BaseLevel(0) == 10 && bench.cache.MappedPageCount() == 64);
}

TEST(RadiaSurfaceCache_NewDetailPagesShareTheLightingOfAChangedBase) {
    // 같은 프레임에 처음 놓은 카드의 고해상도 페이지에는 물려받을 조명이 없다.
    Bench bench(16);
    REQUIRE(bench.ready && bench.Add(1));
    bench.Want(0, 5);
    bench.Want(0, 8, 0);
    REQUIRE(bench.Step());
    REQUIRE(bench.cache.Captures().Size() == 2);
    CHECK(bench.cache.Captures()[1].lighting == RadiaLightingSource::None);

    // 단계를 바꾼 프레임에는 바꾸기 전 단계의 것을 함께 쓴다.
    bench.Want(0, 6);
    bench.Want(0, 8, 1);
    REQUIRE(bench.Step());
    REQUIRE(bench.cache.Captures().Size() == 2 && bench.cache.PreviousLevels().Size() == 1);
    CHECK(bench.cache.PreviousLevels()[0].layout == RadiaCardLevelOf(5, {}));
    for (const RadiaCapture& capture : bench.cache.Captures()) {
        CHECK(capture.lighting == RadiaLightingSource::PreviousLevel);
        CHECK(capture.previousLevel == 0);
    }
}

TEST(RadiaSurfaceCache_FullAtlasEvictsThenLowersTheLevel) {
    Bench bench(2, 2);
    REQUIRE(bench.ready && bench.Add(3));
    bench.Want(0, 3);
    REQUIRE(bench.Step());
    for (uint32 page = 0; page < 3; ++page) {
        bench.Want(0, 8, page);
    }

    REQUIRE(bench.Step());
    CHECK(bench.cache.DetailPageCount() == 3 && bench.cache.Atlas().FreePageCount() == 0);

    // 바로 앞 프레임에 쓴 고해상도 페이지는 버리지 않는다. 8 × 8 칸만 남아 있다.
    bench.Want(1, 8);
    REQUIRE(bench.Step());
    CHECK(bench.cache.BaseLevel(1) == 3 && bench.cache.AcceptedLevel(1) == 8);
    CHECK(bench.cache.DetailPageCount() == 3);

    // 두 프레임이 지나면 버린다. 네 페이지는 여전히 없어 한 단계 낮춘다.
    bench.Want(2, 8);
    REQUIRE(bench.Step());
    CHECK(bench.cache.DetailPageCount() == 0 && bench.cache.BaseLevel(2) == 7);
    CHECK(bench.cache.AcceptedLevel(2) == 8 && bench.cache.FinestLevel(0) == 3);

    // 올리려 해도 지금 단계를 넘지 못하면 그대로 둔다.
    bench.Want(2, 9);
    REQUIRE(bench.Step());
    CHECK(bench.cache.Captures().IsEmpty() && bench.cache.BaseLevel(2) == 7);
    CHECK(bench.cache.AcceptedLevel(2) == 9);
    // 지금 단계와 같은 요청은 자리가 없어도 받아들인다.
    bench.Want(2, 7);
    REQUIRE(bench.Step());
    CHECK(bench.cache.Captures().IsEmpty() && bench.cache.AcceptedLevel(2) == 7);
}

TEST(RadiaSurfaceCache_CaptureLimits) {
    // 임시 캡처 atlas에 페이지 하나만 들어간다.
    Bench bench(8, 1);
    REQUIRE(bench.ready && bench.Add(4));
    for (const uint32 card : {0u, 1u, 2u}) {
        bench.Want(card, card == 0 ? 8 : 7);
    }

    REQUIRE(bench.Step());
    REQUIRE(bench.cache.Captures().Size() == 1);
    CHECK(bench.cache.Captures()[0].card == 1 && bench.cache.AcceptedLevel(0) == 0 &&
          bench.cache.AcceptedLevel(2) == 0);
    // 나눠 쓰는 크기는 한 페이지에 여럿 들어간다.
    bench.Want(2, 6);
    bench.Want(3, 6);
    REQUIRE(bench.Step());
    CHECK(bench.cache.Captures().Size() == 2);

    // 찍는 수 상한은 앞의 요청부터 쓴다. 한 요청의 페이지는 나누지 않는다.
    Bench limited;
    REQUIRE(limited.ready && limited.Add(3));
    limited.Want(0, 4);
    limited.Want(1, 8);
    limited.Want(2, 4);
    REQUIRE(limited.Step(NoRefresh(2)));
    CHECK(limited.cache.Captures().Size() == 5 && limited.cache.BaseLevel(2) == 0);
    limited.Want(2, 4);
    REQUIRE(limited.Step(NoRefresh(0)));
    CHECK(limited.cache.Captures().IsEmpty() && limited.cache.BaseLevel(2) == 0);
}

TEST(RadiaSurfaceCache_RefreshesTheOldestPages) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(3));
    for (const uint32 card : {2u, 0u, 1u}) {
        bench.Want(card, 7);
        REQUIRE(bench.Step());
    }

    RadiaCaptureBudget budget = NoRefresh();
    budget.refreshPages = 2;
    budget.refreshTexels = 2 * PageTexels;
    REQUIRE(bench.Step(budget));
    REQUIRE(bench.cache.Captures().Size() == 2);
    CHECK(bench.cache.Captures()[0].card == 2 && bench.cache.Captures()[1].card == 0);
    CHECK(bench.cache.Captures()[0].lighting == RadiaLightingSource::SamePlace);
    CHECK(bench.cache.PreviousLevels().IsEmpty());
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.Captures()[0].card == 1 && bench.cache.Captures()[1].card == 2);
    // texel 한도와 전체 상한이다.
    budget.refreshTexels = 2 * PageTexels - 1;
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.Captures().Size() == 1 && bench.cache.Captures()[0].card == 0);
    budget.captures = 0;
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.Captures().IsEmpty());
    // 이번 프레임에 찍은 페이지는 다시 찍지 않는다.
    budget.captures = 100;
    budget.refreshPages = 100;
    budget.refreshTexels = 100 * PageTexels;
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.Captures().Size() == 3);
}

TEST(RadiaSurfaceCache_InvalidatedPagesComeFirst) {
    Bench bench(8, 2);
    REQUIRE(bench.ready && bench.Add(3));
    bench.Want(0, 8);
    REQUIRE(bench.Step());
    bench.Want(1, 7);
    bench.Want(0, 9, 0);
    REQUIRE(bench.Step());

    bench.cache.Invalidate(1);
    bench.cache.Invalidate(0);
    bench.cache.Invalidate(1);
    bench.cache.Invalidate(2);
    CHECK(bench.cache.PendingRecaptureCount() == 6);
    RadiaCaptureBudget budget = NoRefresh();
    budget.refreshPages = 10;
    budget.refreshTexels = 10 * PageTexels;
    REQUIRE(bench.Step(budget));
    // 임시 캡처 atlas에 네 페이지가 들어간다. 나머지는 다음 프레임이다.
    REQUIRE(bench.cache.Captures().Size() == 4);
    CHECK(bench.cache.Captures()[0].card == 1 && bench.cache.Captures()[1].card == 0);
    CHECK(bench.cache.PendingRecaptureCount() == 2);
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.Captures().Size() == 4 && bench.cache.PendingRecaptureCount() == 0);

    // 기다리는 동안 자리를 잃은 페이지는 목록에서 빠진다.
    bench.cache.Invalidate(1);
    REQUIRE(bench.cache.ReleasePages(1));
    CHECK(bench.cache.PendingRecaptureCount() == 0);
}

// atlas의 내용을 잃으면 방금 찍은 페이지만 빼고 모두 다시 찍는다.
TEST(RadiaSurfaceCache_InvalidatesWhatItKept) {
    Bench bench(8, 2);
    REQUIRE(bench.ready && bench.Add(2));
    bench.Want(0, 7);
    REQUIRE(bench.Step());
    REQUIRE(bench.cache.Captures().Size() == 1);
    bench.cache.InvalidateKept();
    CHECK(bench.cache.PendingRecaptureCount() == 0);

    bench.Want(1, 7);
    REQUIRE(bench.Step());
    bench.cache.InvalidateKept();
    CHECK(bench.cache.PendingRecaptureCount() == 1);
    REQUIRE(bench.Step());
    REQUIRE(bench.cache.Captures().Size() == 1);
    CHECK(bench.cache.Captures()[0].card == 0);
}

TEST(RadiaSurfaceCache_DropsUnusedDetail) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(1));
    bench.Want(0, 4);
    REQUIRE(bench.Step());
    bench.Want(0, 8, 0);
    bench.Want(0, 8, 1);
    RadiaCaptureBudget budget = NoRefresh();
    budget.keepUnusedFrames = 3;
    REQUIRE(bench.Step(budget));
    const uint32 page = bench.cache.Level(0, 8).firstPage;
    REQUIRE(bench.Step(budget));
    bench.cache.Touch(page, bench.frame);
    // 늘 있는 페이지와 자리가 없는 페이지는 적지 않는다.
    bench.cache.Touch(bench.cache.Level(0, 4).firstPage, bench.frame);
    bench.cache.Touch(page + 2, bench.frame);
    CHECK(bench.cache.DetailPageCount() == 2);
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.DetailPageCount() == 2);
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.DetailPageCount() == 1 && bench.cache.Page(page).mapped &&
          !bench.cache.Page(page + 1).mapped);
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.DetailPageCount() == 0 && bench.cache.FinestLevel(0) == 4);
    CHECK(bench.cache.Level(0, 8).pageCount == 0);
}

// 원하지 않아도 읽는 동안은 남고, 읽지 않으면 버려진다.
TEST(RadiaSurfaceCache_KeepsReadDetail) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(1));
    bench.Want(0, 4);
    REQUIRE(bench.Step());
    bench.Want(0, 8, 0);
    bench.Want(0, 8, 1);
    RadiaCaptureBudget budget = NoRefresh();
    budget.keepUnusedFrames = 3;
    REQUIRE(bench.Step(budget));
    const uint32 page = bench.cache.Level(0, 8).firstPage;
    const uint32 base = bench.cache.Level(0, 4).firstPage;
    for (uint32 step = 0; step < 10; ++step) {
        bench.cache.MarkRead(page + 1, bench.frame);
        // 늘 있는 페이지와 자리가 없는 페이지는 적지 않는다.
        bench.cache.MarkRead(base, bench.frame);
        bench.cache.MarkRead(page + 2, bench.frame);
        REQUIRE(bench.Step(budget));
    }

    CHECK(bench.cache.DetailPageCount() == 1 && !bench.cache.Page(page).mapped &&
          bench.cache.Page(page + 1).mapped);
    CHECK(bench.cache.Page(base).readFrame == 0 && bench.cache.Page(page + 2).readFrame == 0);
    for (uint32 step = 0; step < 3; ++step) {
        REQUIRE(bench.Step(budget));
    }

    CHECK(bench.cache.DetailPageCount() == 0 && bench.cache.FinestLevel(0) == 4);
}

// 자리가 모자라면 읽기만 한 페이지를 먼저 내주고, 원한 페이지는 지킨다.
TEST(RadiaSurfaceCache_FullAtlasTakesReadDetailFirst) {
    // 늘 있는 단계가 한 자리, 고운 페이지 셋이 나머지를 채운다.
    Bench bench(2, 2);
    REQUIRE(bench.ready && bench.Add(1));
    bench.Want(0, 7);
    REQUIRE(bench.Step());
    for (uint32 page = 0; page < 3; ++page) {
        bench.Want(0, 9, page);
        REQUIRE(bench.Step());
    }

    REQUIRE(bench.cache.DetailPageCount() == 3);
    const uint32 first = bench.cache.Level(0, 9).firstPage;
    RadiaCaptureBudget budget = NoRefresh();
    budget.reuseUnusedFrames = 4;
    for (uint32 step = 0; step < 6; ++step) {
        // 0번과 2번은 원하고, 1번은 읽기만 한다.
        bench.cache.MarkRead(first + 1, bench.frame + 1);
        bench.cache.Touch(first, bench.frame + 1);
        bench.cache.Touch(first + 2, bench.frame + 1);
        REQUIRE(bench.Step(budget));
    }

    REQUIRE(bench.cache.DetailPageCount() == 3);
    bench.cache.MarkRead(first + 1, bench.frame + 1);
    bench.Want(0, 9, 5);
    REQUIRE(bench.Step(budget));
    CHECK(bench.cache.DetailPageCount() == 3 && bench.cache.Page(first + 5).mapped);
    CHECK(bench.cache.Page(first).mapped && !bench.cache.Page(first + 1).mapped &&
          bench.cache.Page(first + 2).mapped);
}

// 무작위 요청·제거·한도로 오래 돌려 불변식을 본다. 좁은 atlas라 자리가 늘 모자란다.
TEST(RadiaSurfaceCache_InvariantsHoldUnderRandomWork) {
    Bench bench(3, 3);
    REQUIRE(bench.ready);
    constexpr uint32 Cards = 40;
    LcgFractionStream random(41);
    const auto pick = [&](uint32 count) noexcept {
        return math::Min(static_cast<uint32>(random.NextFraction() * static_cast<float>(count)),
                         count - 1);
    };
    uint32 lowered = 0;
    uint32 captured = 0;
    for (uint32 step = 0; step < 3000; ++step) {
        bool requested[Cards] = {};
        for (uint32 work = 0; work < 6; ++work) {
            const uint32 card = pick(Cards);
            if (!bench.cache.HasCard(card)) {
                REQUIRE(bench.cache.AddCard(card, RadiaCardLevelBias{pick(3), 0}));
                continue;
            }

            const float action = random.NextFraction();
            if (requested[card]) {
                continue;
            }

            if (action < 0.5f) {
                requested[card] = true;
                bench.Want(card, RadiaMinCardLevel + pick(7));
            } else if (action < 0.8f) {
                const uint32 level = RadiaMinCardLevel + pick(8);
                bench.Want(card, level, pick(16));
            } else if (action < 0.9f) {
                bench.cache.Invalidate(card);
            } else if (action < 0.95f) {
                REQUIRE(bench.cache.ReleasePages(card));
            } else {
                REQUIRE(bench.cache.RemoveCard(card));
            }
        }

        // 뺀 카드의 요청은 넘기지 않는다.
        for (usize index = bench.requests.Size(); index-- > 0;) {
            if (!bench.cache.HasCard(bench.requests[index].card)) {
                REQUIRE(bench.requests.TryRemoveAt(index));
            }
        }

        if (bench.cache.PageCount() != 0) {
            bench.cache.Touch(pick(bench.cache.PageCount()), bench.frame);
            bench.cache.MarkRead(pick(bench.cache.PageCount()), bench.frame);
        }

        RadiaCaptureBudget budget;
        budget.captures = pick(12);
        budget.refreshPages = 2;
        budget.refreshTexels = PageTexels;
        budget.keepUnusedFrames = 20;
        REQUIRE(bench.Step(budget));
        captured += static_cast<uint32>(bench.cache.Captures().Size());
        for (const RadiaCapture& capture : bench.cache.Captures()) {
            CHECK(bench.cache.Page(capture.page).atlas == capture.target);
        }

        for (uint32 card = 0; card < Cards; ++card) {
            lowered += bench.cache.HasCard(card) && bench.cache.BaseLevel(card) != 0 &&
                               bench.cache.BaseLevel(card) < bench.cache.AcceptedLevel(card)
                           ? 1u
                           : 0u;
        }
    }

    CHECK(lowered > 100 && captured > 3000);
}

TEST(RadiaSurfaceCache_ResetRecoversFromAllocationFailure) {
    for (uint32 attempt = 1; attempt <= 40; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator allocator(system);
        RadiaSurfaceCache cache(allocator);
        const auto work = [&]() noexcept -> Result<void> {
            if (auto reset = cache.Reset(4, 2); !reset) {
                return reset;
            }

            if (auto added = cache.AddCard(0, {}); !added) {
                return added;
            }

            const RadiaPageRequest requests[] = {{0, 5, RadiaAllPages}, {0, 8, 2}};
            if (auto processed =
                    cache.Process(1, Span<const RadiaPageRequest>(requests, 1), NoRefresh());
                !processed) {
                return processed;
            }

            return cache.Process(2, requests, NoRefresh());
        };
        allocator.FailOnAttempt(attempt);
        const auto first = work();
        CHECK(first || first.Error() == ErrorCode::OutOfMemory);
        allocator.DisableFailure();
        REQUIRE(work());
        CHECK(cache.MappedPageCount() == 2 && cache.DetailPageCount() == 1);
        CHECK(cache.Atlas().FreePageCount() == 14);
    }
}

} // namespace radia_surface_cache_tests_file
