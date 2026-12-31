#include "../Private/Prebaked/PrebakedPagePixels.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace prebaked_page_tests_file {

// 칸을 페이지에 놓고 화소를 만드는 것이다(Docs/Design/Font 16.6·16.8절).

namespace {

using namespace rocks::prebaked_font;

struct LayoutRig {
    LayoutRig() noexcept : cells(allocator), layout(allocator) {
    }

    void Add(int32 width, int32 height, usize count = 1) noexcept {
        for (usize index = 0; index < count; ++index) {
            CHECK(cells.TryPushBack({width, height}));
        }
    }

    ErrorCode LayOut(const PageLimits& limits) noexcept {
        used = limits;
        auto done = LayOutPages(cells.View(), limits, layout, tooLarge);
        return done ? ErrorCode::None : done.Error();
    }

    // 칸끼리와 페이지 가장자리에 간격이 남고 페이지의 크기가 바른지다.
    bool KeepsPadding() const noexcept {
        for (const CellSize& page : layout.pages) {
            if (page.width != used.width || page.height % 4 != 0 || page.height < 4 ||
                page.height > used.maxHeight) {
                return false;
            }
        }

        for (usize index = 0; index < cells.Size(); ++index) {
            const CellSize& cell = cells[index];
            const CellPlace& place = layout.places[index];
            if (cell.width == 0) {
                continue;
            }

            const CellSize& page = layout.pages[static_cast<usize>(place.page)];
            if (place.x < used.paddingX || place.y < used.paddingY ||
                place.x + cell.width + used.paddingX > page.width ||
                place.y + cell.height + used.paddingY > page.height) {
                return false;
            }

            for (usize other = 0; other < index; ++other) {
                const CellSize& size = cells[other];
                const CellPlace& at = layout.places[other];
                const bool apart = size.width == 0 || at.page != place.page ||
                                   at.x + size.width + used.paddingX <= place.x ||
                                   place.x + cell.width + used.paddingX <= at.x ||
                                   at.y + size.height + used.paddingY <= place.y ||
                                   place.y + cell.height + used.paddingY <= at.y;
                if (!apart) {
                    return false;
                }
            }
        }

        return true;
    }

    SystemAllocator allocator;
    Array<CellSize> cells;
    PageLimits used;
    PageLayout layout;
    usize tooLarge = 0;
};

bool IsAt(const CellPlace& place, int32 page, int32 x, int32 y) noexcept {
    return place.page == page && place.x == x && place.y == y;
}

// 화소를 만드는 장면이다. 페이지는 하나이고 폭은 8이다.
struct PixelRig {
    PixelRig() noexcept : cells(allocator), layout(allocator), pixels(allocator) {
        CHECK(layout.pages.TryPushBack({8, 4}));
    }

    // 칸 하나를 (x, y)에 둔다. values는 여백을 넣은 크기다.
    void Add(int32 page, int32 x, int32 y, int32 width, int32 height,
             std::initializer_list<uint8> values) noexcept {
        auto cell = cells.TryEmplaceBack(allocator);
        REQUIRE(cell);
        cell.Value()->width = width;
        cell.Value()->height = height;
        for (const uint8 value : values) {
            CHECK(cell.Value()->values.TryPushBack(value));
        }

        CHECK(layout.places.TryPushBack({page, x, y}));
    }

    bool Compose(usize page = 0) noexcept {
        return ComposePage(settings, cells.View(), layout, page, pixels).IsOk();
    }

    Color At(usize x, usize y) const noexcept {
        const uint8* pixel = pixels.Data() + (y * 8 + x) * 4;
        return Color(pixel[0], pixel[1], pixel[2], pixel[3]);
    }

    SystemAllocator allocator;
    BakeSettings settings;
    Array<GlyphCell> cells;
    PageLayout layout;
    Array<uint8> pixels;
};

} // namespace

TEST(PrebakedPageLayout_Rows) {
    LayoutRig rig;
    rig.Add(4, 5);
    rig.Add(0, 0);
    rig.Add(5, 3);
    // 두 칸과 간격 셋이 폭 16에 14를 쓴다. 다음 칸은 다음 줄이고, 줄 높이는 가장 큰 칸이다.
    rig.Add(9, 2);
    REQUIRE(rig.LayOut({16, 64, 1, 2}) == ErrorCode::None);
    CHECK(IsAt(rig.layout.places[0], 0, 1, 2) && IsAt(rig.layout.places[1], 0, 0, 0) &&
          IsAt(rig.layout.places[2], 0, 6, 2) && IsAt(rig.layout.places[3], 0, 1, 9));
    // 9 + 2 + 간격 2 = 13을 4의 배수로 올린다.
    REQUIRE(rig.layout.pages.Size() == 1);
    CHECK(rig.layout.pages[0].width == 16 && rig.layout.pages[0].height == 16 &&
          rig.KeepsPadding());
}

