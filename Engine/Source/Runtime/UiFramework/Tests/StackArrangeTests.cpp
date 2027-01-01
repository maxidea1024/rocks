#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/RolloutBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Text/TextLabel.h>

// 쌓기와 접는 영역이 자식을 놓을 폭에서 높이를 재는지의 시험이다(Docs/Design/UiToolkit 20.19절):
// 첫 프레임의 높이, 바뀌지 않은 자식을 다시 재지 않는 것, 측정 요청이 멎는 것, 폭이 다시 넓어진 글.
namespace rocks::ui {

namespace stack_arrange_tests_file {

namespace {

constexpr float ContentArea = 1000;
constexpr float LineHeight = 12;
// 한 줄이면 330이고, 폭 300에서는 240과 90의 두 줄이다.
constexpr float OneLineWidth = 330;
constexpr text::TextCluster TextLetters[] = {{.byteEnd = 1, .advance = 120},
                                             {.byteEnd = 2, .advance = 120, .breakAfter = true},
                                             {.byteEnd = 3, .advance = 90}};
constexpr Vec2 WrappingDesired{100, 30};
constexpr Vec2 LineSize{40, 10};

// 폭이 넓을수록 낮아지는 요소다(줄을 바꾸는 글이나 칩 줄과 같다). 원하는 크기는 폭을 모를 때의
// 것이라 놓일 폭의 높이와 다르다.
class WrappingPart final : public Element {
public:
    using Element::Element;

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return WrappingDesired;
    }

    Vec2 MeasureForWidth(float width) noexcept override {
        ++measured;
        const float line = math::Min(width, longestLine);
        return {line, area / math::Max(1.0f, line)};
    }

    float area = ContentArea;
    float longestLine = ContentArea;
    uint32 measured = 0;
};

class LinePart final : public Element {
public:
    using Element::Element;

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return LineSize;
    }
};

// 폭을 재서 높이를 주는 부모다(스크롤 창과 같다).
class HeightGivingHost final : public Element {
public:
    using Element::Element;

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return ChildAt(0)->GetDesiredSize();
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        Element* child = ChildAt(0);
        const Vec2 size{geometry.size.x, child->MeasureForWidth(geometry.size.x).y};
        return child->ArrangeIfNeeded(geometry.MakeChild(size, AffineTransform2D{}, {}, {}));
    }
};

// 자동으로 줄을 바꾸는 글이다.
SharedPtr<TextLabel> MakeWrappingText(Allocator& allocator,
                                      text::TextAlignment alignment) noexcept {
    auto made = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    const bool ready = made &&
                       made.Value()->SetShapedText("ABC", TextLetters, {}, LineHeight, false) &&
                       made.Value()->SetLayoutOptions(0, alignment, true);
    CHECK(ready);
    return ready ? Move(made.Value()) : SharedPtr<TextLabel>{};
}

// 같은 폭으로 몇 프레임 배치한다. 첫 프레임 뒤에 남은 요청이 멎어야 참이다.
bool SettleAt(Application& app, float width) noexcept {
    constexpr uint32 SettleFrames = 4;
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        if (!app.PrepareLayout(Geometry::Root({width, 400}, {}), 1)) {
            return false;
        }
    }

    return !app.HasPendingLayout();
}

struct StackBench {
    explicit StackBench(StackDirection direction) noexcept {
        auto madeHost = SharedPtr<HeightGivingHost>::TryMake(allocator, allocator);
        auto madeStack = SharedPtr<StackPanel>::TryMake(allocator, allocator, direction);
        auto madeWrapping = SharedPtr<WrappingPart>::TryMake(allocator, allocator);
        auto madeLine = SharedPtr<LinePart>::TryMake(allocator, allocator);
        if (madeHost && madeStack && madeWrapping && madeLine) {
            host = Move(madeHost.Value());
            stack = Move(madeStack.Value());
            wrapping = Move(madeWrapping.Value());
            line = Move(madeLine.Value());
        }
    }

    ~StackBench() noexcept {
        app.Shutdown();
    }

