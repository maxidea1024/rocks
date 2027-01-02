#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Layout/Overlay.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiCore/Styles/CoreStyles.h>

// 열 머리 시험이다(Docs/Design/UiToolkit 26.5절 — UE SHeaderRow): 고정·채움·수동 열 배치, 정렬 요청
// 순환(없음 → 오름, 내림 ↔ 오름)·정렬 불가 열, 숨기기·숨길 수 없는 열, 경계 끌기(Fill)와 열 바뀜
// 콜백, 원하는 높이.

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class HeaderTestShaper final : public TextShaper {
public:
    explicit HeaderTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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

constexpr float HeaderTestFontSize = 10.0f;
constexpr float HeaderTestWidth = 400.0f;

bool HeaderNear(float a, float b) noexcept {
    return math::Abs(a - b) <= 0.01f;
}

// element 아래의 글자를 칸 순서로 labels에 모은다(모으지 못하면 거짓).
bool FindHeaderLabels(Element& element, Array<TextLabel*>& labels) noexcept {
    for (usize at = 0; at < element.ChildCount(); ++at) {
        Element* child = element.ChildAt(at);
        auto* label = ElementCast<TextLabel>(child);
        if (label != nullptr && !labels.TryPushBack(label)) {
            return false;
        }

        if (label == nullptr && child != nullptr && !FindHeaderLabels(*child, labels)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(UiFramework_HeaderRowLaysOutSortsHidesAndResizesColumns) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(header.AddColumn({.id = "Visible",
                              .sizing = HeaderColumnSizing::Fixed,
                              .width = 24,
                              .sortable = false,
                              .hideable = false}));
    REQUIRE(header.AddColumn({.id = "Label", .label = Text::FromValue("Item Label")}));
    REQUIRE(header.AddColumn({.id = "Type",
                              .label = Text::FromValue("Type"),
                              .sizing = HeaderColumnSizing::Manual,
                              .width = 120}));
    CHECK(header.AddColumn({.id = "Type"}).Error() == ErrorCode::InvalidArgument);
    CHECK(header.FindColumn("Label").Value() == 1 && header.ColumnId(2) == "Type");
    int changes = 0;
    header.SetOnColumnsChanged(Delegate<void()>::CreateLambda([&]() noexcept { ++changes; }));
    Application app(allocator);
    app.SetRoot(made.Value());
    const auto layout = [&]() noexcept {
        auto updated = app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 40}, {}), 1);
        return static_cast<bool>(updated);
    };
    REQUIRE(layout());
    // 칸 높이 24 + 구분선 2. 경계 1 × 2를 뺀 나머지가 채움 열이다(400 − 2 − 24 − 120 = 254).
    CHECK(header.ComputeDesiredSize(1).y == 26.0f);
    CHECK(HeaderNear(header.ColumnLayout(0).width, 24) && header.ColumnLayout(0).x == 0);
    CHECK(header.ColumnLayout(1).x == 25.0f && HeaderNear(header.ColumnLayout(1).width, 254));
    CHECK(header.ColumnLayout(2).x == 280.0f && HeaderNear(header.ColumnLayout(2).width, 120));

    // 정렬: 없음 → 오름, 앱이 상태를 돌려 둔 뒤 오름 → 내림. 정렬 불가 열은 요청하지 않는다.
    usize sortedColumn = 99;
    ColumnSortMode requested = ColumnSortMode::None;
    header.SetOnSort(
        HeaderRow::SortRequest::CreateLambda([&](usize column, ColumnSortMode mode) noexcept {
            sortedColumn = column;
            requested = mode;
        }));
    header.RequestSort(1);
    CHECK(sortedColumn == 1 && requested == ColumnSortMode::Ascending);
    REQUIRE(header.SetSortMode(1, ColumnSortMode::Ascending));
    header.RequestSort(1);
    CHECK(requested == ColumnSortMode::Descending);
    sortedColumn = 99;
    header.RequestSort(0);
    CHECK(sortedColumn == 99);

    // 경계 끌기(Fill): Label | Type 경계를 20 왼쪽으로 — Type이 140, Label이 234.
    REQUIRE(app.RoutePointer({.type = PointerEventType::Down, .position = {279.5f, 10}}));
    (void)app.RoutePointer({.type = PointerEventType::Move, .position = {259.5f, 10}});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = {259.5f, 10}});
    REQUIRE(layout());
    CHECK(HeaderNear(header.ColumnLayout(2).width, 140));
    CHECK(HeaderNear(header.ColumnLayout(1).width, 234));
    CHECK(changes > 0);

    // 숨기기: Type을 숨기면 채움 열이 넓어진다. 숨길 수 없는 열은 거부한다.
    const int before = changes;
    REQUIRE(header.SetColumnVisible(2, false));
    REQUIRE(layout());
    CHECK(!header.ColumnLayout(2).visible && changes == before + 1);
    CHECK(HeaderNear(header.ColumnLayout(1).width, HeaderTestWidth - 1 - 24));
    CHECK(header.SetColumnVisible(0, false).Error() == ErrorCode::InvalidArgument);
    app.SetRoot({});
}

