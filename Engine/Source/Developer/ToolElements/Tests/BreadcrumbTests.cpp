#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 경로 표시 시험이다(Docs/Design/UiToolkit 26.7절 — UE SBreadcrumbTrail): Push·Pop·Clear, 누름
// 콜백과 뒤 조각 버리기·영구 유지, 넘침 접기(앞 조각부터, 마지막은 남김).

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class CrumbTestShaper final : public TextShaper {
public:
    explicit CrumbTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        Array<text::TextCluster> clusters(allocator_);
        auto points = view.source.TryCodePoints();
        if (!points) {
            return Result<void>::Failure(points.Error());
        }

        usize index = 0;
        for (char32_t point : points.Value()) {
            (void)point;
            auto offset = view.source.TryByteOffsetOfCodePoint(++index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added = clusters.TryPushBack({.byteEnd = offset.Value(), .advance = 8.0f});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

constexpr float CrumbTestFontSize = 10.0f;

} // namespace

TEST(ToolElements_BreadcrumbPushesClicksAndCollapsesOverflow) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<CrumbTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(shaper && root && canvas);
    auto made = SharedPtr<Breadcrumb>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    Breadcrumb& trail = *made.Value();
    REQUIRE(trail.Initialize(CrumbTestFontSize));
    REQUIRE(trail.PushCrumb("All", 1));
    REQUIRE(trail.PushCrumb("Content", 2));
    REQUIRE(trail.PushCrumb("Maps", 3));
    CHECK(trail.CrumbCount() == 3 && trail.CrumbText(1) == "Content" && trail.CrumbData(2) == 3);
    uint64 clicked = 0;
    trail.SetOnCrumbClicked(
        Delegate<void(uint64)>::CreateLambda([&](uint64 data) noexcept { clicked = data; }));
    REQUIRE(root.Value()->TryAddChild(canvas.Value()));
    REQUIRE(canvas.Value()->TryAddSlot(made.Value(), {.offset = {0, 0, 400, 20}, .alignment = {}}));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({400, 60}, {}), 1));
    };
    REQUIRE(layout());
    CHECK(trail.CollapsedCount() == 0);
    // 조각을 누르면 콜백이고 그 뒤 조각을 버린다.
    const Geometry& content = trail.CrumbButton(1)->GetGeometry();
    const Vec2 at = content.render.Apply(content.size * 0.5f);
    REQUIRE(app.RoutePointer({.type = PointerEventType::Down, .position = at}));
    REQUIRE(app.RoutePointer({.type = PointerEventType::Up, .position = at}));
    CHECK(clicked == 2 && trail.CrumbCount() == 2);
    // 영구면 남긴다.
    REQUIRE(trail.PushCrumb("Maps", 3));
    trail.SetPersistent(true);
    trail.ClickCrumb(0);
    CHECK(clicked == 1 && trail.CrumbCount() == 3);
    // 좁으면 앞 조각부터 접는다(마지막은 남긴다).
    REQUIRE(canvas.Value()->RemoveChild(*made.Value()));
    REQUIRE(canvas.Value()->TryAddSlot(made.Value(), {.offset = {0, 0, 90, 20}, .alignment = {}}));
    REQUIRE(layout());
    CHECK(trail.CollapsedCount() >= 1 && trail.CollapsedCount() < trail.CrumbCount());
    CHECK(trail.CrumbButton(0)->GetGeometry().size.x == 0.0f);
    // 접힌 조각은 초점을 받지 않고(Tab이 보이지 않는 단추에 가지 않는다), 남은 조각은 받는다.
    CHECK(!trail.CrumbButton(0)->SupportsKeyboardFocus());
    CHECK(trail.CrumbButton(trail.CrumbCount() - 1)->SupportsKeyboardFocus());
    // 폭 0 자리의 접힌 조각은 글자가 넘쳐 그려지지 않게 잘리고, 보이는 조각은 자르지 않는다(26장).
    CHECK(trail.CrumbButton(0)->ClipsToBounds());
    CHECK(!trail.CrumbButton(trail.CrumbCount() - 1)->ClipsToBounds());
    // Pop·Clear.
    CHECK(trail.PopCrumb().Value() == 3 && trail.CrumbCount() == 2);
    trail.ClearCrumbs();
    CHECK(trail.CrumbCount() == 0 && !trail.PopCrumb());
    app.SetRoot({});
}

TEST(ToolElements_BreadcrumbDelimiterMenuOpensForItsCrumb) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<CrumbTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(shaper && root && canvas);
    auto made = SharedPtr<Breadcrumb>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    Breadcrumb& trail = *made.Value();
    REQUIRE(trail.Initialize(CrumbTestFontSize));
    REQUIRE(trail.PushCrumb("All", 1));
    REQUIRE(trail.PushCrumb("Content", 2));
    REQUIRE(root.Value()->TryAddChild(canvas.Value()));
    REQUIRE(canvas.Value()->TryAddSlot(made.Value(), {.offset = {0, 0, 400, 20}, .alignment = {}}));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({400, 200}, {}), 1));
    };
    // 메뉴가 없으면 사이 화살표는 누름을 받지 않고 마지막 뒤 화살표는 없다.
    REQUIRE(layout());
    CHECK(trail.DelimiterButton(0)->GetVisibility() == Visibility::HitTestInvisible);
    CHECK(trail.DelimiterButton(1)->GetVisibility() == Visibility::Collapsed);
    // 메뉴를 묶으면 화살표마다 앞 조각 번호로 메뉴를 만든다. 화살표는 Tab 정지가 아니다.
    usize asked = 99;
    trail.SetCrumbMenu(Breadcrumb::CrumbMenu::CreateLambda(
        [&](usize index) noexcept -> Result<SharedPtr<Element>> {
            asked = index;
            auto content = SharedPtr<Frame>::TryMake(allocator, allocator);
            if (!content) {
                return Result<SharedPtr<Element>>::Failure(content.Error());
            }

            content.Value()->SetDesiredSize({40, 20});
            return Result<SharedPtr<Element>>::Success(content.Value());
        }));
    REQUIRE(layout());
    MenuAnchor* last = trail.DelimiterButton(1);
    REQUIRE(last);
    CHECK(last->GetVisibility() == Visibility::Visible && !last->SupportsKeyboardFocus());
    const Geometry& arrow = last->GetGeometry();
    const Vec2 at = arrow.render.Apply(arrow.size * 0.5f);
    REQUIRE(app.RoutePointer({.type = PointerEventType::Down, .position = at}));
    REQUIRE(app.RoutePointer({.type = PointerEventType::Up, .position = at}));
    CHECK(asked == 1 && last->IsOpen());
    last->Close();
    app.SetRoot({});
}

} // namespace rocks::ui
