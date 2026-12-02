#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ElementAttribute.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/ToolBarStyle.h>

// 활성 묶음 시험과 툴바 스타일 값 시험이다(Docs/Design/UiToolkit 32.2·32.3절 — UE IsEnabled 속성,
// StarshipCoreStyle "ToolBar"·"SlimToolBar").

using namespace rocks;
using namespace rocks::ui;

namespace enabled_binding_tests_file {

namespace {

// 활성 묶음 getter 안에서 자기 묶음을 다시 거는 요소다(평가 중 교체 — 옛 묶음은 갱신 뒤 해제).
class RebindingElement final : public Element {
    ROCKS_UI_ELEMENT(RebindingElement, Element)

public:
    explicit RebindingElement(Allocator& allocator) noexcept : Element(allocator) {
    }

    void BindRebinding(int* calls) noexcept {
        calls_ = calls;
        (void)BindEnabled(Delegate<bool()>::CreateLambda([this]() noexcept {
            ++*calls_;
            // 평가 중에 새 묶음으로 바꾼다 — 옛 묶음(지금 실행 중)은 갱신이 끝난 뒤 해제된다.
            (void)BindEnabled(Delegate<bool()>::CreateLambda([]() noexcept { return true; }));
            return false;
        }));
    }

private:
    int* calls_ = nullptr;
};

} // namespace

TEST(UiCore_BoundEnabledFollowsGetterUntilSetOrCleared) {
    SystemAllocator allocator;
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    auto child = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(root && child);
    REQUIRE(root.Value()->TryAddChild(child.Value()));
    bool wanted = false;
    REQUIRE(child.Value()->BindEnabled(
        Delegate<bool()>::CreateLambda([&wanted]() noexcept { return wanted; })));
    CHECK(child.Value()->HasEnabledBinding());
    root.Value()->UpdateBoundAttributes();
    CHECK(!child.Value()->IsEnabled());
    wanted = true;
    root.Value()->UpdateBoundAttributes();
    CHECK(child.Value()->IsEnabled());
    // 값으로 주면 묶음이 풀린다.
    child.Value()->SetEnabled(false);
    CHECK(!child.Value()->HasEnabledBinding());
    root.Value()->UpdateBoundAttributes();
    CHECK(!child.Value()->IsEnabled());
    // 빈 delegate도 풀고 지금 값을 둔다.
    REQUIRE(child.Value()->BindEnabled(
        Delegate<bool()>::CreateLambda([&wanted]() noexcept { return wanted; })));
    REQUIRE(child.Value()->BindEnabled({}));
    CHECK(!child.Value()->HasEnabledBinding());
    root.Value()->UpdateBoundAttributes();
    CHECK(!child.Value()->IsEnabled());
}

TEST(UiCore_BoundEnabledIsSkippedInCollapsedSubtreeAndRebindsSafely) {
    SystemAllocator allocator;
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    auto child = SharedPtr<Element>::TryMake(allocator, allocator);
    auto rebinding = SharedPtr<RebindingElement>::TryMake(allocator, allocator);
    REQUIRE(root && child && rebinding);
    REQUIRE(root.Value()->TryAddChild(child.Value()));
    REQUIRE(root.Value()->TryAddChild(rebinding.Value()));
    int calls = 0;
    REQUIRE(child.Value()->BindEnabled(Delegate<bool()>::CreateLambda([&calls]() noexcept {
        ++calls;
        return false;
    })));
    // 접힌 요소의 활성 묶음은 평가하지 않는다(보이기 묶음만 평가 — 20.6절).
    child.Value()->SetVisibility(Visibility::Collapsed);
    root.Value()->UpdateBoundAttributes();
    CHECK(calls == 0);
    CHECK(child.Value()->IsEnabled());
    child.Value()->SetVisibility(Visibility::Visible);
    root.Value()->UpdateBoundAttributes();
    CHECK(calls == 1);
    CHECK(!child.Value()->IsEnabled());

    int rebindCalls = 0;
    rebinding.Value()->BindRebinding(&rebindCalls);
    root.Value()->UpdateBoundAttributes();
    CHECK(rebindCalls == 1);
    CHECK(!rebinding.Value()->IsEnabled());
    // 다음 갱신은 새 묶음을 쓴다.
    root.Value()->UpdateBoundAttributes();
    CHECK(rebindCalls == 1);
    CHECK(rebinding.Value()->IsEnabled());
}

TEST(UiCore_ToolBarStylesMatchUnrealValues) {
    const ToolBarStyle& normal = DefaultToolBarStyle();
    CHECK(normal.iconSize == ToolBarIconSize);
    CHECK((normal.backgroundPadding == Vec4{0.0f, 4.0f, 0.0f, 4.0f}));
    CHECK((normal.blockPadding == Vec4{2.0f, 2.0f, 4.0f, 4.0f}));
    CHECK((normal.indentedBlockPadding == Vec4{18.0f, 2.0f, 4.0f, 4.0f}));
    CHECK(normal.separatorThickness == ToolBarSeparatorThickness);
    CHECK(normal.button.normal.mode == BrushMode::None);
    CHECK((normal.button.pressedPadding == Vec4{2.0f, 3.0f, 2.0f, 1.0f}));
    CHECK(normal.toggleButton.type == CheckBoxType::ToggleButton);
    CHECK(normal.toggleButton.checkedImage == normal.button.pressed);
    CHECK(!normal.wrapButton.includeSeparator);
    CHECK(normal.wrapButton.expandBrush.vectorImage == icons::Menu);
    CHECK(normal.showLabels);

    const ToolBarStyle& slim = DefaultSlimToolBarStyle();
    CHECK(slim.iconSize == SlimToolBarIconSize);
    CHECK((slim.backgroundPadding == Vec4{4.0f, 6.0f, 4.0f, 6.0f}));
    CHECK((slim.separatorPadding == Vec4{4.0f, -5.0f, 4.0f, -5.0f}));
    CHECK((slim.labelPadding == Vec4{4.0f, 0.0f, 0.0f, 0.0f}));
    CHECK((slim.button.normalPadding == Vec4{8.0f, 4.0f, 8.0f, 4.0f}));
    CHECK((slim.toggleButton.padding == Vec4{8.0f, 4.0f, 8.0f, 4.0f}));
    CHECK((slim.comboButton.downArrowPadding == Vec4{1.0f, 0.0f, 2.0f, 0.0f}));
    CHECK(slim.wrapButton.includeSeparator);
    CHECK((slim.wrapButton.padding == Vec4{0.0f, -6.0f, -4.0f, -6.0f}));
    REQUIRE(slim.wrapButton.comboButton);
    CHECK((slim.wrapButton.comboButton->button.normalPadding == Vec4{6.0f, 4.0f, 6.0f, 4.0f}));
    CHECK((slim.wrapButton.separatorPadding && *slim.wrapButton.separatorPadding == Vec4{}));
}

} // namespace enabled_binding_tests_file