// 열이 머리 글자보다 좁으면 "…"로 줄이고 정렬 화살표는 칸 안에 남긴다. 넓은 열의 글자는 그대로다.
TEST(UiFramework_HeaderRowShortensALabelWiderThanItsColumn) {
    constexpr float NarrowWidth = 60.0f;
    constexpr float WideWidth = 200.0f;
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(header.AddColumn({.id = "Narrow",
                              .label = Text::FromValue("Distance Attenuation"),
                              .sizing = HeaderColumnSizing::Fixed,
                              .width = NarrowWidth}));
    REQUIRE(header.AddColumn({.id = "Wide",
                              .label = Text::FromValue("Distance"),
                              .sizing = HeaderColumnSizing::Fixed,
                              .width = WideWidth}));
    REQUIRE(header.SetSortMode(0, ColumnSortMode::Ascending));
    Application app(allocator);
    app.SetRoot(made.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 40}, {}), 1));

    Array<TextLabel*> labels(allocator);
    REQUIRE(FindHeaderLabels(header, labels));
    REQUIRE(labels.Size() == 2);
    CHECK(labels[0]->IsTruncated());
    CHECK(labels[0]->GetGeometry().size.x < NarrowWidth);
    CHECK(!labels[1]->IsTruncated());
    app.SetRoot({});
}

// 열 폭의 합이 머리보다 좁으면 마지막 열 오른쪽도 열 바탕으로 칠한다(머리 줄이 끊겨 보이지 않게).
TEST(UiFramework_HeaderRowPaintsTheRestLikeAColumn) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    constexpr float ColumnWidth = 120.0f;
    REQUIRE(header.AddColumn({.id = "Type",
                              .label = Text::FromValue("Type"),
                              .sizing = HeaderColumnSizing::Fixed,
                              .width = ColumnWidth}));
    Application app(allocator);
    app.SetRoot(made.Value());
    const auto countReaching = [&](float width) noexcept {
        PaintList list(allocator);
        int32 found = 0;
        if (!app.UpdatePaintCache(Geometry::Root({width, 40}, {}), 1) || !header.OnPaint(list, 0)) {
            return -1;
        }

        // 바탕·구분선은 왼쪽 끝에서 시작한다. 남은 자리는 열 뒤에서 시작해 오른쪽 끝에 닿는다.
        for (const PaintBox& box : list.Boxes()) {
            const float left = box.geometry.render.Apply({}).x;
            found += left >= ColumnWidth && HeaderNear(left + box.geometry.size.x, width) ? 1 : 0;
        }

        return found;
    };
    CHECK(countReaching(HeaderTestWidth) == 1);
    CHECK(countReaching(ColumnWidth) == 0);
    app.SetRoot({});
}