    bool Build(const StackSlot& slot) noexcept {
        if (!line || !host->TryAddChild(stack) || !stack->TryAddSlot(wrapping, slot) ||
            !stack->TryAddSlot(line, Auto)) {
            return false;
        }

        app.SetRoot(host);
        return true;
    }

    bool Layout(float width) noexcept {
        return app.PrepareLayout(Geometry::Root({width, 400}, {}), 1).IsOk();
    }

    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<HeightGivingHost> host;
    SharedPtr<StackPanel> stack;
    SharedPtr<WrappingPart> wrapping;
    SharedPtr<LinePart> line;
};

} // namespace

// 잰 높이와 놓는 높이가 첫 프레임부터 같다. 다음 줄이 밀리거나 잘리지 않는다.
TEST(UiFramework_VerticalStackPlacesChildrenByTheirHeightAtItsWidth) {
    StackBench bench(StackDirection::Vertical);
    REQUIRE(bench.Build(Auto));
    REQUIRE(bench.Layout(200));
    CHECK(bench.wrapping->GetGeometry().size == Vec2(200, 5));
    CHECK(bench.line->GetGeometry().layout.Apply({}) == Vec2(0, 5));
    CHECK(bench.stack->GetGeometry().size == Vec2(200, 15));

    // 폭이 바뀐 프레임에도 그 폭의 높이다.
    REQUIRE(bench.Layout(50));
    CHECK(bench.wrapping->GetGeometry().size == Vec2(50, 20));
    CHECK(bench.line->GetGeometry().layout.Apply({}) == Vec2(0, 20));
}

// 칸의 교차 여백과 자식 slot의 여백은 재는 폭에서 뺀다. 늘리지 않는 칸은 그 폭에서 잰 내용의 폭만
// 받는다.
TEST(UiFramework_VerticalStackMeasuresTheWidthItGives) {
    StackBench bench(StackDirection::Vertical);
    REQUIRE(bench.Build({.crossBefore = 30, .crossAfter = 10}));
    REQUIRE(bench.wrapping->SetSlotPlacement({.padding = {5, 2, 5, 3}}));
    REQUIRE(bench.Layout(250));
    CHECK(bench.wrapping->GetGeometry().size == Vec2(200, 5));
    CHECK(bench.line->GetGeometry().layout.Apply({}) == Vec2(0, 10));

    REQUIRE(bench.wrapping->SetSlotPlacement({}));
    bench.wrapping->longestLine = WrappingDesired.x;
    REQUIRE(bench.stack->SetSlotLayout(*bench.wrapping, {.alignment = StackAlignment::Start}));
    REQUIRE(bench.Layout(250));
    CHECK(bench.wrapping->GetGeometry().size == Vec2(WrappingDesired.x, 10));
    // 내용의 폭보다 좁으면 칸의 폭에서 잰다.
    REQUIRE(bench.Layout(50));
    CHECK(bench.wrapping->GetGeometry().size == Vec2(50, 20));
}

// 가로 쌓기에서 늘어나는 칸을 세로로 가운데에 놓을 때도 나눠 받은 폭의 높이를 쓴다.
TEST(UiFramework_HorizontalStackCentersFillChildrenByTheirHeightAtTheirShare) {
    SystemAllocator allocator;
    Application app(allocator);
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Horizontal);
    auto wrapping = SharedPtr<WrappingPart>::TryMake(allocator, allocator);
    auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
    REQUIRE(stack && wrapping && line);
    REQUIRE(stack.Value()->TryAddSlot(
        wrapping.Value(), {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center}));
    REQUIRE(stack.Value()->TryAddSlot(line.Value(), Auto));
    app.SetRoot(stack.Value());
    REQUIRE(app.PrepareLayout(Geometry::Root({240, 100}, {}), 1));
    CHECK(wrapping.Value()->GetGeometry().size == Vec2(200, 5));
    CHECK(wrapping.Value()->GetGeometry().layout.Apply({}) == Vec2(0, 47.5f));
    app.Shutdown();
}

