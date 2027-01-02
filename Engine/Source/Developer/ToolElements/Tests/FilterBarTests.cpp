#include "ToolElementsTestShaper.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Filtering/FilterBar.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

#include <UiFramework/Tests/TextContextTestSupport.h>

// 필터 막대 시험이다(Docs/Design/UiToolkit 41.1절 — UE 5.8 SBasicFilterBar·SFilter): 추가
// 메뉴(Reset Filters·범주 묶음·체크), 칩 누름·Ctrl·Alt·두 번·가운데 단추, 문맥 메뉴(오른쪽
// 단추·Shift+F10) 항목, 꺼진 칩 모양과 접근성, 알림.
namespace rocks::ui {

namespace {

constexpr Vec2 FilterBarTestArea{400, 300};
constexpr float FilterBarTestDimmed = 0.45f;
constexpr TextLiteral FilterTestMesh = Loc("Test.Filter.Mesh", "Mesh");
constexpr TextLiteral FilterTestTypeCategory = Loc("Test.Filter.Type", "Type");

// element 아래 첫 글자 레이블이다(칩: 색 띠 Frame 다음 이름 레이블).
const TextLabel* FilterFirstLabel(const Element& element) noexcept {
    if (const auto* label = ElementCast<TextLabel>(&element)) {
        return label;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (const TextLabel* found = FilterFirstLabel(*element.ChildAt(i))) {
            return found;
        }
    }

    return nullptr;
}

struct FilterBarBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<Overlay> root;
    SharedPtr<FilterBar> bar;
    int32 changes = 0;

    bool Build() noexcept {
        auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto made = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!shaper || !made) {
            return false;
        }

        auto filter = SharedPtr<FilterBar>::TryMake(allocator, allocator, shaper.Value());
        if (!filter) {
            return false;
        }

        // 같은 Loc 범주는 같은 범주다(Text::IsIdentical). 막대가 복제해 쥐므로 지역 배열이다.
        const FilterBarItem items[] = {
            {FilterTestMesh, FilterTestTypeCategory, ThemeSlot::AccentBlue},
            {Loc("Test.Filter.Texture", "Texture"), FilterTestTypeCategory, ThemeSlot::AccentRed},
            {Loc("Test.Filter.Sound", "Sound"), FilterTestTypeCategory, ThemeSlot::AccentGreen},
            {Loc("Test.Filter.Modified", "Modified"), Loc("Test.Filter.State", "State"),
             ThemeSlot::AccentOrange}};
        root = made.Value();
        bar = filter.Value();
        FilterBarBench* self = this;
        if (!bar->Construct(
                {.filters = items, .onChanged = Delegate<void()>::CreateLambda([self]() noexcept {
                                       ++self->changes;
                                   })}) ||
            !root->TryAddChild(bar)) {
            return false;
        }

        app.SetRoot(root);
        return Frame();
    }