// Shift를 누르고 누른 열은 보조 정렬로 더하고, 정렬하던 열은 제 차례를 지킨다. Shift 없이 누르면
// 주 정렬이다.
TEST(UiFramework_HeaderRowAddsASecondarySortWithShift) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(header.AddColumn({.id = "Name", .label = Text::FromValue("Name")}));
    REQUIRE(header.AddColumn({.id = "Type", .label = Text::FromValue("Type")}));
    usize column = 99;
    ColumnSortMode mode = ColumnSortMode::None;
    ColumnSortPriority priority = ColumnSortPriority::Primary;
    header.SetOnMultiSort(HeaderRow::MultiSortRequest::CreateLambda(
        [&](usize at, ColumnSortMode next, ColumnSortPriority order) noexcept {
            column = at;
            mode = next;
            priority = order;
            (void)header.SetSortMode(at, next);
            (void)header.SetSortPriority(at, order);
        }));
    Application app(allocator);
    app.SetRoot(made.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 40}, {}), 1));
    const auto click = [&](float x) noexcept {
        return app.RoutePointer({.type = PointerEventType::Down, .position = {x, 10}}) &&
               app.RoutePointer({.type = PointerEventType::Up, .position = {x, 10}});
    };
    REQUIRE(click(50));
    CHECK(column == 0 && mode == ColumnSortMode::Ascending);
    CHECK(priority == ColumnSortPriority::Primary);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(click(300));
    CHECK(column == 1 && mode == ColumnSortMode::Ascending);
    CHECK(priority == ColumnSortPriority::Secondary);
    REQUIRE(click(300));
    CHECK(mode == ColumnSortMode::Descending && priority == ColumnSortPriority::Secondary);
    REQUIRE(click(50));
    CHECK(column == 0 && mode == ColumnSortMode::Descending);
    CHECK(priority == ColumnSortPriority::Primary);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    REQUIRE(click(300));
    CHECK(column == 1 && priority == ColumnSortPriority::Primary);
    CHECK(header.GetSortPriority(1) == ColumnSortPriority::Primary);
    CHECK(header.SetSortPriority(2, ColumnSortPriority::Primary).Error() ==
          ErrorCode::InvalidArgument);
    app.SetRoot({});
}

// 툴팁을 정하지 않은 머리 칸은 열 이름을 툴팁으로 보인다.
TEST(UiFramework_HeaderRowUsesTheColumnNameAsToolTip) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(header.AddColumn({.id = "Name", .label = Text::FromValue("Name")}));
    REQUIRE(header.AddColumn({.id = "Type",
                              .label = Text::FromValue("Type"),
                              .toolTip = Text::FromValue("The class of the asset")}));
    Array<TextLabel*> labels(allocator);
    REQUIRE(FindHeaderLabels(header, labels));
    REQUIRE(labels.Size() == 2);
    const auto toolTipOf = [&](TextLabel& label, String& out) noexcept {
        for (const Element* at = &label; at != nullptr; at = at->Parent()) {
            if (at->GetToolTipText(out) && !out.IsEmpty()) {
                return true;
            }
        }

        return false;
    };
    String shown(allocator);
    REQUIRE(toolTipOf(*labels[0], shown));
    CHECK(shown.View() == "Name");
    shown.Clear();
    REQUIRE(toolTipOf(*labels[1], shown));
    CHECK(shown.View() == "The class of the asset");
}

// 일부 열만 보이면 전체 항목이 미정이고, 열 하나의 메뉴에도 같은 목록을 하위 메뉴로 붙인다.
TEST(UiFramework_HeaderRowMarksPartlyShownColumnsAndExtendsColumnMenus) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && root);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(header.AddColumn({.id = "Name", .label = Text::FromValue("Name")}));
    REQUIRE(header.AddColumn({.id = "Type", .label = Text::FromValue("Type")}));
    REQUIRE(root.Value()->TryAddChild(made.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 200}, {}), 1));
    header.SetCanSelectColumns(true);
    const auto firstRow = [&](MenuRow*& found) noexcept {
        found = nullptr;
        Element* const panel = header.ColumnMenu()->MenuContent();
        for (usize at = 0; panel != nullptr && found == nullptr && at < panel->ChildCount(); ++at) {
            found = ElementCast<MenuRow>(panel->ChildAt(at));
        }

        return found != nullptr;
    };
    MenuRow* all = nullptr;
    REQUIRE(header.OpenColumnMenu({50, 5}));
    REQUIRE(firstRow(all));
    CHECK(all->IsChecked() && !all->IsUndetermined());
    header.ColumnMenu()->Close();
    REQUIRE(header.SetColumnVisible(1, false));
    REQUIRE(header.OpenColumnMenu({50, 5}));
    REQUIRE(firstRow(all));
    CHECK(!all->IsChecked() && all->IsUndetermined() && all->LabelText() == "Select: All");
    CHECK(all->GetAccessibleState().checked == AccessibleCheck::Mixed);
    header.ColumnMenu()->Close();

    auto context = MenuContext::ForElement(allocator, header, shaper.Value(), *header.ColumnMenu());
    REQUIRE(context);
    const auto rowCount = [&]() noexcept -> usize {
        MenuBuilder menu(context.Value(), header.ColumnMenu());
        menu.AddEntry(Text::FromValue("Own"), {});
        header.AddSelectColumnsMenu(menu);
        auto panel = menu.MakePanel();
        usize rows = 0;
        for (usize at = 0; panel && at < panel.Value()->ChildCount(); ++at) {
            rows += ElementCast<MenuRow>(panel.Value()->ChildAt(at)) != nullptr ? 1 : 0;
        }

        return rows;
    };
    CHECK(rowCount() == 2);
    header.SetCanSelectColumns(false);
    CHECK(rowCount() == 1);
    app.SetRoot({});
}