// 배치가 깨끗한 자식은 형제가 바뀌어도 다시 재지 않는다. 자기가 바뀌거나 폭이 바뀌면 다시 잰다.
TEST(UiFramework_StackDoesNotMeasureUnchangedChildrenAgain) {
    SystemAllocator allocator;
    Application app(allocator);
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto wrapping = SharedPtr<WrappingPart>::TryMake(allocator, allocator);
    auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
    REQUIRE(stack && wrapping && line && stack.Value()->TryAddSlot(wrapping.Value(), Auto) &&
            stack.Value()->TryAddSlot(line.Value(), Auto));
    app.SetRoot(stack.Value());
    const Geometry window = Geometry::Root({200, 400}, {});
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(wrapping.Value()->measured == 1);
    line.Value()->InvalidateLayout();
    REQUIRE(app.PrepareLayout(window, 1));
    stack.Value()->InvalidateArrangement();
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(wrapping.Value()->measured == 1);
    wrapping.Value()->InvalidateLayout();
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(wrapping.Value()->measured == 2);
    REQUIRE(app.PrepareLayout(Geometry::Root({100, 400}, {}), 1));
    CHECK(wrapping.Value()->measured == 3);

    // 남는 공간만 받는 칸은 내용의 높이를 쓰지 않으므로 재지 않는다.
    REQUIRE(stack.Value()->SetSlotLayout(*wrapping.Value(), Fill(1)));
    wrapping.Value()->InvalidateLayout();
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(wrapping.Value()->measured == 3);
    CHECK(wrapping.Value()->GetGeometry().size == Vec2(200, 390));
    app.Shutdown();
}

// 펼치는 중의 높이는 놓일 폭에서 잰 높이에 배율을 곱한 것이고, 자식은 그 폭의 온 높이로 놓인다.
TEST(UiFramework_RolloutScalesTheHeightAtItsWidth) {
    SystemAllocator allocator;
    Application app(allocator);
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto rollout = SharedPtr<RolloutBox>::TryMake(allocator, allocator);
    auto wrapping = SharedPtr<WrappingPart>::TryMake(allocator, allocator);
    auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
    REQUIRE(stack && rollout && wrapping && line && rollout.Value()->TryAddChild(wrapping.Value()));
    REQUIRE(stack.Value()->TryAddSlot(rollout.Value(), Auto));
    REQUIRE(stack.Value()->TryAddSlot(line.Value(), Auto));
    rollout.Value()->SetScale(0.5f);
    app.SetRoot(stack.Value());
    const Geometry window = Geometry::Root({50, 400}, {});
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(rollout.Value()->GetGeometry().size == Vec2(50, 10));
    CHECK(wrapping.Value()->GetGeometry().size == Vec2(50, 20));
    CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, 10));

    rollout.Value()->SetScale(1);
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(rollout.Value()->GetGeometry().size == Vec2(50, 20));
    CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, 20));
    wrapping.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, 0));
    app.Shutdown();
}

// 선택한 페이지의 높이만 쓴다.
TEST(UiFramework_SwitcherMeasuresTheActivePageAtItsWidth) {
    SystemAllocator allocator;
    Application app(allocator);
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto pages = SharedPtr<Switcher>::TryMake(allocator, allocator);
    auto wrapping = SharedPtr<WrappingPart>::TryMake(allocator, allocator);
    auto page = SharedPtr<LinePart>::TryMake(allocator, allocator);
    auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
    REQUIRE(stack && pages && wrapping && page && line);
    REQUIRE(pages.Value()->TryAddChild(wrapping.Value()));
    REQUIRE(pages.Value()->TryAddChild(page.Value()));
    REQUIRE(stack.Value()->TryAddSlot(pages.Value(), Auto));
    REQUIRE(stack.Value()->TryAddSlot(line.Value(), Auto));
    app.SetRoot(stack.Value());
    const Geometry window = Geometry::Root({200, 400}, {});
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(wrapping.Value()->GetGeometry().size == Vec2(200, 5));
    CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, 5));

    REQUIRE(pages.Value()->SetActiveIndex(1));
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, LineSize.y));
    CHECK(wrapping.Value()->measured == 1);
    app.Shutdown();
}

