#include <UiFramework/Popups/MenuAnchor.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::ui {

TEST(UiFramework_ComboPopupUsesOuterOverlayAndSelectsByPointer) {
    SystemAllocator allocator;
    ElementBuildScope scope(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto nested = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    int32 notified = -1;
    auto combo = Build<ComboBox>({
        .count = 3,
        .makeOption = ComboBox::MakeOption::CreateLambda([](usize, bool) noexcept {
            // 행 높이 24 = 내용 18 + 행 여백 3 + 3(UE "ComboBox" 행 여백 — 23.2절).
            auto frame = Build<Frame>({.desiredSize = Vec2{40, 18}});
            return frame ? Result<SharedPtr<Element>>::Success(frame.Value().AsSharedPtr())
                         : Result<SharedPtr<Element>>::Failure(frame.Error());
        }),
        .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
            [&notified](int32 index, SelectionCause) noexcept { notified = index; }),
    });
    REQUIRE(root && nested && canvas && combo);
    REQUIRE(root.Value()->TryAddChild(nested.Value()));
    REQUIRE(nested.Value()->TryAddChild(canvas.Value()));
    auto anchor = combo.Value().AsSharedPtr();
    REQUIRE(canvas.Value()->TryAddSlot(anchor, {.offset = {10, 80, 60, 20}, .alignment = {}}));

    Application app(allocator);
    app.SetRoot(root.Value());
    const Geometry bounds = Geometry::Root({120, 110}, {});
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    REQUIRE(anchor->Open());
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    REQUIRE(root.Value()->ChildCount() == 2);
    CHECK(nested.Value()->ChildCount() == 1);
    auto menu = root.Value()->ChildAt(1)->ChildAt(0);
    REQUIRE(menu != nullptr);
    CHECK(menu->GetGeometry().Contains({20, 10}));

    REQUIRE(app.RoutePointer({PointerEventType::Down, {20, 38}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {20, 38}, 0}));
    CHECK(notified == 1);
    CHECK(anchor->SelectedIndex() == 1 && !anchor->IsOpen());
    REQUIRE(anchor->Open());
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {110, 105}, 0}));
    CHECK(!anchor->IsOpen() && root.Value()->ChildCount() == 1);
    CHECK(anchor->SelectedIndex() == 1);

    REQUIRE(anchor->Open());
    REQUIRE(root.Value()->RemoveChild(*nested.Value()));
    CHECK(!anchor->IsOpen() && root.Value()->ChildCount() == 0);
}

TEST(UiFramework_MenuPlacementAndKeyboardFocusReturn) {
    SystemAllocator allocator;
    ElementBuildScope scope(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    auto anchor = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
    REQUIRE(root && canvas && button && anchor);
    button.Value()->SetDesiredSize({40, 20});
    anchor.Value()->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
        [item = button.Value()]() noexcept { return Result<SharedPtr<Element>>::Success(item); }));
    anchor.Value()->SetPlacement(MenuPlacement::Right);
    REQUIRE(root.Value()->TryAddChild(canvas.Value()));
    REQUIRE(
        canvas.Value()->TryAddSlot(anchor.Value(), {.offset = {80, 30, 10, 10}, .alignment = {}}));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto area = Geometry::Root({100, 80}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.SetFocus(1, anchor.Value()));
    REQUIRE(anchor.Value()->OpenFocused(1));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(app.GetFocus(1).Get() == button.Value().Get());
    CHECK(anchor.Value()->MenuPosition().Value() == Vec2(40, 30));
    REQUIRE(app.RouteKey(1, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!anchor.Value()->IsOpen() && app.GetFocus(1).Get() == anchor.Value().Get());
    anchor.Value()->SetFitInWindow(false);
    REQUIRE(anchor.Value()->Open());
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(anchor.Value()->MenuPosition().Value() == Vec2(90, 30));
}