TEST(PrebakedPageLayout_ExactFit) {
    LayoutRig rig;
    // 폭 16 = 1 + 6 + 1 + 7 + 1, 높이 8 = 1 + 6 + 1이다.
    rig.Add(6, 6);
    rig.Add(7, 6);
    REQUIRE(rig.LayOut({16, 8, 1, 1}) == ErrorCode::None);
    CHECK(rig.layout.pages.Size() == 1 && rig.layout.pages[0].height == 8 && rig.KeepsPadding());
    rig.Add(1, 1);
    REQUIRE(rig.LayOut({16, 8, 1, 1}) == ErrorCode::None);
    CHECK(rig.layout.pages.Size() == 2 && IsAt(rig.layout.places[2], 1, 1, 1) &&
          rig.layout.pages[1].height == 4 && rig.KeepsPadding());

    LayoutRig full;
    full.Add(16, 8);
    REQUIRE(full.LayOut({16, 8, 0, 0}) == ErrorCode::None);
    CHECK(full.KeepsPadding());
}

// 새 페이지의 첫 칸이 그 줄에서 가장 커도 다음 줄과 겹치지 않는다(UE의 결함).
TEST(PrebakedPageLayout_TallFirstCellOfAPage) {
    LayoutRig rig;
    rig.Add(10, 5);
    rig.Add(10, 9);
    rig.Add(3, 2);
    rig.Add(10, 3);
    REQUIRE(rig.LayOut({16, 16, 1, 1}) == ErrorCode::None);
    CHECK(rig.layout.pages.Size() == 2 && IsAt(rig.layout.places[1], 1, 1, 1) &&
          IsAt(rig.layout.places[2], 1, 12, 1) && IsAt(rig.layout.places[3], 1, 1, 11) &&
          rig.KeepsPadding());
}

// 크기가 여러 가지인 칸을 놓아도 간격이 남고, 두 번 놓아도 같다.
TEST(PrebakedPageLayout_ManySizes) {
    LayoutRig rig;
    uint32 state = 12345;
    const auto next = [&](uint32 limit) noexcept {
        state = state * 1664525u + 1013904223u;
        return static_cast<int32>((state >> 16) % limit);
    };
    for (usize index = 0; index < 400; ++index) {
        rig.Add(next(20), next(20));
    }

    // 폭이나 높이 하나만 0인 칸은 임포터가 만들지 않는다.
    for (CellSize& cell : rig.cells) {
        cell = cell.width == 0 || cell.height == 0 ? CellSize{} : cell;
    }

    const PageLimits limits{128, 100, 2, 3};
    REQUIRE(rig.LayOut(limits) == ErrorCode::None);
    CHECK(rig.layout.pages.Size() > 2 && rig.KeepsPadding());
    PageLayout again(rig.allocator);
    REQUIRE(LayOutPages(rig.cells.View(), limits, again, rig.tooLarge));
    for (usize index = 0; index < rig.cells.Size(); ++index) {
        const CellPlace& place = again.places[index];
        CHECK(IsAt(rig.layout.places[index], place.page, place.x, place.y));
    }
}

TEST(PrebakedPageLayout_Refusals) {
    // 간격을 더해 페이지보다 큰 칸이다.
    for (const CellSize& size : {CellSize{15, 1}, CellSize{1, 15}}) {
        LayoutRig rig;
        rig.Add(14, 14);
        rig.Add(size.width, size.height);
        CHECK(rig.LayOut({16, 16, 1, 1}) == ErrorCode::InvalidArgument && rig.tooLarge == 1);
    }

    LayoutRig pages;
    pages.Add(16, 16, MaxPages);
    REQUIRE(pages.LayOut({16, 16, 0, 0}) == ErrorCode::None);
    CHECK(pages.layout.pages.Size() == MaxPages && pages.layout.places.Last().page == 255);
    pages.Add(16, 16);
    CHECK(pages.LayOut({16, 16, 0, 0}) == ErrorCode::CapacityExceeded);

    // 화소의 합이다. 8192 × 8192의 네 페이지가 꼭 256M이다.
    LayoutRig pixels;
    pixels.Add(8192, 8192, 4);
    REQUIRE(pixels.LayOut({8192, 8192, 0, 0}) == ErrorCode::None);
    pixels.Add(1, 1);
    CHECK(pixels.LayOut({8192, 8192, 0, 0}) == ErrorCode::CapacityExceeded);
}