TEST(UiFramework_HeaderRowOpensColumnMenuOnRightReleaseAndTogglesAll) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && root);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(header.AddColumn({.id = "Visible",
                              .sizing = HeaderColumnSizing::Fixed,
                              .width = 24,
                              .sortable = false,
                              .hideable = false}));
    REQUIRE(header.AddColumn({.id = "Label", .label = Text::FromValue("Item Label")}));
    REQUIRE(header.AddColumn({.id = "Type", .label = Text::FromValue("Type")}));
    REQUIRE(root.Value()->TryAddChild(made.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto layout = [&]() noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 200}, {}), 1));
    };
    REQUIRE(layout());
    // 열 선택이 꺼져 있으면 오른쪽 놓기에 메뉴가 없다.
    PointerEvent press{
        .type = PointerEventType::Down, .position = {100, 10}, .button = input::MouseButton::Right};
    PointerEvent release = press;
    release.type = PointerEventType::Up;
    (void)app.RoutePointer(press);
    (void)app.RoutePointer(release);
    REQUIRE(header.ColumnMenu());
    CHECK(!header.ColumnMenu()->IsOpen());
    CHECK(header.OpenColumnMenu({100, 10}).Error() == ErrorCode::NotReady);
    // 켜면 놓은 자리에 연다(UE OnMouseButtonUp — 왼쪽 위가 그 지점).
    header.SetCanSelectColumns(true);
    (void)app.RoutePointer(press);
    (void)app.RoutePointer(release);
    REQUIRE(header.ColumnMenu()->IsOpen());
    REQUIRE(layout());
    CHECK(header.ColumnMenu()->MenuPosition().Value() == Vec2(100, 10));
    CHECK(header.ColumnMenu()->MenuContent() != nullptr);
    header.ColumnMenu()->Close();
    // 모두 보이면 숨길 수 있는 열을 모두 숨기고(숨길 수 없는 열은 남는다), 다시 부르면 모두 보인다.
    header.ToggleAllColumns();
    CHECK(header.IsColumnVisible(0) && !header.IsColumnVisible(1) && !header.IsColumnVisible(2));
    header.ToggleAllColumns();
    CHECK(header.IsColumnVisible(1) && header.IsColumnVisible(2));
    // 끄면 열린 메뉴도 닫는다.
    REQUIRE(header.OpenColumnMenu({50, 5}));
    header.SetCanSelectColumns(false);
    CHECK(!header.ColumnMenu()->IsOpen());
    app.SetRoot({});
}

