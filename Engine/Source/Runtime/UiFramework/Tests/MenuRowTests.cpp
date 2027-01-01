#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>

// 메뉴 항목 하나의 시험이다(Docs/Design/UiToolkit 9.1절): 설명 줄의 색과 높이, 흐린 항목.

namespace rocks::ui {

namespace menu_row_tests_file {

struct RowScene {
    explicit RowScene(const MenuStyle& style) noexcept : app(allocator) {
        auto made =
            SharedPtr<MenuContext>::TryMake(allocator, allocator, app, MenuLabelFactory{}, style);
        context = made ? made.Value() : SharedPtr<MenuContext>();
    }

    SharedPtr<TextLabel> Label(float height) noexcept {
        auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        const text::TextCluster letter{.byteEnd = 1, .advance = 40};
        const bool shaped =
            label && label.Value()->SetShapedText("a", {&letter, 1}, {}, height, false);
        return shaped ? label.Value() : SharedPtr<TextLabel>();
    }

    SharedPtr<MenuRow> Row(MenuRow::Args&& args) noexcept {
        auto row = SharedPtr<MenuRow>::TryMake(allocator, allocator, context);
        const bool built = row && row.Value()->Construct(Move(args)) && row.Value()->Prepass(1);
        return built ? row.Value() : SharedPtr<MenuRow>();
    }

    SystemAllocator allocator;
    Application app;
    SharedPtr<MenuContext> context;
};

} // namespace menu_row_tests_file

using namespace menu_row_tests_file;

// 설명 줄의 색과 위아래 여백은 메뉴 스타일의 것이다.
TEST(UiFramework_MenuRowTakesTheDescriptionLineFromTheStyle) {
    MenuStyle style = DefaultMenuStyle();
    style.description.color = ColorRef::FromTheme(ThemeSlot::Warning);
    style.descriptionPadding = 3;
    RowScene scene(style);
    REQUIRE(scene.context);
    const auto plain = scene.Row({.label = scene.Label(20)});
    const auto description = scene.Label(10);
    const auto two = scene.Row({.label = scene.Label(20), .description = description});
    REQUIRE(plain && two && description);
    // 이름 20 + 사이 2 + 설명 10 + 위아래 3씩이다.
    CHECK(two->GetDesiredSize().y - plain->GetDesiredSize().y == 18);
    CHECK(description->GetColor() == style.description.color);

    REQUIRE(two->ArrangeIfNeeded(Geometry::Root(two->GetDesiredSize(), {})));
    const auto top = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply(Vec2{}).y;
    };
    CHECK(top(*description) - top(*two->ChildAt(0)) == 22);
}

// 흐린 항목은 이름만 흐리고 고를 수 있다.
TEST(UiFramework_MenuRowDimsAnItemThatCanStillBeChosen) {
    RowScene scene(DefaultMenuStyle());
    REQUIRE(scene.context);
    const auto label = scene.Label(20);
    const auto dimmed = scene.Row({.label = label, .isDimmed = true});
    const auto plain = scene.Row({.label = scene.Label(20)});
    REQUIRE(dimmed && plain);
    CHECK(dimmed->IsDimmed() && dimmed->IsEnabled() && !plain->IsDimmed());
    CHECK(label->GetRenderOpacity() < 1 && plain->ChildAt(0)->GetRenderOpacity() == 1);
}

} // namespace rocks::ui
