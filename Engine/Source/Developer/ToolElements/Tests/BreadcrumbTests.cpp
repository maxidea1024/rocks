#include "ToolElementsTestShaper.h"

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
#include <UiFramework/Tests/RichTextTestSupport.h>
#include <UiFramework/Tests/TextContextTestSupport.h>

// 경로 표시 시험이다(Docs/Design/UiToolkit 26.7절 — UE SBreadcrumbTrail): Push·Pop·Clear, 누름
// 콜백과 뒤 조각 버리기·영구 유지, 넘침 접기(앞 조각부터, 마지막은 남김).

namespace rocks::ui {

namespace {

constexpr float CrumbTestFontSize = 10.0f;
// 글꼴 언어 시험의 창 크기다(조각 하나가 넉넉히 들어간다).
constexpr Vec2 CrumbTestViewport{400, 60};

} // namespace

TEST(ToolElements_BreadcrumbPushesClicksAndCollapsesOverflow) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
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
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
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

// 조각 이름은 값이지만 단추 안에 묶여 있어 글꼴 언어가 바뀌면(셰이퍼 세대) 스스로 새 글리프로
// 다시 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4).
TEST(ToolElements_BreadcrumbNamesFollowTheFontLanguage) {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<Breadcrumb>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    Breadcrumb& trail = *made.Value();
    REQUIRE(trail.Initialize(CrumbTestFontSize));
    REQUIRE(trail.PushCrumb("Content", 1));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(made.Value());
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(CrumbTestViewport, {}), 1));
    };

    REQUIRE(layout());
    const Element* found = trail.CrumbButton(0);
    const TextLabel* name = nullptr;
    while (found && !name) {
        name = ElementCast<TextLabel>(found);
        found = found->ChildCount() > 0 ? found->ChildAt(0) : nullptr;
    }

    REQUIRE(name && name->GetText() == "Content" && name->IsTextBound());
    CHECK(name->ShapedClusters()[0].advance == CrumbTestFontSize * DefaultTestAdvanceScale);
    SwitchTestFontLanguage(app, *shaper.Value());
    REQUIRE(layout());
    CHECK(name->GetText() == "Content");
    CHECK(name->ShapedClusters()[0].advance == CrumbTestFontSize * SwitchedTestAdvanceScale);
    app.SetRoot({});
}

} // namespace rocks::ui