// 열의 메뉴 단추는 머리 칸에 마우스가 있거나 메뉴가 열려 있을 때만 보이고, 누르면 메뉴만 연다.
TEST(UiFramework_HeaderRowShowsColumnMenuButtonOnHover) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && root);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(header.AddColumn({.id = "Label", .label = Text::FromValue("Label")}));
    auto content = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(content);
    REQUIRE(header.AddColumn({.id = "Blend", .content = content.Value()}));
    REQUIRE(root.Value()->TryAddChild(made.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto layout = [&]() noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 200}, {}), 1));
    };
    int sorted = 0;
    header.SetOnSort(HeaderRow::SortRequest::CreateLambda(
        [&sorted](usize, ColumnSortMode) noexcept { ++sorted; }));
    int opened = 0;
    const auto makeMenu = [&]() noexcept {
        ++opened;
        auto menu = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        return menu ? Result<SharedPtr<Element>>::Success(menu.Value())
                    : Result<SharedPtr<Element>>::Failure(menu.Error());
    };
    CHECK(header.SetColumnMenu(2, MenuAnchor::MenuFactory::CreateLambda(makeMenu)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(header.ColumnMenuButton(1) == nullptr && header.ColumnMenuButton(2) == nullptr);
    REQUIRE(header.SetColumnMenu(1, MenuAnchor::MenuFactory::CreateLambda(makeMenu)));
    REQUIRE(layout());
    MenuAnchor* const button = header.ColumnMenuButton(1);
    REQUIRE(button != nullptr);
    CHECK(button->GetVisibility() == Visibility::Collapsed);
    const HeaderColumnLayout place = header.ColumnLayout(1);
    // 칸 여백 4를 뺀 폭을 내용이 모두 채운다.
    CHECK(HeaderNear(content.Value()->GetGeometry().size.x, place.width - 8));

    // 마우스가 들어오면 오른쪽 끝에 폭 14로 보인다.
    const float rowHeight = header.GetDesiredSize().y;
    (void)app.RoutePointer(
        {.type = PointerEventType::Move, .position = {place.x + place.width - 20, 10}});
    REQUIRE(layout());
    CHECK(button->GetVisibility() == Visibility::Visible &&
          HeaderNear(button->GetGeometry().size.x, 14));
    CHECK(content.Value()->GetGeometry().size.x < place.width - 8 - 13);
    CHECK(HeaderNear(header.GetDesiredSize().y, rowHeight));
    const Vec2 center = button->GetGeometry().render.Apply(button->GetGeometry().size * 0.5f);
    CHECK(HeaderNear(center.x, place.x + place.width - 4 - 7));
    // 단추는 방금 나타났으므로 다음 이동이 그 위의 hover를 정한다.
    (void)app.RoutePointer({.type = PointerEventType::Move, .position = center});
    (void)app.RoutePointer(
        {.type = PointerEventType::Down, .position = center, .button = input::MouseButton::Left});
    (void)app.RoutePointer(
        {.type = PointerEventType::Up, .position = center, .button = input::MouseButton::Left});
    REQUIRE(layout());
    CHECK(button->IsOpen() && opened == 1 && sorted == 0);

    // 메뉴가 열려 있으면 마우스가 나가도 남고, 닫으면 사라진다.
    (void)app.RoutePointer({.type = PointerEventType::Move, .position = {20, 10}});
    CHECK(button->GetVisibility() == Visibility::Visible);
    button->Close();
    CHECK(button->GetVisibility() == Visibility::Collapsed);

    // 빈 함수를 주면 단추가 없다.
    REQUIRE(header.SetColumnMenu(1, {}));
    REQUIRE(layout());
    CHECK(header.ColumnMenuButton(1) == nullptr);
    app.SetRoot({});
}

// 끝에 맞춘 열은 메뉴 단추가 있어도 내용이 끝에 있고, 단추가 나오면 그 앞으로 물러난다.
TEST(UiFramework_HeaderRowKeepsAlignmentWithColumnMenu) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    auto content = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && made && content);
    REQUIRE(content.Value()->BindText(Text::FromValue("Size"), shaper.Value(),
                                      {.size = HeaderTestFontSize}));
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(
        header.AddColumn({.id = "Size", .align = StackAlignment::End, .content = content.Value()}));
    REQUIRE(header.SetColumnMenu(0, MenuAnchor::MenuFactory::CreateLambda([]() noexcept {
                                     return Result<SharedPtr<Element>>::Failure(
                                         ErrorCode::Unsupported);
                                 })));
    Application app(allocator);
    app.SetRoot(made.Value());
    const auto end = [&]() noexcept {
        (void)app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 40}, {}), 1);
        const Geometry& geometry = content.Value()->GetGeometry();
        return geometry.render.Apply(geometry.size).x;
    };
    const float hidden = end();
    const HeaderColumnLayout shown = header.ColumnLayout(0);
    CHECK(HeaderNear(hidden, shown.x + shown.width - 4) &&
          content.Value()->GetGeometry().size.x < shown.width * 0.5f);
    (void)app.RoutePointer({.type = PointerEventType::Move, .position = {shown.x + 20, 10}});
    CHECK(end() < hidden - 13);
    app.SetRoot({});
}