// 접는 영역의 본문은 영역의 폭에서 여백을 뺀 폭에서 잰다. 최대 높이는 그대로 자른다.
TEST(UiFramework_ExpandableAreaMeasuresItsBodyAtItsWidth) {
    constexpr float MaxHeight = 30;
    for (const float maxHeight : {0.0f, MaxHeight}) {
        SystemAllocator allocator;
        Application app(allocator);
        auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
        auto area = SharedPtr<ExpandableArea>::TryMake(allocator, allocator, nullptr);
        auto wrapping = SharedPtr<WrappingPart>::TryMake(allocator, allocator);
        auto title = SharedPtr<LinePart>::TryMake(allocator, allocator);
        auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
        REQUIRE(stack && area && wrapping && title && line);
        REQUIRE(area.Value()->Initialize({.header = title.Value(),
                                          .body = wrapping.Value(),
                                          .animate = false,
                                          .maxHeight = maxHeight}));
        REQUIRE(stack.Value()->TryAddSlot(area.Value(), Auto));
        REQUIRE(stack.Value()->TryAddSlot(line.Value(), Auto));
        app.SetRoot(stack.Value());
        const Vec4 padding = area.Value()->GetStyle().bodyPadding;
        const float bodyWidth = 50;
        const Geometry window = Geometry::Root({bodyWidth + padding.x + padding.z, 400}, {});
        REQUIRE(app.PrepareLayout(window, 1));
        CHECK(wrapping.Value()->GetGeometry().size == Vec2(bodyWidth, ContentArea / bodyWidth));
        const float head = area.Value()->HeaderButton()->GetGeometry().size.y;
        const float body = ContentArea / bodyWidth + padding.y + padding.w;
        const float height = maxHeight > 0 ? math::Min(maxHeight, head + body) : head + body;
        CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, height));

        area.Value()->SetExpanded(false);
        REQUIRE(app.PrepareLayout(window, 1));
        CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, head));
        app.Shutdown();
    }
}

// 배치하면서 글을 다시 나눠도 몇 프레임 안에 요청이 멎고, 첫 프레임에 이미 제자리다.
TEST(UiFramework_VerticalStackSettlesWithWrappingText) {
    SystemAllocator allocator;
    Application app(allocator);
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
    const SharedPtr<TextLabel> made = MakeWrappingText(allocator, text::TextAlignment::Left);
    REQUIRE(stack && made && line);
    TextLabel& label = *made;
    REQUIRE(stack.Value()->TryAddSlot(made, Auto));
    REQUIRE(stack.Value()->TryAddSlot(line.Value(), Auto));
    app.SetRoot(stack.Value());
    for (const StackAlignment alignment : {StackAlignment::Fill, StackAlignment::Start}) {
        REQUIRE(stack.Value()->SetSlotLayout(label, {.alignment = alignment}));
        for (const float width : {300.0f, 400.0f, 300.0f}) {
            const Geometry window = Geometry::Root({width, 400}, {});
            constexpr uint32 SettleFrames = 4;
            for (uint32 frame = 0; frame < SettleFrames; ++frame) {
                REQUIRE(app.PrepareLayout(window, 1));
                // 글이 놓인 폭에서 차지한 높이 바로 아래가 다음 줄이다.
                CHECK(line.Value()->GetGeometry().layout.Apply({}).y ==
                      label.MeasureText(label.GetGeometry().size.x).y);
            }

            CHECK(!app.HasPendingLayout());
        }
    }

    app.Shutdown();
}

