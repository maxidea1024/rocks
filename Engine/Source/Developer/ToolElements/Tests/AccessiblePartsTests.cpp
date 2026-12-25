#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

#include "ToolElementsTestShaper.h"

// 도구 부품의 접근성 동작이다(Docs/Design/UiToolkit 53.14.3절).

namespace rocks::ui::accessible_parts_tests {

constexpr Vec2 PartsView{500, 300};

TEST(ToolElements_AccessibleDockTabsSelect) {
    SystemAllocator allocator;
    auto manager = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto firstTitle = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto secondTitle = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto firstBody = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto secondBody = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(manager && firstTitle && secondTitle && firstBody && secondBody);
    firstTitle.Value()->SetDesiredSize({100, 16});
    secondTitle.Value()->SetDesiredSize({100, 16});
    REQUIRE(manager.Value()->RegisterTab({"First", firstTitle.Value(), firstBody.Value()}));
    REQUIRE(manager.Value()->RegisterTab({"Second", secondTitle.Value(), secondBody.Value()}));
    REQUIRE(manager.Value()->OpenTab("First"));
    REQUIRE(manager.Value()->Dock("Second", "First", DockSide::Center));
    Application app(allocator);
    app.SetRoot(manager.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(PartsView, {}), 1));
    // selected는 고른 탭의 순서(1부터)다. 탭이 둘이 아니면 0이다.
    const auto selected = [&app](SharedPtr<Element>* other) noexcept {
        auto tree = app.AccessibleTree();
        uint32 count = 0;
        uint32 found = 0;
        for (usize i = 0; tree && i < tree.Value().Size(); ++i) {
            const AccessibleNode& node = tree.Value()[i];
            if (node.role != AccessibleRole::TabItem) {
                continue;
            }

            ++count;
            if (node.state.selected == Optional<bool>(true)) {
                found = node.state.position;
            } else if (other) {
                *other = node.native.Lock();
            }
        }

        return count == 2 ? found : 0u;
    };
    SharedPtr<Element> other;
    CHECK(selected(&other) == 2);
    REQUIRE(other);
    CHECK(app.PerformAccessibleAction(other, AccessibleAction::Select));
    REQUIRE(app.UpdatePaintCache(Geometry::Root(PartsView, {}), 1));
    CHECK(selected(nullptr) == 1);
    CHECK(!app.PerformAccessibleAction(other, AccessibleAction::AddToSelection));
    app.SetRoot({});
}

// 누름 콜백이 있는 동작 버튼은 누르고, 없으면(콤보) 펼친다.
TEST(ToolElements_AccessibleActionButtonFollowsItsKind) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto button = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(button);
    CHECK(!button.Value()->GetAccessibleActions().Contains(AccessibleAction::Expand));
    button.Value()->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda([&allocator]() noexcept {
        auto menu = SharedPtr<Frame>::TryMake(allocator, allocator);
        return menu ? Result<SharedPtr<Element>>::Success(menu.Value())
                    : Result<SharedPtr<Element>>::Failure(menu.Error());
    }));
    CHECK(button.Value()->GetAccessibleActions().Contains(AccessibleAction::Expand));
    CHECK(button.Value()->GetAccessibleState().expanded == Optional<bool>(false));
    button.Value()->SetOnClicked(Delegate<void()>::CreateLambda([]() noexcept {}));
    CHECK(button.Value()->GetAccessibleActions() == AccessibleActions(AccessibleAction::Invoke));
    CHECK(!button.Value()->GetAccessibleState().expanded);
}

} // namespace rocks::ui::accessible_parts_tests