// 경계는 바로 앞 열만 끈다(Rocks — UE는 앞 열이 고정이면 더 앞 열을 키워 경계 쪽 열이 밀려난다).
// 판정 띠가 머리 칸(정렬 버튼)과 겹친 자리의 누름도 끌기를 시작한다(미리보기 — 커서와 같은 판정).
TEST(UiFramework_HeaderRowBoundaryResizesOnlyTheColumnBeforeIt) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize));
    REQUIRE(header.AddColumn({.id = "Name", .label = Text::FromValue("Name"), .width = 1.0f}));
    REQUIRE(header.AddColumn({.id = "Type",
                              .label = Text::FromValue("Type"),
                              .sizing = HeaderColumnSizing::Fixed,
                              .width = 80}));
    REQUIRE(header.AddColumn({.id = "Path", .label = Text::FromValue("Path"), .width = 1.0f}));
    Application app(allocator);
    app.SetRoot(made.Value());
    const auto layout = [&]() noexcept {
        auto updated = app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 40}, {}), 1);
        return static_cast<bool>(updated);
    };
    REQUIRE(layout());
    const float name = header.ColumnLayout(0).width;
    const float path = header.ColumnLayout(2).width;
    const float typeEnd = header.ColumnLayout(1).x + header.ColumnLayout(1).width;

    // Type(고정) | Path 경계는 손잡이가 아니다 — 끌어도 Name이 커지지 않는다.
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = {typeEnd + 0.5f, 10}});
    (void)app.RoutePointer({.type = PointerEventType::Move, .position = {typeEnd + 30.5f, 10}});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = {typeEnd + 30.5f, 10}});
    REQUIRE(layout());
    CHECK(HeaderNear(header.ColumnLayout(0).width, name));
    CHECK(HeaderNear(header.ColumnLayout(1).width, 80));

    // Name | Type 경계를 Type 칸 쪽으로 2 px 들어간 자리(판정 띠 안)에서 누르면 끌기가 시작된다 —
    // Name이 20 줄고 고정 Type은 그대로, 뒤 채움 열 Path가 받는다.
    const float nameEnd = header.ColumnLayout(0).x + header.ColumnLayout(0).width;
    const float press = nameEnd + HeaderColumnBoundarySize + 1.5f;
    REQUIRE(app.RoutePointer({.type = PointerEventType::Down, .position = {press, 10}}));
    (void)app.RoutePointer({.type = PointerEventType::Move, .position = {press - 20, 10}});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = {press - 20, 10}});
    REQUIRE(layout());
    CHECK(HeaderNear(header.ColumnLayout(0).width, name - 20));
    CHECK(HeaderNear(header.ColumnLayout(1).width, 80));
    CHECK(HeaderNear(header.ColumnLayout(2).width, path + 20));
    app.SetRoot({});
}

