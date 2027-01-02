#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWorld/ShapedLabelPool.h>

#include "DebugTextTestSupport.h"

// 셰이핑한 레이블 저장소의 시험이다(Docs/Design/ScreenCanvas 5.1절).

namespace rocks::ui::shaped_label_pool_tests {

namespace {

using debug_text_layer_tests::LayerShaper;

struct PoolBench {
    PoolBench() noexcept : pool(allocator) {
        auto made = SharedPtr<LayerShaper>::TryMake(allocator, allocator);
        REQUIRE(made);
        shaper = made.Value();
        pool.SetTextShaper(shaper);
    }

    // 있으면 찾고 없으면 셰이핑한다.
    usize Get(StringView text, const ShapedLabelPool::Style& style) noexcept {
        const usize found = pool.Take(text, style);
        if (found != ShapedLabelPool::None) {
            return found;
        }

        const auto shaped = pool.Shape(text, style);
        return shaped ? shaped.Value() : ShapedLabelPool::None;
    }

    SystemAllocator allocator;
    SharedPtr<LayerShaper> shaper;
    ShapedLabelPool pool;
};

} // namespace

// 글과 양식이 같으면 다음 프레임에 셰이핑하지 않는다. 한 프레임에 같은 글이 둘이면 레이블도 둘이다.
TEST(ShapedLabelPool_ReusesSameTextAndStyle) {
    PoolBench bench;
    const ShapedLabelPool::Style style;
    REQUIRE(bench.pool.Begin());
    const usize first = bench.Get("a", style);
    const usize second = bench.Get("a", style);
    REQUIRE(first != ShapedLabelPool::None && second != ShapedLabelPool::None && first != second);
    CHECK(bench.pool.WasShaped(first) && bench.shaper->calls == 2);
    bench.pool.Trim();

    REQUIRE(bench.pool.Begin());
    CHECK(!bench.pool.WasStale());
    CHECK(bench.Get("a", style) == first && bench.Get("a", style) == second);
    CHECK(!bench.pool.WasShaped(first) && bench.shaper->calls == 2);
    CHECK(bench.pool.Take("a", style) == ShapedLabelPool::None);
}

// 양식의 어느 값이 달라도 다른 레이블이다.
TEST(ShapedLabelPool_SeparatesStyles) {
    PoolBench bench;
    ShapedLabelPool::Style styles[7];
    styles[1].font.size = 20.0f;
    styles[2].font.typeface = Typeface::Bold;
    styles[3].font.letterSpacing = 50;
    styles[4].font.outline.size = 2;
    styles[5].shadowOffset = 1.0f;
    styles[6].font.font.id = {1, 2};
    REQUIRE(bench.pool.Begin());
    for (const auto& style : styles) {
        REQUIRE(bench.Get("a", style) != ShapedLabelPool::None);
    }

    CHECK(bench.shaper->calls == 7 && bench.pool.LabelCount() == 7);
    bench.pool.Trim();
    REQUIRE(bench.pool.Begin());
    for (const auto& style : styles) {
        const usize slot = bench.Get("a", style);
        REQUIRE(slot != ShapedLabelPool::None);
        CHECK(!bench.pool.WasShaped(slot));
        CHECK(bench.pool.LabelAt(slot).GetText() == StringView("a"));
    }

    CHECK(bench.shaper->calls == 7);
}

// 글꼴 언어가 바뀌면 찾지 못하고 다시 셰이핑한다.
TEST(ShapedLabelPool_ReshapesWhenTheFontChanges) {
    PoolBench bench;
    REQUIRE(bench.pool.Begin());
    REQUIRE(bench.Get("a", {}) != ShapedLabelPool::None);
    bench.pool.Trim();
    ++bench.shaper->generation;
    REQUIRE(bench.pool.Begin());
    CHECK(bench.pool.WasStale() && bench.pool.Take("a", {}) == ShapedLabelPool::None);
    REQUIRE(bench.Get("a", {}) != ShapedLabelPool::None);
    CHECK(bench.shaper->calls == 2 && bench.pool.LabelCount() == 1);
}

// 실패한 글은 찾아지지 않고, 그 칸은 다음 글이 쓴다. 돌려준 칸도 다시 쓴다.
TEST(ShapedLabelPool_ReportsFailuresAndReusesSlots) {
    PoolBench bench;
    REQUIRE(bench.pool.Begin());
    CHECK(bench.pool.Shape("refused", {}).Error() == ErrorCode::Unsupported);
    CHECK(bench.pool.Take("refused", {}) == ShapedLabelPool::None);
    ShapedLabelPool::Style huge;
    huge.font.size = ShapedLabelPool::MaxFontSize * 2.0f;
    CHECK(bench.pool.Shape("a", huge).Error() == ErrorCode::InvalidArgument);
    const usize slot = bench.Get("a", {});
    REQUIRE(slot != ShapedLabelPool::None);
    CHECK(bench.pool.LabelCount() == 1);
    bench.pool.Release(slot);
    CHECK(bench.Get("b", {}) == slot);

    bench.pool.SetTextShaper({});
    CHECK(bench.pool.LabelCount() == 0);
    REQUIRE(bench.pool.Begin());
    CHECK(bench.pool.Shape("a", {}).Error() == ErrorCode::NotReady);
}

} // namespace rocks::ui::shaped_label_pool_tests