    bool Frame() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(FilterBarTestArea, {}), 1));
    }

    static Vec2 Center(const Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        return bounds ? (bounds.Value().min + bounds.Value().max) * 0.5f : Vec2{};
    }

    bool Click(const Element& element, input::MouseButton button = input::MouseButton::Left,
               uint8 clickCount = 1) noexcept {
        const Vec2 point = Center(element);
        return app.RoutePointer({.type = PointerEventType::Down,
                                 .position = point,
                                 .button = button,
                                 .clickCount = clickCount}) &&
               app.RoutePointer(
                   {.type = PointerEventType::Up, .position = point, .button = button});
    }

    // modifier를 누른 채 누른다(Application 키 상태).
    bool ClickWith(input::Key modifier, const Element& element) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(modifier)) && Click(element) &&
               app.RouteKey(0, input::InputEvent::KeyUp(modifier));
    }

    static MenuPanel* Panel(MenuAnchor& anchor) noexcept {
        return ElementCast<MenuPanel>(anchor.MenuContent());
    }

    // 열린 메뉴 패널에서 label 행을 찾는다.
    static MenuRow* FindRow(MenuAnchor& anchor, StringView label) noexcept {
        MenuPanel* panel = Panel(anchor);
        for (usize i = 0; panel && i < panel->ChildCount(); ++i) {
            auto* row = ElementCast<MenuRow>(panel->ChildAt(i));
            if (row && row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    // 열린 메뉴 패널에 묶음 제목(대문자)이 있는가다.
    static bool HasHeading(MenuAnchor& anchor, StringView heading) noexcept {
        return CountHeadings(anchor, heading) > 0;
    }

    // 열린 메뉴 패널의 묶음 제목 수다(heading이 비면 모든 제목).
    static usize CountHeadings(MenuAnchor& anchor, StringView heading = {}) noexcept {
        MenuPanel* panel = Panel(anchor);
        usize count = 0;
        for (usize i = 0; panel && i < panel->ChildCount(); ++i) {
            // 묶음 제목은 MenuHeading(글자 레이블 하나)이다 — 글자 하나짜리 행은 세지 않는다.
            auto* title = ElementCast<MenuHeading>(panel->ChildAt(i));
            auto* label = title && title->ChildCount() == 1
                              ? ElementCast<TextLabel>(title->ChildAt(0))
                              : nullptr;
            if (label && (heading.IsEmpty() || label->GetText() == heading)) {
                ++count;
            }
        }

        return count;
    }

    ~FilterBarBench() noexcept {
        app.SetRoot({});
    }
};

} // namespace

// 칩·줄 사이, 띠·글자 사이, 칩 안 여백은 EditorStyle 키를 따른다(Docs/Design/UiToolkit 42.7절
// UWS3b1 — 있는 칩도, 뒤에 더한 칩도).
TEST(ToolElements_FilterBarSpacingFollowsTheme) {
    FilterBarBench bench;
    auto registry = CreateStandardStyleRegistry(bench.allocator);
    REQUIRE(registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(bench.Build());
    FilterBar& bar = *bench.bar;
    REQUIRE(bar.AddFilter(0));
    REQUIRE(bar.AddFilter(1));
    bench.app.BeginFrame();
    REQUIRE(bench.Frame());
    const auto left = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x;
    };
    const auto gap = [&bar, &left]() noexcept {
        const Button& first = *bar.Chip(0);
        return left(*bar.Chip(1)) - (left(first) + first.GetGeometry().size.x);
    };
    const Vec4 padding = DefaultMetricValue(FilterBarChipPaddingMetric);
    CHECK(bar.Chip(0)->GetContentPadding() == padding);
    CHECK(gap() == DefaultMetricValue(FilterBarSpacingMetric));
    const float width = bar.Chip(0)->GetDesiredSize().x;
    // 띠·글자 사이 +3, 칩 안 가로 여백 +1·+2는 칩 폭 +6이다.
    REQUIRE(editor->Set<float>(FilterBarSpacingMetric.name, 9.0f));
    REQUIRE(editor->Set<float>(FilterBarChipLabelGapMetric.name,
                               DefaultMetricValue(FilterBarChipLabelGapMetric) + 3));
    const Vec4 wider{padding.x + 1, padding.y, padding.z + 2, padding.w};
    REQUIRE(editor->Set<Vec4>(FilterBarChipPaddingMetric.name, wider));
    bench.app.BeginFrame();
    REQUIRE(bench.Frame());
    CHECK(bar.Chip(0)->GetContentPadding() == wider);
    CHECK(bar.Chip(0)->GetDesiredSize().x == width + 6);
    CHECK(gap() == 9.0f);
    REQUIRE(bar.AddFilter(2));
    bench.app.BeginFrame();
    REQUIRE(bench.Frame());
    CHECK(bar.Chip(2)->GetContentPadding() == wider);
    // 칩 안 가로 줄(띠·글자)의 글자 칸 앞 간격이다.
    const auto labelGap = [&bar](usize index) noexcept {
        const Element* row = bar.Chip(index);
        while (row && row->ChildCount() == 1) {
            row = row->ChildAt(0);
        }

        const auto* stack = StaticElementCast<StackPanel>(row);
        return stack && stack->ChildCount() == 2 ? stack->FindSlotLayout(*stack->ChildAt(1))->before
                                                 : -1.0f;
    };
    CHECK(labelGap(0) == DefaultMetricValue(FilterBarChipLabelGapMetric) + 3);
    CHECK(labelGap(1) == DefaultMetricValue(FilterBarChipLabelGapMetric) + 3);
    CHECK(labelGap(2) == DefaultMetricValue(FilterBarChipLabelGapMetric) + 3);

    // 칩 바탕은 활성 "Button"을 따르고 여백은 지운다(42.7절 UWS3c2 — 호출처 표본).
    const auto withoutPadding = [](ButtonStyle style) noexcept {
        style.normalPadding = {};
        style.pressedPadding = {};
        return style;
    };
    // "Button"은 에디터 집합의 부모(핵심 집합)에 있다.
    const StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ButtonStyle>(ButtonStyleName));
    CHECK(bar.Chip(0)->GetStyle() == withoutPadding(*core->Find<ButtonStyle>(ButtonStyleName)));
    ButtonStyle themed = PrimaryButtonStyle();
    themed.normalPadding = {7, 7, 7, 7};
    REQUIRE(editor->Set<ButtonStyle>(ButtonStyleName, themed));
    bench.app.BeginFrame();
    REQUIRE(bench.Frame());
    CHECK(bar.Chip(0)->GetStyle() == withoutPadding(themed));
    CHECK(bar.Chip(2)->GetStyle() == withoutPadding(themed));
    CHECK(bar.Chip(0)->GetContentPadding() == wider);
}