TEST(UiFramework_MenuAnchorOpensAtPointPushesIntoWindowAndRestoresFocus) {
    SystemAllocator allocator;
    ElementBuildScope scope(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto owner = SharedPtr<Button>::TryMake(allocator, allocator);
    auto item = SharedPtr<Button>::TryMake(allocator, allocator);
    auto anchor = MenuAnchor::MakeContextAnchor(allocator);
    REQUIRE(root && canvas && owner && item && anchor);
    item.Value()->SetDesiredSize({40, 20});
    owner.Value()->SetDesiredSize({20, 20});
    anchor.Value()->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
        [made = item.Value()]() noexcept { return Result<SharedPtr<Element>>::Success(made); }));
    // 자리 anchor는 보이지 않고 초점·누름을 받지 않는다.
    CHECK(!anchor.Value()->SupportsKeyboardFocus());
    CHECK(anchor.Value()->GetVisibility() == Visibility::HitTestInvisible);
    REQUIRE(root.Value()->TryAddChild(canvas.Value()));
    REQUIRE(canvas.Value()->TryAddSlot(owner.Value(), {.offset = {0, 0, 20, 20}, .alignment = {}}));
    REQUIRE(
        canvas.Value()->TryAddSlot(anchor.Value(), {.offset = {10, 10, 0, 0}, .alignment = {}}));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto area = Geometry::Root({100, 80}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.SetFocus(1, owner.Value()));
    // 지점(anchor 로컬 20, 15)이 메뉴 왼쪽 위다 — anchor가 (10, 10)이므로 창 (30, 25).
    REQUIRE(anchor.Value()->OpenAt({20, 15}, 1, FocusCause::Pointer));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(anchor.Value()->MenuPosition().Value() == Vec2(30, 25));
    CHECK(app.GetFocus(1).Get() == item.Value().Get());
    // Esc로 닫으면 초점이 연 자리로 돌아간다.
    REQUIRE(app.RouteKey(1, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!anchor.Value()->IsOpen() && app.GetFocus(1).Get() == owner.Value().Get());
    // 창 모서리 지점(창 95, 75): 아래가 좁아 위로 뒤집고(75 - 20), 오른쪽은 밀어 넣는다(100 - 40).
    REQUIRE(anchor.Value()->OpenAt({85, 65}, 1));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(anchor.Value()->MenuPosition().Value() == Vec2(60, 55));
    // 다시 열면 앞 지점은 잊는다(일반 Open은 anchor 자리 — 크기 0 anchor 아래).
    anchor.Value()->Close();
    REQUIRE(anchor.Value()->Open());
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(anchor.Value()->MenuPosition().Value() == Vec2(10, 10));
    anchor.Value()->Close();
    // 유한하지 않은 지점은 거부한다.
    const float nan = platform::PlatformMath::QuietNaN<float>();
    CHECK(anchor.Value()->OpenAt({nan, 0}).Error() == ErrorCode::InvalidArgument);
}

// 하위 메뉴에 초점이 있을 때 바깥 메뉴를 닫아도 메뉴를 열기 전의 초점으로 돌아간다(하위 메뉴의 층은
// 바깥 메뉴 층의 형제다). 메뉴 밖으로 옮긴 초점은 그대로 둔다.
TEST(UiFramework_MenuCloseReturnsFocusFromTheSubMenu) {
    SystemAllocator allocator;
    ElementBuildScope scope(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto owner = SharedPtr<Button>::TryMake(allocator, allocator);
    auto other = SharedPtr<Button>::TryMake(allocator, allocator);
    auto leaf = SharedPtr<Button>::TryMake(allocator, allocator);
    auto inner = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
    auto anchor = MenuAnchor::MakeContextAnchor(allocator);
    REQUIRE(root && canvas && owner && other && leaf && inner && anchor);
    leaf.Value()->SetDesiredSize({20, 20});
    inner.Value()->SetDesiredSize({20, 20});
    inner.Value()->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
        [made = leaf.Value()]() noexcept { return Result<SharedPtr<Element>>::Success(made); }));
    anchor.Value()->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
        [made = inner.Value()]() noexcept { return Result<SharedPtr<Element>>::Success(made); }));
    REQUIRE(root.Value()->TryAddChild(canvas.Value()));
    REQUIRE(canvas.Value()->TryAddSlot(owner.Value(), {.offset = {0, 0, 20, 20}, .alignment = {}}));
    REQUIRE(
        canvas.Value()->TryAddSlot(other.Value(), {.offset = {80, 0, 20, 20}, .alignment = {}}));
    REQUIRE(
        canvas.Value()->TryAddSlot(anchor.Value(), {.offset = {10, 30, 0, 0}, .alignment = {}}));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto area = Geometry::Root({120, 100}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));

    for (const bool leaves : {false, true}) {
        REQUIRE(app.SetFocus(1, owner.Value()));
        REQUIRE(anchor.Value()->OpenFocused(1));
        REQUIRE(app.UpdatePaintCache(area, 1));
        REQUIRE(app.GetFocus(1).Get() == inner.Value().Get());
        REQUIRE(inner.Value()->OpenFocused(1));
        REQUIRE(app.UpdatePaintCache(area, 1));
        REQUIRE(app.GetFocus(1).Get() == leaf.Value().Get());
        if (leaves) {
            REQUIRE(app.SetFocus(1, other.Value()));
        }

        anchor.Value()->Close();
        CHECK(!anchor.Value()->IsOpen() && !inner.Value()->IsOpen());
        CHECK(app.GetFocus(1).Get() == (leaves ? other.Value().Get() : owner.Value().Get()));
        REQUIRE(app.UpdatePaintCache(area, 1));
        CHECK(!app.HasOpenPopups());
    }
}

} // namespace rocks::ui