TEST(UiFramework_HeaderRowBoundaryDoubleClickFitsColumnToContent) {
    // 경계 두 번 누르기는 질의한 데이터 폭(화면 밖 행 포함 — 질의가 정한다)과 머리 글자 폭 중 큰
    // 쪽으로 앞 열을 맞춘다. 정렬은 바뀌지 않고, 손으로 바꾼 뒤 다시 하면 같은 폭으로 돌아오며,
    // 질의가 실패하면 폭을 그대로 둔다(Docs/Design/UiToolkit 26.5절 — UE SHeaderRow 열 맞춤).
    constexpr float ContentWidth = 90.0f;
    constexpr float NarrowContentWidth = 4.0f;
    constexpr float ManualDrag = 40.0f;
    SystemAllocator allocator;
    auto shaper = SharedPtr<HeaderTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    HeaderRow& header = *made.Value();
    REQUIRE(header.Initialize(HeaderTestFontSize, SplitterResizeMode::Independent));
    REQUIRE(header.AddColumn({.id = "Name",
                              .label = Text::FromValue("Name"),
                              .sizing = HeaderColumnSizing::Manual,
                              .width = 150}));
    REQUIRE(header.AddColumn({.id = "Type",
                              .label = Text::FromValue("Type"),
                              .sizing = HeaderColumnSizing::Manual,
                              .width = 100}));
    REQUIRE(header.SetSortMode(0, ColumnSortMode::Ascending));
    usize sorts = 0;
    header.SetOnSort(HeaderRow::SortRequest::CreateLambda(
        [&sorts](usize, ColumnSortMode) noexcept { ++sorts; }));
    usize queries = 0;
    float content = ContentWidth;
    bool failQuery = false;
    header.SetOnGetColumnContentWidth(HeaderRow::ColumnContentWidthQuery::CreateLambda(
        [&](usize column) noexcept -> Result<float> {
            ++queries;
            if (failQuery) {
                return Result<float>::Failure(ErrorCode::IoError);
            }

            return Result<float>::Success(column == 0 ? content : 0.0f);
        }));
    Application app(allocator);
    app.SetRoot(made.Value());
    const auto layout = [&]() noexcept {
        auto updated = app.UpdatePaintCache(Geometry::Root({HeaderTestWidth, 40}, {}), 1);
        return static_cast<bool>(updated);
    };
    const auto boundary = [&]() noexcept {
        return header.ColumnLayout(0).x + header.ColumnLayout(0).width + HeaderColumnBoundarySize +
               1.5f;
    };
    const auto doubleClick = [&](float x) noexcept {
        (void)app.RoutePointer({.type = PointerEventType::Down, .position = {x, 10}});
        (void)app.RoutePointer({.type = PointerEventType::Up, .position = {x, 10}});
        (void)app.RoutePointer(
            {.type = PointerEventType::Down, .position = {x, 10}, .clickCount = 2});
        (void)app.RoutePointer({.type = PointerEventType::Up, .position = {x, 10}});
    };
    REQUIRE(layout());
    REQUIRE(HeaderNear(header.ColumnLayout(0).width, 150));

    // 데이터 폭이 머리 글자보다 넓으면 데이터 폭으로 줄어든다.
    doubleClick(boundary());
    REQUIRE(layout());
    CHECK(queries != 0);
    const float fitted = header.ColumnLayout(0).width;
    CHECK(HeaderNear(fitted, ContentWidth));
    CHECK(HeaderNear(header.ColumnLayout(1).width, 100));
    CHECK(sorts == 0 && header.GetSortMode(0) == ColumnSortMode::Ascending);

    // 손으로 넓힌 뒤 다시 두 번 누르면 같은 폭으로 돌아온다.
    const float press = boundary();
    REQUIRE(app.RoutePointer({.type = PointerEventType::Down, .position = {press, 10}}));
    (void)app.RoutePointer({.type = PointerEventType::Move, .position = {press + ManualDrag, 10}});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = {press + ManualDrag, 10}});
    REQUIRE(layout());
    CHECK(HeaderNear(header.ColumnLayout(0).width, fitted + ManualDrag));
    doubleClick(boundary());
    REQUIRE(layout());
    CHECK(HeaderNear(header.ColumnLayout(0).width, fitted));

    // 데이터가 머리 글자보다 좁으면 머리 글자 폭(데이터 폭보다 넓다)에 맞춘다.
    content = NarrowContentWidth;
    doubleClick(boundary());
    REQUIRE(layout());
    const float headerFit = header.ColumnLayout(0).width;
    CHECK(headerFit > NarrowContentWidth && headerFit < fitted);

    // 질의가 실패하면 폭을 그대로 둔다(Warning).
    failQuery = true;
    const usize asked = queries;
    doubleClick(boundary());
    REQUIRE(layout());
    CHECK(queries > asked);
    CHECK(HeaderNear(header.ColumnLayout(0).width, headerFit));
    CHECK(sorts == 0 && header.GetSortMode(0) == ColumnSortMode::Ascending);
    app.SetRoot({});
}

} // namespace rocks::ui