TEST(ToolElements_FilterBarAddMenuAddsRemovesAndResets) {
    FilterBarBench bench;
    REQUIRE(bench.Build());
    FilterBar& bar = *bench.bar;
    MenuAnchor& add = *bar.AddButton();
    CHECK(bar.FilterCount() == 4 && !bar.IsAdded(0) && bar.Chip(0) == nullptr &&
          !bar.HasAnyFilters());
    // 추가 메뉴: Reset Filters(칩이 없어 꺼짐), 범주 묶음 TYPE·STATE, 체크는 칩이 있는지다.
    REQUIRE(bench.Click(add));
    REQUIRE(add.IsOpen());
    REQUIRE(bench.Frame());
    MenuRow* reset = FilterBarBench::FindRow(add, "Reset Filters");
    REQUIRE(reset);
    CHECK(!reset->IsEnabled());
    // 같은 Loc 범주(Type 셋)는 한 묶음이다.
    CHECK(FilterBarBench::CountHeadings(add, "TYPE") == 1 &&
          FilterBarBench::CountHeadings(add, "STATE") == 1 &&
          FilterBarBench::CountHeadings(add) == 2);
    MenuRow* texture = FilterBarBench::FindRow(add, "Texture");
    REQUIRE(texture && FilterBarBench::FindRow(add, "Modified"));
    CHECK(texture->CheckKind() == MenuCheckKind::Check && !texture->IsChecked());
    // 고르면 칩을 더하고 켠다.
    REQUIRE(bench.Click(*texture));
    CHECK(!add.IsOpen() && bar.IsAdded(1) && bar.IsEnabled(1) && bench.changes == 1);
    // 다시 열면 체크되어 있고 Reset Filters를 쓸 수 있다. 고르면 칩을 지운다.
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(add));
    REQUIRE(bench.Frame());
    texture = FilterBarBench::FindRow(add, "Texture");
    REQUIRE(texture);
    CHECK(texture->IsChecked() && FilterBarBench::FindRow(add, "Reset Filters")->IsEnabled());
    REQUIRE(bench.Click(*texture));
    CHECK(!bar.IsAdded(1) && bar.Chip(1) == nullptr && bench.changes == 2);
    // 코드로 셋을 더한다(하나는 꺼진 채). 있는 칩에 AddFilter는 켬만 바꾼다.
    REQUIRE(bar.AddFilter(0));
    REQUIRE(bar.AddFilter(2, false));
    REQUIRE(bar.AddFilter(3));
    CHECK(bench.changes == 5 && !bar.IsEnabled(2));
    REQUIRE(bar.AddFilter(0, false));
    CHECK(bar.IsAdded(0) && !bar.IsEnabled(0) && bench.changes == 6);
    CHECK(bar.AddFilter(9).Error() == ErrorCode::InvalidArgument);
    CHECK(bar.RemoveFilter(1).Error() == ErrorCode::NotFound);
    CHECK(bar.SetFilterEnabled(1, true).Error() == ErrorCode::NotFound);
    CHECK(bar.EnableOnly(1).Error() == ErrorCode::NotFound);
    CHECK(bar.RemoveAllBut(1).Error() == ErrorCode::NotFound);
    // 꺼진 칩은 흐리고 접근성은 체크 상자(Unchecked)다.
    REQUIRE(bench.Frame());
    Button* sound = bar.Chip(2);
    REQUIRE(sound);
    CHECK(sound->GetRenderOpacity() == FilterBarTestDimmed);
    CHECK(sound->GetAccessibleRole() == AccessibleRole::CheckBox &&
          sound->GetAccessibleState().checked == AccessibleCheck::Unchecked);
    // Reset Filters는 칩을 모두 지운다.
    REQUIRE(bench.Click(add));
    REQUIRE(bench.Frame());
    reset = FilterBarBench::FindRow(add, "Reset Filters");
    REQUIRE(reset);
    REQUIRE(bench.Click(*reset));
    CHECK(!bar.HasAnyFilters() && bench.changes == 7);
    bar.RemoveAll();
    CHECK(bench.changes == 7);
}

