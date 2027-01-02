#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>

// 배치하는 중에 다시 생긴 측정 요청 시험이다(Docs/Design/UiToolkit 33.29절): 다음 배치에서 처리할
// 것이 남았는지를 알리고, 재는 폭과 놓는 폭이 다른 글도 몇 프레임 안에 요청이 멎는다.
namespace rocks::ui {

namespace pending_layout_tests_file {

namespace {

constexpr Vec2 HostSize{300, 100};
constexpr Vec2 PartSize{40, 20};

class SizedPart final : public Element {
public:
    using Element::Element;

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return PartSize;
    }
};

// 배치하면서 접힌 자식을 보이게 하는 호스트다.
class RevealingHost final : public Element {
public:
    using Element::Element;

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return HostSize;
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        Element* child = ChildAt(0);
        child->SetVisibility(Visibility::Visible);
        return child->ArrangeIfNeeded(
            geometry.MakeChild(child->GetDesiredSize(), AffineTransform2D{}, {}, {}));
    }
};

// 배치할 때마다 자기 폭으로 자식을 재고, 자식의 원하는 폭으로 놓는 호스트다(Fill이 아닌 칸에 글을
// 둔 스크롤 창과 같다).
class MeasuringHost final : public Element {
public:
    using Element::Element;

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return HostSize;
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        Element* child = ChildAt(0);
        (void)child->MeasureForWidth(geometry.size.x);
        const Vec2 desired = child->GetDesiredSize();
        const Vec2 size{math::Min(desired.x, geometry.size.x), desired.y};
        return child->ArrangeIfNeeded(geometry.MakeChild(size, AffineTransform2D{}, {}, {}));
    }
};

} // namespace

TEST(UiFramework_LayoutRequestedWhileArrangingIsPending) {
    SystemAllocator allocator;
    Application app(allocator);
    CHECK(!app.HasPendingLayout());
    auto host = SharedPtr<RevealingHost>::TryMake(allocator, allocator);
    auto part = SharedPtr<SizedPart>::TryMake(allocator, allocator);
    REQUIRE(host && part && host.Value()->TryAddChild(part.Value()));
    part.Value()->SetVisibility(Visibility::Collapsed);
    app.SetRoot(host.Value());
    const Geometry window = Geometry::Root(HostSize, {});

    // 접힌 자식은 재지 않았으므로 이 배치에서는 크기가 없다.
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(part.Value()->GetGeometry().size == Vec2());
    CHECK(app.HasPendingLayout());
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(part.Value()->GetGeometry().size == PartSize);
    CHECK(!app.HasPendingLayout());
    app.Shutdown();
}

TEST(UiFramework_PendingLayoutSettlesForTextMeasuredWiderThanItsSlot) {
    SystemAllocator allocator;
    Application app(allocator);
    auto host = SharedPtr<MeasuringHost>::TryMake(allocator, allocator);
    auto made = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(host && made);
    TextLabel& label = *made.Value();
    // 폭 300에서 두 줄이고, 긴 줄의 폭은 240이다.
    const text::TextCluster letters[] = {{.byteEnd = 1, .advance = 120},
                                         {.byteEnd = 2, .advance = 120, .breakAfter = true},
                                         {.byteEnd = 3, .advance = 90}};
    REQUIRE(label.SetShapedText("ABC", letters, {}, 12, false));
    REQUIRE(label.SetLayoutOptions(0, text::TextAlignment::Center, true));
    REQUIRE(host.Value()->TryAddChild(made.Value()));
    app.SetRoot(host.Value());
    const Geometry window = Geometry::Root(HostSize, {});
    constexpr uint32 SettleFrames = 4;
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        REQUIRE(app.PrepareLayout(window, 1));
    }

    CHECK(!app.HasPendingLayout());
    CHECK(label.GetGeometry().size == Vec2(240, 24));
    // 호스트만 다시 놓아도 새 요청이 생기지 않는다.
    host.Value()->InvalidateArrangement();
    REQUIRE(app.PrepareLayout(window, 1));
    CHECK(!app.HasPendingLayout());
    app.Shutdown();
}

} // namespace pending_layout_tests_file

} // namespace rocks::ui
