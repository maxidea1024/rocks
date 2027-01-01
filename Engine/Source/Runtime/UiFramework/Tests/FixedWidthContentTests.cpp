#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollView.h>

// 폭을 모두 주는 부모가 폭을 정한 SizeBox를 재는 시험이다(Docs/Design/UiToolkit 20.19절). 내용은
// 정한 폭이 아니라 받은 폭에 놓이므로 높이도 받은 폭에서 재야 한다.
namespace fixed_width_content_tests_file {

using namespace rocks;
using namespace rocks::ui;

namespace {

constexpr float ContentArea = 4000.0f;
constexpr float FixedWidth = 50.0f;

// 넓이가 일정한 내용이다(줄을 바꾸는 글처럼 좁을수록 높다).
class FixedAreaContent final : public Element {
    ROCKS_UI_ELEMENT(FixedAreaContent, Element)

public:
    explicit FixedAreaContent(Allocator& allocator) noexcept : Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {FixedWidth, ContentArea / FixedWidth};
    }

    Vec2 MeasureForWidth(float width) noexcept override {
        return {width, ContentArea / width};
    }
};

Result<SharedPtr<Element>> MakeFixedBox(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<Element>>;
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    auto content = SharedPtr<FixedAreaContent>::TryMake(allocator, allocator);
    if (!box || !content) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    if (auto sized = box.Value()->SetWidthOverride(FixedWidth); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto added = box.Value()->TryAddChild(content.Value()); !added) {
        return Made::Failure(added.Error());
    }

    return Made::Success(Move(box.Value()));
}

// 행 하나가 폭을 정한 상자인 목록이다.
class FixedBoxRows final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return 1;
    }

    uint64 RootKey(uint32) const noexcept override {
        return 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        return MakeFixedBox(allocator);
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        return Result<void>::Success();
    }
};

} // namespace

TEST(UiFramework_ScrollViewMeasuresAFixedWidthChildAtTheWidthItGets) {
    SystemAllocator allocator;
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto box = MakeFixedBox(allocator);
    REQUIRE((scroll && box));
    ScrollView& view = *scroll.Value();
    REQUIRE(view.TryAddChild(box.Value()));
    Application app(allocator);
    app.SetRoot(scroll.Value());
    // 200에서 내용의 높이는 20이라 30에 들어간다. 정한 폭 50으로 재면 80이라 넘친다.
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 30}, {}), 1));
    CHECK(view.GetMaxScrollOffset() == 0);
    CHECK(box.Value()->GetGeometry().size == Vec2(200, 30));
    CHECK(view.MeasureForWidth(200).y == ContentArea / 200);
    // 정말 넘치면 넘친 만큼만 스크롤한다.
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 15}, {}), 1));
    const Vec2 placed = box.Value()->GetGeometry().size;
    CHECK(math::Abs(placed.y - ContentArea / placed.x) < 0.01f);
    CHECK(math::Abs(view.GetMaxScrollOffset() - (placed.y - 15)) < 0.01f);
    app.SetRoot({});
}

TEST(UiFramework_ListRowsAreAsTallAsTheirContentAtTheRowWidth) {
    SystemAllocator allocator;
    FixedBoxRows source;
    auto view = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(view);
    ListView& list = *view.Value();
    REQUIRE(list.SetRowHeight(10));
    list.SetRowHeightMode(ListRowHeightMode::Measured);
    Application app(allocator);
    app.SetRoot(view.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 100}, {}), 1));
    REQUIRE(list.RowCount() == 1);
    const Vec2 row = list.ChildAt(0)->GetGeometry().size;
    CHECK(row.x > FixedWidth && math::Abs(row.y - ContentArea / row.x) < 0.01f);
    app.SetRoot({});
}

TEST(UiFramework_SplitterMeasuresAFixedWidthChildAtItsSlot) {
    SystemAllocator allocator;
    auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto box = MakeFixedBox(allocator);
    REQUIRE((made && box));
    Splitter& split = *made.Value();
    REQUIRE(split.AddSlot(box.Value(), {.value = 1}));
    Application app(allocator);
    app.SetRoot(made.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 100}, {}), 1));
    CHECK(box.Value()->GetGeometry().size.x == 200);
    CHECK(split.MeasureForWidth(200).y == ContentArea / 200);
    app.SetRoot({});
}

} // namespace fixed_width_content_tests_file
