#include "ToolElementsTestShaper.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/CenteredHint.h>
#include <UiCore/Geometry.h>
#include <UiFramework/Text/TextLabel.h>

// 가운데 안내 글 시험이다(Docs/Design/RocksStrata 29장): 넓은 패널의 한 줄, 좁은 패널의 줄바꿈(글이
// 패널 밖으로 나가지 않음), 다시 넓어지면 한 줄, 잘못된 입력.
namespace rocks::ui {

namespace {

constexpr StringView CenteredHintTestText = "Select an item to see its details";
constexpr float CenteredHintTestHeight = 200;

// 글이 패널 안에 있고 세로로 가운데인가다.
bool IsHintInside(const TextLabel& hint, Vec2 panel) noexcept {
    const Geometry& placed = hint.GetGeometry();
    const Vec2 at = placed.render.Apply({});
    const float below = panel.y - (at.y + placed.size.y);
    bool inside = at.x >= 0 && at.x + placed.size.x <= panel.x && at.y - below < 0.01f &&
                  below - at.y < 0.01f;
    for (const auto& line : hint.Layout().Lines()) {
        inside = inside && line.width <= placed.size.x;
    }

    return inside;
}

} // namespace

TEST(ToolElements_CenteredHintWrapsInNarrowPanels) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made =
        MakeCenteredHint(allocator, shaper.Value(), Text::FromValue(CenteredHintTestText), {});
    REQUIRE(made);
    TextLabel& hint = *made.Value();
    const float textWidth =
        static_cast<float>(CenteredHintTestText.ByteCount()) * test::ToolTestGlyphAdvance;

    const Vec2 wide{textWidth * 2, CenteredHintTestHeight};
    const Vec2 narrow{textWidth * 0.6f, CenteredHintTestHeight};
    REQUIRE(ArrangeCenteredHint(hint, Geometry::Root(wide, {})));
    CHECK(hint.Layout().Lines().Size() == 1 && IsHintInside(hint, wide));
    const float oneLine = hint.GetGeometry().size.y;

    REQUIRE(ArrangeCenteredHint(hint, Geometry::Root(narrow, {})));
    CHECK(hint.Layout().Lines().Size() > 1 && IsHintInside(hint, narrow));
    CHECK(hint.GetGeometry().size.y > oneLine);

    REQUIRE(ArrangeCenteredHint(hint, Geometry::Root(wide, {})));
    CHECK(hint.Layout().Lines().Size() == 1 && hint.GetGeometry().size.y == oneLine);
}

TEST(ToolElements_CenteredHintRejectsMissingParts) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto noShaper = MakeCenteredHint(allocator, {}, Text::FromValue(CenteredHintTestText), {});
    CHECK(!noShaper && noShaper.Error() == ErrorCode::InvalidArgument);
    auto noText = MakeCenteredHint(allocator, shaper.Value(), Text(), {});
    CHECK(!noText && noText.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