// 안쪽 칸이 글을 늘리지 않아도 바깥이 잰 높이와 글의 높이가 같다. 폭이 넓어지면 글도 다시 넓어지고,
// 배치는 몇 프레임 안에 멎는다.
TEST(UiFramework_NestedStackSettlesWithTextThatIsNotStretched) {
    for (const StackAlignment alignment : {StackAlignment::Start, StackAlignment::Center}) {
        SystemAllocator allocator;
        Application app(allocator);
        auto outer = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
        auto inner = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
        auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
        const SharedPtr<TextLabel> stacked = MakeWrappingText(allocator, text::TextAlignment::Left);
        const SharedPtr<TextLabel> framed = MakeWrappingText(allocator, text::TextAlignment::Left);
        REQUIRE(outer && inner && frame && line && stacked && framed);
        REQUIRE(inner.Value()->TryAddSlot(stacked, {.alignment = alignment}));
        REQUIRE(frame.Value()->TryAddChild(framed));
        frame.Value()->SetContentAlignment(alignment, StackAlignment::Fill);
        REQUIRE(outer.Value()->TryAddSlot(inner.Value(), Auto));
        REQUIRE(outer.Value()->TryAddSlot(frame.Value(), Auto));
        REQUIRE(outer.Value()->TryAddSlot(line.Value(), Auto));
        app.SetRoot(outer.Value());
        for (const float width : {300.0f, 400.0f, 300.0f}) {
            REQUIRE(app.PrepareLayout(Geometry::Root({width, 400}, {}), 1));
            const Vec2 expected =
                width > OneLineWidth ? Vec2(OneLineWidth, LineHeight) : Vec2(240, 2 * LineHeight);
            CHECK(stacked->GetGeometry().size == expected);
            CHECK(framed->GetGeometry().size == expected);
            CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, 2 * expected.y));
            CHECK(SettleAt(app, width));
            CHECK(stacked->GetGeometry().size == expected);
            CHECK(framed->GetGeometry().size == expected);
            CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, 2 * expected.y));
        }

        app.Shutdown();
    }
}

// 폭을 정한 상자를 늘려 놓으면 내용도 늘어난 폭을 받으므로 그 폭의 높이다. 늘리지 않으면 정한
// 폭이다.
TEST(UiFramework_SizeBoxIsAsTallAsItsTextAtTheWidthItGets) {
    constexpr float BoxWidth = 300;
    SystemAllocator allocator;
    Application app(allocator);
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
    const SharedPtr<TextLabel> label = MakeWrappingText(allocator, text::TextAlignment::Left);
    REQUIRE(stack && box && line && label && box.Value()->TryAddChild(label));
    REQUIRE(box.Value()->SetWidthOverride(BoxWidth));
    REQUIRE(stack.Value()->TryAddSlot(box.Value(), Auto));
    REQUIRE(stack.Value()->TryAddSlot(line.Value(), Auto));
    app.SetRoot(stack.Value());
    CHECK(SettleAt(app, 600));
    CHECK(label->GetGeometry().size == Vec2(600, LineHeight));
    CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, LineHeight));

    REQUIRE(stack.Value()->SetSlotLayout(*box.Value(), {.alignment = StackAlignment::Start}));
    CHECK(SettleAt(app, 600));
    CHECK(label->GetGeometry().size == Vec2(BoxWidth, 2 * LineHeight));
    CHECK(line.Value()->GetGeometry().layout.Apply({}) == Vec2(0, 2 * LineHeight));
    app.Shutdown();
}

// 재지 않고 놓은 동안 내용이 바뀌면 앞에서 잰 높이를 쓰지 않는다.
TEST(UiFramework_StackForgetsAMeasurementWhenTheContentChanges) {
    StackBench bench(StackDirection::Vertical);
    REQUIRE(bench.Build(Auto));
    REQUIRE(bench.Layout(200));
    REQUIRE(bench.stack->SetSlotLayout(*bench.wrapping, Fill(1)));
    REQUIRE(bench.Layout(200));
    bench.wrapping->area = 2 * ContentArea;
    bench.wrapping->InvalidateLayout();
    REQUIRE(bench.Layout(200));
    REQUIRE(bench.stack->SetSlotLayout(*bench.wrapping, Auto));
    REQUIRE(bench.Layout(200));
    CHECK(bench.wrapping->GetGeometry().size == Vec2(200, 10));
}