TEST(ToolElements_FilterBarChipClicksFollowUeModifiers) {
    FilterBarBench bench;
    REQUIRE(bench.Build());
    FilterBar& bar = *bench.bar;
    REQUIRE(bar.AddFilter(0, false));
    REQUIRE(bar.AddFilter(1, false));
    REQUIRE(bar.AddFilter(2, false));
    REQUIRE(bench.Frame());
    bench.changes = 0;
    // 누름은 켬·끔이고 알린다. 같은 값으로 켜면 알리지 않는다.
    REQUIRE(bench.Click(*bar.Chip(1)));
    CHECK(bar.IsEnabled(1) && bench.changes == 1);
    CHECK(bar.Chip(1)->GetRenderOpacity() == 1.0f &&
          bar.Chip(1)->GetAccessibleState().checked == AccessibleCheck::Checked);
    REQUIRE(bar.SetFilterEnabled(1, true));
    CHECK(bench.changes == 1);
    // Ctrl+누름은 모두 켜고, Alt+누름은 모두 끈다(UE FilterCtrlClicked·AltClicked).
    REQUIRE(bench.ClickWith(input::Key::LeftControl, *bar.Chip(0)));
    CHECK(bar.IsEnabled(0) && bar.IsEnabled(1) && bar.IsEnabled(2) && bench.changes == 2);
    REQUIRE(bench.ClickWith(input::Key::LeftAlt, *bar.Chip(0)));
    CHECK(!bar.IsEnabled(0) && !bar.IsEnabled(1) && !bar.IsEnabled(2) && bench.changes == 3);
    // 두 번 누름: 첫 누름이 켜고, 두 번째가 이것만 켠다(UE FilterDoubleClicked).
    REQUIRE(bar.SetFilterEnabled(0, true));
    REQUIRE(bench.Click(*bar.Chip(2)));
    REQUIRE(bench.Click(*bar.Chip(2), input::MouseButton::Left, 2));
    CHECK(bar.IsEnabled(2) && !bar.IsEnabled(0) && !bar.IsEnabled(1));
    // 두 번째 누름을 칩 밖에서 놓으면 아무 일도 없고, 칩이 굳지 않아 다음 누름은 켬·끔이다.
    const Vec2 first = FilterBarBench::Center(*bar.Chip(0));
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Down, .position = first, .clickCount = 2}));
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Up, .position = FilterBarTestArea - Vec2{1, 1}}));
    CHECK(!bar.IsEnabled(0) && bar.IsEnabled(2));
    REQUIRE(bench.Click(*bar.Chip(0)));
    CHECK(bar.IsEnabled(0) && bar.IsEnabled(2));
    // 가운데 단추는 지운다(UE FilterMiddleButtonClicked).
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*bar.Chip(1), input::MouseButton::Middle));
    CHECK(!bar.IsAdded(1) && bar.IsAdded(0) && bar.IsAdded(2));
}