TEST(PrebakedPagePixels_Colors) {
    PixelRig rig;
    rig.settings.color = LinearColor::FromSRGB(Color(255, 0, 127, 64));
    rig.Add(0, 1, 1, 2, 1, {255, 64});
    rig.Add(0, 0, 0, 0, 0, {});
    rig.Add(1, 5, 1, 1, 1, {200});
    REQUIRE(rig.Compose());
    CHECK(rig.pixels.Size() == 8 * 4 * 4);
    // 색은 sRGB이고 알파는 마스크다. 색의 알파는 쓰지 않는다. 덮이지 않은 화소도 색은 같다.
    CHECK(rig.At(1, 1) == Color(255, 0, 127, 255) && rig.At(2, 1) == Color(255, 0, 127, 64) &&
          rig.At(0, 0) == Color(255, 0, 127, 0));
    // 다른 페이지의 칸은 그리지 않는다.
    CHECK(rig.At(5, 1).a == 0);

    rig.settings.alphaOnly = true;
    REQUIRE(rig.Compose());
    CHECK(rig.At(1, 1) == Color(255, 255, 255, 255) && rig.At(2, 1) == Color(255, 255, 255, 64) &&
          rig.At(7, 3) == Color(255, 255, 255, 0));
}

// 글자를 (1, 1) 옮긴 검정 위에 글자를 덮는다.
TEST(PrebakedPagePixels_Shadow) {
    PixelRig rig;
    rig.settings.dropShadow = true;
    rig.settings.color = LinearColor(1.0f, 1.0f, 1.0f, 1.0f);
    // 가운데 줄의 글자가 둘 이어진다. 칸은 그림자만큼 넓다.
    rig.Add(0, 1, 1, 3, 2, {255, 51, 0, 0, 0, 0});
    REQUIRE(rig.Compose());
    CHECK(rig.At(1, 1) == Color(255, 255, 255, 255) && rig.At(2, 1) == Color(255, 255, 255, 51));
    // (2, 2)는 첫 화소의 그림자, (3, 2)는 둘째 화소의 그림자다.
    CHECK(rig.At(2, 2) == Color(0, 0, 0, 255) && rig.At(3, 2) == Color(0, 0, 0, 51));
    // 알파가 0인 화소는 이웃의 색을 알파로 가중한 것이다. (0, 0)의 이웃은 흰 글자뿐이다. (3, 3)의
    // 이웃은 검은 그림자뿐이고, (7, 0)은 이웃이 없어 글자의 색이다.
    CHECK(rig.At(0, 0) == Color(255, 255, 255, 0) && rig.At(3, 3) == Color(0, 0, 0, 0) &&
          rig.At(7, 0) == Color(255, 255, 255, 0));

    // 글자와 그림자가 겹친 화소다. c = 51/255 = 0.2, s = 1이면 알파는 1, 색은 선형 0.2다.
    PixelRig over;
    over.settings.dropShadow = true;
    over.Add(0, 0, 0, 3, 3, {255, 0, 0, 0, 51, 0, 0, 0, 0});
    REQUIRE(over.Compose());
    const uint8 gray = LinearColor(0.2f, 0.2f, 0.2f).ToSRGB().r;
    CHECK(over.At(1, 1) == Color(gray, gray, gray, 255) && over.At(2, 2) == Color(0, 0, 0, 51));
}

// 거리장의 여백은 칸 밖에 적힌다.
TEST(PrebakedPagePixels_Margins) {
    PixelRig rig;
    rig.settings.alphaOnly = true;
    rig.settings.marginX = 2;
    rig.settings.marginY = 1;
    rig.Add(0, 3, 1, 1, 1, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15});
    REQUIRE(rig.Compose());
    CHECK(rig.At(1, 0).a == 1 && rig.At(5, 0).a == 5 && rig.At(3, 1).a == 8 &&
          rig.At(5, 2).a == 15 && rig.At(0, 0).a == 0 && rig.At(6, 1).a == 0 &&
          rig.At(3, 3).a == 0);
}

TEST(PrebakedPage_AllocationFailures) {
    PixelRig rig;
    rig.Add(0, 1, 1, 2, 1, {255, 64});
    const CellSize sizes[] = {{2, 1}, {3, 3}};
    test::NFailAllocator failing(rig.allocator);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished; ++attempt) {
        PageLayout layout(failing);
        Array<uint8> pixels(failing);
        usize tooLarge = 0;
        failing.FailOnAttempt(attempt);
        auto done = LayOutPages(sizes, {8, 8, 1, 1}, layout, tooLarge);
        if (done) {
            done = ComposePage(rig.settings, rig.cells.View(), rig.layout, 0, pixels);
        }

        finished = done.IsOk();
        failing.DisableFailure();
        CHECK(finished || done.Error() == ErrorCode::OutOfMemory);
        failures += finished ? 0 : 1;
    }

    CHECK(failures > 0);
}

} // namespace prebaked_page_tests_file