// 안쪽 쌓기에서 형제만 바뀌면 손대지 않은 자식은 어느 층에서도 다시 재지 않는다.
TEST(UiFramework_NestedStackDoesNotMeasureUnchangedChildrenAgain) {
    SystemAllocator allocator;
    Application app(allocator);
    auto outer = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto inner = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto wrapping = SharedPtr<WrappingPart>::TryMake(allocator, allocator);
    auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
    REQUIRE(outer && inner && wrapping && line);
    REQUIRE(inner.Value()->TryAddSlot(wrapping.Value(), Auto));
    REQUIRE(inner.Value()->TryAddSlot(line.Value(), Auto));
    REQUIRE(outer.Value()->TryAddSlot(inner.Value(), Auto));
    app.SetRoot(outer.Value());
    const Geometry window = Geometry::Root({200, 400}, {});
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(wrapping.Value()->measured == 1);
    line.Value()->InvalidateLayout();
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(wrapping.Value()->measured == 1);
    app.Shutdown();
}

// 부모가 더 넓은 폭으로 재도 가운데에 맞춘 글의 줄은 놓인 상자 안에 남는다.
TEST(UiFramework_MeasuringDoesNotMoveCenteredText) {
    SystemAllocator allocator;
    Application app(allocator);
    auto outer = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto inner = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto line = SharedPtr<LinePart>::TryMake(allocator, allocator);
    const SharedPtr<TextLabel> label = MakeWrappingText(allocator, text::TextAlignment::Center);
    REQUIRE(outer && inner && line && label);
    REQUIRE(inner.Value()->TryAddSlot(label, {.alignment = StackAlignment::Start}));
    REQUIRE(inner.Value()->TryAddSlot(line.Value(), Auto));
    REQUIRE(outer.Value()->TryAddSlot(inner.Value(), Auto));
    app.SetRoot(outer.Value());
    CHECK(SettleAt(app, 300));
    REQUIRE(label->Layout().Lines().Size() == 2);
    CHECK(label->Layout().Lines()[0].x == 0 && label->Layout().Lines()[1].x == 75);
    line.Value()->InvalidateLayout();
    CHECK(SettleAt(app, 300));
    CHECK(label->Layout().Lines()[0].x == 0 && label->Layout().Lines()[1].x == 75);
    (void)label->MeasureForWidth(1000);
    REQUIRE(label->Layout().Lines().Size() == 2);
    app.Shutdown();
}

// 원하는 폭에 놓인 글은 여백을 더하고 빼는 반올림 때문에 한 번 더 나뉘지 않는다.
TEST(UiFramework_TextFitsInItsOwnDesiredWidth) {
    const float scales[] = {1.1f, 1.3f, 1.7f, 2.3f};
    for (const float scale : scales) {
        SystemAllocator allocator;
        Application app(allocator);
        auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
        auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto made = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        REQUIRE(stack && frame && made);
        const text::TextCluster letters[] = {
            {.byteEnd = 1, .advance = 41 / scale},
            {.byteEnd = 2, .advance = 53 / scale, .breakAfter = true},
            {.byteEnd = 3, .advance = 67 / scale}};
        REQUIRE(made.Value()->SetShapedText("ABC", letters, {}, LineHeight, false));
        REQUIRE(made.Value()->SetLayoutOptions(0, text::TextAlignment::Left, true));
        REQUIRE(frame.Value()->SetPadding({5.3f / scale, 0, 7.9f / scale, 0}));
        REQUIRE(frame.Value()->TryAddChild(made.Value()));
        REQUIRE(stack.Value()->TryAddSlot(frame.Value(), {.alignment = StackAlignment::Start}));
        app.SetRoot(stack.Value());
        CHECK(SettleAt(app, 500));
        CHECK(made.Value()->Layout().Lines().Size() == 1);
        app.Shutdown();
    }
}

} // namespace stack_arrange_tests_file

} // namespace rocks::ui