TEST(ToolElements_FilterBarChipMenuRunsUeEntries) {
    FilterBarBench bench;
    REQUIRE(bench.Build());
    FilterBar& bar = *bench.bar;
    REQUIRE(bar.AddFilter(0));
    REQUIRE(bar.AddFilter(2, false));
    REQUIRE(bar.AddFilter(3));
    REQUIRE(bench.Frame());
    MenuAnchor& menu = *bar.ChipMenu();
    const auto open = [&](usize chip) noexcept {
        return bench.Click(*bar.Chip(chip), input::MouseButton::Right) && menu.IsOpen() &&
               bench.Frame();
    };
    const auto run = [&](StringView label) noexcept {
        MenuRow* row = FilterBarBench::FindRow(menu, label);
        return row && bench.Click(*row) && !menu.IsOpen() && bench.Frame();
    };
    // 오른쪽 단추: 묶음 제목 둘과 이름이 든 항목(UE 5.8 글자).
    REQUIRE(open(3));
    CHECK(FilterBarBench::HasHeading(menu, "FILTER OPTIONS") &&
          FilterBarBench::HasHeading(menu, "BULK FILTER OPTIONS"));
    CHECK(FilterBarBench::FindRow(menu, "Remove: Modified") &&
          FilterBarBench::FindRow(menu, "Remove All But This: Modified"));
    CHECK(FilterBarBench::FindRow(menu, "Remove: Modified")->HasToolTip());
    REQUIRE(run("Enable Only This: Modified"));
    CHECK(bar.IsEnabled(3) && !bar.IsEnabled(0) && !bar.IsEnabled(2));
    REQUIRE(open(0));
    REQUIRE(run("Enable All Filters"));
    CHECK(bar.IsEnabled(0) && bar.IsEnabled(2) && bar.IsEnabled(3));
    REQUIRE(open(0));
    REQUIRE(run("Disable All Filters"));
    CHECK(!bar.IsEnabled(0) && !bar.IsEnabled(2) && !bar.IsEnabled(3));
    REQUIRE(open(2));
    REQUIRE(run("Remove: Sound"));
    CHECK(!bar.IsAdded(2) && bar.IsAdded(0) && bar.IsAdded(3));
    // Shift+F10은 초점 칩의 문맥 메뉴를 연다.
    REQUIRE(bench.app.SetFocus(0, *bar.Chip(3)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F10)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    REQUIRE(menu.IsOpen() && bench.Frame());
    REQUIRE(run("Remove All But This: Modified"));
    CHECK(bar.IsAdded(3) && !bar.IsAdded(0));
    REQUIRE(bar.AddFilter(1));
    REQUIRE(bench.Frame());
    REQUIRE(open(1));
    REQUIRE(run("Remove All Filters"));
    CHECK(!bar.HasAnyFilters());
}

// 필터 이름·범주는 Text라 창 언어를 따른다(Docs/Design/Localization 9.2c절 LZ2c3c1): 칩 글자는
// 다시 짓지 않고 같은 레이블이 번역 글자가 되고, 문맥 메뉴 "Remove: {Filter}"·추가 메뉴 범주
// 묶음 제목도 그 언어로 보인다. 빈 이름은 InvalidArgument다.
TEST(ToolElements_FilterBarFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    FilterBarBench bench;
    bench.app.SetTextContextProvider(&provider);
    REQUIRE(bench.Build());
    FilterBar& bar = *bench.bar;
    REQUIRE(bar.AddFilter(0));
    REQUIRE(bench.Frame());
    const TextLabel* chipLabel = FilterFirstLabel(*bar.Chip(0));
    REQUIRE(chipLabel && chipLabel->GetText() == "Mesh");

    const CatalogEntry entries[] = {
        {CodeKeyTextId(FilterTestMesh.Key()), CodeTextSourceRevision(FilterTestMesh.Source()),
         "Netz"},
        {CodeKeyTextId(FilterTestTypeCategory.Key()),
         CodeTextSourceRevision(FilterTestTypeCategory.Source()), "Art"},
        {CodeKeyTextId("ToolElements.FilterBar.Remove"), CodeTextSourceRevision("Remove: {Filter}"),
         "Entfernen: {Filter}"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    bench.app.BeginFrame(FrameTime{});
    REQUIRE(bench.Frame());
    CHECK(FilterFirstLabel(*bar.Chip(0)) == chipLabel && chipLabel->GetText() == "Netz");

    MenuAnchor& menu = *bar.ChipMenu();
    REQUIRE(bench.Click(*bar.Chip(0), input::MouseButton::Right) && menu.IsOpen());
    REQUIRE(bench.Frame());
    CHECK(FilterBarBench::FindRow(menu, "Entfernen: Netz"));
    menu.Close();
    REQUIRE(bench.Frame());
    MenuAnchor& add = *bar.AddButton();
    REQUIRE(bench.Click(add) && add.IsOpen());
    REQUIRE(bench.Frame());
    CHECK(FilterBarBench::CountHeadings(add, "ART") == 1 && FilterBarBench::FindRow(add, "Netz"));
    add.Close();

    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto empty = SharedPtr<FilterBar>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(empty);
    const FilterBarItem unnamed[] = {{Text::FromValue(""), FilterTestTypeCategory}};
    CHECK(empty.Value()->Construct({.filters = unnamed}).Error() == ErrorCode::InvalidArgument);
}

// 추가 단추를 줄 밖에 놓은 막대: 칩이 없으면 높이가 0이고, 단추는 다른 부모에서 메뉴를 열며, 막대가
// 먼저 사라지면 눌러도 열지 않는다.
TEST(ToolElements_FilterBarDetachesItsAddButton) {
    FilterBarBench bench;
    auto shaper =
        SharedPtr<test::ToolElementsTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<FilterBar>::TryMake(bench.allocator, bench.allocator, shaper.Value());
    auto root = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    auto column = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(made && root && column);
    CHECK(!made.Value()->DetachedAddButton());
    const FilterBarItem items[] = {{FilterTestMesh, FilterTestTypeCategory}};
    REQUIRE(made.Value()->Construct({.filters = items, .detachAddButton = true}));
    bench.root = root.Value();
    bench.bar = Move(made.Value());
    const SharedPtr<MenuAnchor> add = bench.bar->DetachedAddButton();
    REQUIRE(add && add.Get() == bench.bar->AddButton());
    REQUIRE(column.Value()->TryAddSlot(add, {}));
    REQUIRE(column.Value()->TryAddSlot(bench.bar, {}));
    REQUIRE(bench.root->TryAddChild(column.Value()));
    bench.app.SetRoot(bench.root);
    REQUIRE(bench.Frame());
    CHECK(bench.bar->GetDesiredSize().y == 0);

    REQUIRE(bench.Click(*add) && add->IsOpen());
    REQUIRE(bench.Frame());
    MenuRow* const mesh = FilterBarBench::FindRow(*add, "Mesh");
    REQUIRE(mesh != nullptr);
    REQUIRE(bench.Click(*mesh));
    REQUIRE(bench.Frame());
    CHECK(bench.bar->IsAdded(0) && bench.bar->IsEnabled(0));
    CHECK(bench.bar->GetDesiredSize().y > 0);
    bench.bar->RemoveAll();
    REQUIRE(bench.Frame());
    CHECK(bench.bar->GetDesiredSize().y == 0);

    add->Close();
    REQUIRE(column.Value()->RemoveChild(*bench.bar));
    bench.bar.Reset();
    REQUIRE(bench.Frame());
    CHECK(add->Open().Error() == ErrorCode::NotReady);
}

// 하위 메뉴 모양(Docs/Design/UiToolkit 41.1절 3 — UE SAssetFilterBar): 펼친 범주, 이름순 타입
// 범주, 나머지 범주, 범주 전체 켜고 끄기, 한 필터가 여러 범주에 드는 것.
TEST(ToolElements_FilterBarSubMenuLayout) {
    FilterBarBench bench;
    auto shaper =
        SharedPtr<test::ToolElementsTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<FilterBar>::TryMake(bench.allocator, bench.allocator, shaper.Value());
    auto root = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(made && root);
    constexpr TextLiteral common = Loc("Test.Filter.Common", "Common");
    constexpr TextLiteral geometry = Loc("Test.Filter.Geometry", "Geometry");
    constexpr TextLiteral audio = Loc("Test.Filter.Audio", "Audio");
    constexpr TextLiteral state = Loc("Test.Filter.State", "State");
    // 같은 범주를 두 번 적어도 한 번만 보인다.
    const Text more[] = {geometry, common};
    const FilterBarItem items[] = {
        {.name = FilterTestMesh, .category = common, .extraCategories = more, .isType = true},
        {.name = Loc("Test.Filter.Light", "Light"), .category = common, .isType = true},
        {.name = Loc("Test.Filter.Brush", "Brush"), .category = geometry, .isType = true},
        {.name = Loc("Test.Filter.Sound", "Sound"), .category = audio, .isType = true},
        {.name = Loc("Test.Filter.Modified", "Modified"), .category = state},
        {.name = Loc("Test.Filter.Hidden", "Hidden"), .category = state}};
    int32 changes = 0;
    REQUIRE(made.Value()->Construct(
        {.filters = items,
         .menuLayout = FilterBarMenuLayout::SubMenus,
         .expandedCategory = common,
         .onChanged = Delegate<void()>::CreateLambda([&changes]() noexcept { ++changes; })}));
    bench.root = root.Value();
    bench.bar = made.Value();
    FilterBar& bar = *bench.bar;
    REQUIRE(bench.root->TryAddChild(bench.bar));
    bench.app.SetRoot(bench.root);
    REQUIRE(bench.Frame());
    MenuAnchor& add = *bar.AddButton();
    const auto open = [&bench, &add]() noexcept { return bench.Click(add) && bench.Frame(); };
    REQUIRE(open());
    CHECK(FilterBarBench::CountHeadings(add) == 3);
    CHECK(FilterBarBench::HasHeading(add, "COMMON FILTERS") &&
          FilterBarBench::HasHeading(add, "TYPE FILTERS") &&
          FilterBarBench::HasHeading(add, "OTHER FILTERS"));
    // 펼친 범주는 전체 항목과 그 타입이고, 하위 메뉴로는 다시 나오지 않는다.
    MenuRow* all = FilterBarBench::FindRow(add, "Common Filters");
    REQUIRE(all && FilterBarBench::FindRow(add, "Mesh") && FilterBarBench::FindRow(add, "Light"));
    CHECK(!all->HasSubMenu() && !FilterBarBench::FindRow(add, "Common"));
    CHECK(!FilterBarBench::FindRow(add, "Brush"));
    // 타입 범주는 이름순(Audio, Geometry), 그 뒤가 나머지(State)다.
    const auto place = [&add](const MenuRow* row) noexcept {
        MenuPanel* panel = FilterBarBench::Panel(add);
        usize index = 0;
        while (index < panel->ChildCount() && panel->ChildAt(index) != row) {
            ++index;
        }

        return index;
    };
    MenuRow* audioRow = FilterBarBench::FindRow(add, "Audio");
    MenuRow* geometryRow = FilterBarBench::FindRow(add, "Geometry");
    MenuRow* stateRow = FilterBarBench::FindRow(add, "State");
    REQUIRE(audioRow && geometryRow && stateRow);
    CHECK(geometryRow->HasSubMenu() && geometryRow->CheckKind() == MenuCheckKind::Check);
    CHECK(place(audioRow) < place(geometryRow) && place(geometryRow) < place(stateRow));
    // 하위 메뉴 안의 타입도 이름순이다(Brush, Mesh).
    REQUIRE(geometryRow->OpenSubMenuFocused(0));
    REQUIRE(bench.Frame());
    const MenuRow* brush = FilterBarBench::FindRow(*geometryRow, "Brush");
    const MenuRow* mesh = FilterBarBench::FindRow(*geometryRow, "Mesh");
    MenuPanel* geometryPanel = FilterBarBench::Panel(*geometryRow);
    REQUIRE(brush && mesh && geometryPanel);
    CHECK(geometryPanel->ChildCount() == 2 && geometryPanel->ChildAt(0) == brush);

    // 전체 항목은 범주의 타입을 모두 더하고 한 번 알린다.
    REQUIRE(bench.Click(*all));
    CHECK(bar.IsEnabled(0) && bar.IsEnabled(1) && !bar.IsAdded(2) && changes == 1);
    REQUIRE(bench.Frame());
    REQUIRE(open());
    CHECK(FilterBarBench::FindRow(add, "Common Filters")->IsChecked());
    // Geometry에는 Mesh만 더해졌다. 일부만 더해진 타입 범주를 누르면 지운다.
    geometryRow = FilterBarBench::FindRow(add, "Geometry");
    REQUIRE(geometryRow);
    CHECK(!geometryRow->IsChecked() && geometryRow->IsUndetermined());
    REQUIRE(bench.Click(*geometryRow));
    CHECK(!bar.IsAdded(0) && bar.IsAdded(1) && changes == 2);

    // 나머지 범주는 일부만 더해졌으면 마저 더한다.
    REQUIRE(bar.AddFilter(4));
    REQUIRE(bench.Frame());
    REQUIRE(open());
    stateRow = FilterBarBench::FindRow(add, "State");
    REQUIRE(stateRow && stateRow->IsUndetermined());
    REQUIRE(bench.Click(*stateRow));
    CHECK(bar.IsAdded(4) && bar.IsAdded(5) && changes == 4);
    REQUIRE(bench.Frame());
    REQUIRE(open());
    stateRow = FilterBarBench::FindRow(add, "State");
    REQUIRE(stateRow && stateRow->IsChecked());
    REQUIRE(bench.Click(*stateRow));
    CHECK(!bar.IsAdded(4) && !bar.IsAdded(5) && changes == 5);
}

// 범주 묶기(Docs/Design/Localization 9.2c절 LZ2c3c1): 빈 범주 두 형태(빈 Text·FromValue(""))는 제목
// 없는 한 묶음이고, 글자가 같은 FromValue 범주 둘은 한 묶음이다(Text::IsIdentical — 깊은 비교).
TEST(ToolElements_FilterBarGroupsCategoriesByIdentity) {
    FilterBarBench bench;
    auto shaper =
        SharedPtr<test::ToolElementsTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<FilterBar>::TryMake(bench.allocator, bench.allocator, shaper.Value());
    auto root = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(made && root);
    const FilterBarItem items[] = {{Loc("Test.Filter.Alpha", "Alpha"), Text()},
                                   {Loc("Test.Filter.Beta", "Beta"), Text::FromValue("")},
                                   {Loc("Test.Filter.Gamma", "Gamma"), Text::FromValue("Group")},
                                   {Loc("Test.Filter.Delta", "Delta"), Text::FromValue("Group")}};
    REQUIRE(made.Value()->Construct({.filters = items}));
    bench.root = root.Value();
    bench.bar = made.Value();
    REQUIRE(bench.root->TryAddChild(bench.bar));
    bench.app.SetRoot(bench.root);
    REQUIRE(bench.Frame());
    MenuAnchor& add = *bench.bar->AddButton();
    REQUIRE(bench.Click(add) && add.IsOpen());
    REQUIRE(bench.Frame());
    CHECK(FilterBarBench::CountHeadings(add) == 1 &&
          FilterBarBench::CountHeadings(add, "GROUP") == 1);
    CHECK(FilterBarBench::FindRow(add, "Alpha") && FilterBarBench::FindRow(add, "Beta") &&
          FilterBarBench::FindRow(add, "Gamma") && FilterBarBench::FindRow(add, "Delta"));
    add.Close();
}

} // namespace rocks::ui
