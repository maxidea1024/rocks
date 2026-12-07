#include "HeaderColumnCell.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr StringView HeaderRowStyleKey = "TableView.Header";
// 열 메뉴 첫 항목이다(UE SHeaderRow GetToggleAllColumnsText — 모두 보이면 None).
constexpr StringView SelectAllColumnsLabel = "Select: All";
constexpr StringView SelectNoColumnsLabel = "Select: None";
constexpr LogCategory LogHeaderRow{"UiFramework.HeaderRow"};

bool IsValidHeaderLength(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

} // namespace

HeaderRow::HeaderRow(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)),
      style_(DefaultHeaderRowStyle()), columns_(allocator) {
}

HeaderRow::~HeaderRow() noexcept = default;

Result<void> HeaderRow::Initialize(float fontSize, SplitterResizeMode resizeMode) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(fontSize) || fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto split = SharedPtr<Splitter>::TryMake(allocator_, allocator_);
    if (!split) {
        return Result<void>::Failure(split.Error());
    }

    split.Value()->SetResizeMode(resizeMode);
    auto ready = split.Value()->SetMinimumSlotSize(0.0f);
    if (ready) {
        ready = split.Value()->SetStyle(style_.splitter);
    }

    if (ready) {
        ready = TryAddChild(split.Value());
    }

    auto menu = ready ? MenuAnchor::MakeContextAnchor(allocator_)
                      : Result<SharedPtr<MenuAnchor>>::Failure(ready.Error());
    if (menu) {
        ready = TryAddChild(menu.Value());
    } else {
        ready = Result<void>::Failure(menu.Error());
    }

    if (!ready) {
        return ready;
    }

    menu.Value()->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &HeaderRow::MakeColumnMenu));
    split.Value()->SetOnGetMaxSlotSize(
        Splitter::MaxSlotSizeQuery::CreateRaw(this, &HeaderRow::MeasureColumn));
    columnMenu_ = menu.Value();
    fontSize_ = fontSize;
    splitter_ = split.Value();
    initialized_ = true;
    return Result<void>::Success();
}

Result<usize> HeaderRow::AddColumn(const HeaderColumnArgs& args) noexcept {
    if (!initialized_) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    if (args.id.IsEmpty() || FindColumn(args.id) || !IsValidHeaderLength(args.width) ||
        !IsValidHeaderLength(args.minWidth)) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    Column column(allocator_);
    auto cell = SharedPtr<HeaderColumnCell>::TryMake(allocator_, allocator_);
    if (!cell || !column.id.TryAssign(args.id) || !column.label.TryAssign(args.label) ||
        !column.toolTip.TryAssign(args.toolTip)) {
        return Result<usize>::Failure(ErrorCode::OutOfMemory);
    }

    SharedPtr<Element> label = args.content;
    if (!label && !args.label.IsEmpty()) {
        auto made = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
        Text text = Text::FromValue(args.label);
        if (!made || !text.IsValid()) {
            return Result<usize>::Failure(ErrorCode::OutOfMemory);
        }

        auto shaped = shaper_->Shape(*made.Value(), text, fontSize_);
        if (!shaped) {
            return Result<usize>::Failure(shaped.Error());
        }

        label = made.Value();
    }

    auto ready = cell.Value()->Initialize(label, args.align);
    if (!ready) {
        return Result<usize>::Failure(ready.Error());
    }

    const usize index = columns_.Size();
    HeaderColumnCell& head = *cell.Value();
    head.ApplyHeaderStyle(style_);
    head.SetSortMode(args.sortMode);
    head.SetOnClicked(
        Delegate<void()>::CreateLambda([this, index]() noexcept { RequestSort(index); }));
    if (!args.toolTip.IsEmpty()) {
        ready = head.SetToolTipFactory(Element::ToolTipFactory::CreateLambda(
            [this, index]() noexcept { return MakeColumnToolTip(index); }));
        if (!ready) {
            return Result<usize>::Failure(ready.Error());
        }
    }

    // 채움 열은 비율 칸, 고정·수동 열은 내용 크기 칸(칸이 그 폭을 원한다)이다. 끌기는 늘 콜백으로
    // 받아 열 바뀜을 알린다.
    SplitterSlotArgs slot;
    slot.minSize = args.minWidth;
    slot.onResized = Delegate<void(float)>::CreateLambda(
        [this, index](float value) noexcept { HandleResized(index, value); });
    if (args.sizing == HeaderColumnSizing::Fill) {
        slot.value = args.width;
    } else {
        slot.sizeRule = SplitterSizeRule::SizeToContent;
        slot.resizable = args.sizing == HeaderColumnSizing::Manual;
        head.SetFixedWidth(args.width);
    }

    if (!args.visible) {
        head.SetVisibility(Visibility::Collapsed);
    }

    column.sizing = args.sizing;
    column.width = args.width;
    column.sortable = args.sortable;
    column.sortMode = args.sortMode;
    column.hideable = args.hideable;
    column.visible = args.visible;
    column.cell = cell.Value();
    auto reserved = columns_.TryEnsureCapacity(columns_.Size() + 1);
    if (reserved) {
        reserved = splitter_->AddSlot(cell.Value(), Move(slot));
    }

    if (!reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    (void)columns_.TryPushBack(Move(column));
    InvalidateLayout();
    return Result<usize>::Success(index);
}

usize HeaderRow::ColumnCount() const noexcept {
    return columns_.Size();
}

Optional<usize> HeaderRow::FindColumn(StringView id) const noexcept {
    for (usize i = 0; i < columns_.Size(); ++i) {
        if (columns_[i].id.View() == id) {
            return i;
        }
    }

    return {};
}

StringView HeaderRow::ColumnId(usize column) const noexcept {
    return column < columns_.Size() ? columns_[column].id.View() : StringView{};
}

Result<void> HeaderRow::SetSortMode(usize column, ColumnSortMode mode) noexcept {
    if (column >= columns_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    columns_[column].sortMode = mode;
    columns_[column].cell->SetSortMode(mode);
    return Result<void>::Success();
}

ColumnSortMode HeaderRow::GetSortMode(usize column) const noexcept {
    return column < columns_.Size() ? columns_[column].sortMode : ColumnSortMode::None;
}

Result<void> HeaderRow::SetColumnVisible(usize column, bool visible) noexcept {
    if (column >= columns_.Size() || (!visible && !columns_[column].hideable)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (columns_[column].visible != visible) {
        columns_[column].visible = visible;
        columns_[column].cell->SetVisibility(visible ? Visibility::Visible : Visibility::Collapsed);
        InvalidateLayout();
        columnsChanged_.ExecuteIfBound();
    }

    return Result<void>::Success();
}

bool HeaderRow::IsColumnVisible(usize column) const noexcept {
    return column < columns_.Size() && columns_[column].visible;
}

bool HeaderRow::IsColumnHideable(usize column) const noexcept {
    return column < columns_.Size() && columns_[column].hideable;
}

HeaderColumnLayout HeaderRow::ColumnLayout(usize column) const noexcept {
    if (column >= columns_.Size() || !columns_[column].visible) {
        return {};
    }

    return {.x = splitter_->SlotOffset(column),
            .width = splitter_->SlotLength(column),
            .visible = true};
}

Result<void> HeaderRow::SetScrollBarReserve(float width) noexcept {
    if (!math::IsFinite(width) || width < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (width != scrollBarReserve_) {
        scrollBarReserve_ = width;
        InvalidateLayout();
        columnsChanged_.ExecuteIfBound();
    }

    return Result<void>::Success();
}

float HeaderRow::GetScrollBarReserve() const noexcept {
    return scrollBarReserve_;
}

void HeaderRow::SetOnSort(SortRequest&& callback) noexcept {
    sort_ = Move(callback);
}

void HeaderRow::SetOnGetColumnContentWidth(ColumnContentWidthQuery&& query) noexcept {
    contentWidth_ = Move(query);
}

Optional<Vec2> HeaderRow::MeasureColumn(usize column) noexcept {
    if (!contentWidth_.IsBound() || column >= columns_.Size()) {
        return {};
    }

    auto width = contentWidth_.Execute(column);
    if (!width || !IsValidHeaderLength(width.Value())) {
        Log::Warning(LogHeaderRow, "Could not measure column {Column}: {Error}", ColumnId(column),
                     ErrorCodeName(width ? ErrorCode::InvalidArgument : width.Error()));
        return {};
    }

    const float headerWidth = columns_[column].cell->ContentWidth();
    return Vec2{math::Ceil(math::Max(headerWidth, width.Value())), 0};
}

void HeaderRow::SetOnColumnsChanged(Delegate<void()>&& callback) noexcept {
    columnsChanged_ = Move(callback);
}

void HeaderRow::RequestSort(usize column) noexcept {
    if (column >= columns_.Size() || !columns_[column].sortable || !sort_.IsBound()) {
        return;
    }

    // 없음이면 오름(UE InitialSortMode 기본 Ascending), 그 뒤 내림 ↔ 오름이다(UE ApplySortMode).
    const ColumnSortMode current = columns_[column].sortMode;
    const ColumnSortMode next = current == ColumnSortMode::Ascending ? ColumnSortMode::Descending
                                                                     : ColumnSortMode::Ascending;
    sort_.Execute(column, next);
}

void HeaderRow::HandleResized(usize column, float value) noexcept {
    // 채움 열은 새 무게, 수동 열은 새 폭이다.
    Column& target = columns_[column];
    if (target.sizing == HeaderColumnSizing::Fill) {
        (void)splitter_->SetSlotValue(column, value);
    } else {
        target.cell->SetFixedWidth(value);
    }

    target.width = value;
    InvalidateLayout();
    columnsChanged_.ExecuteIfBound();
}

Result<SharedPtr<Element>> HeaderRow::MakeColumnToolTip(usize column) noexcept {
    if (column >= columns_.Size() || columns_[column].toolTip.IsEmpty()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    Text text = Text::FromValue(columns_[column].toolTip.View());
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !text.IsValid() || !tip) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto shaped = shaper_->Shape(*label.Value(), text, DefaultToolTipStyle().text.font.size);
    if (shaped) {
        shaped = tip.Value()->Construct({.text = label.Value()});
    }

    if (!shaped) {
        return Result<SharedPtr<Element>>::Failure(shaped.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

void HeaderRow::ApplyStyles(const UiHostServices& host) noexcept {
    const HeaderRowStyle* style = host.FindStyle<HeaderRowStyle>(HeaderRowStyleKey);
    const HeaderRowStyle& next = style ? *style : DefaultHeaderRowStyle();
    if (!(next == style_)) {
        style_ = next;
        ApplyHeaderStyle();
    }
}

void HeaderRow::ApplyHeaderStyle() noexcept {
    if (splitter_) {
        (void)splitter_->SetStyle(style_.splitter);
    }

    for (const Column& column : columns_) {
        column.cell->ApplyHeaderStyle(style_);
    }

    InvalidateLayout();
}

Vec2 HeaderRow::ComputeDesiredSize(float) const noexcept {
    const Vec2 split = splitter_ ? splitter_->GetDesiredSize() : Vec2{};
    return {split.x, math::Max(split.y, style_.rowHeight) + style_.separatorThickness};
}

Result<void> HeaderRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!splitter_) {
        return Result<void>::Success();
    }

    // 칸 줄 아래에 구분선 두께만큼 비운다(UE HorizontalSeparatorThickness).
    const float height = math::Max(0.0f, geometry.size.y - style_.separatorThickness);
    // 오른쪽 막대 칸은 비운다(바탕·구분선은 전체 폭 — UE 머리 끝 spacer).
    const float width = math::Max(0.0f, geometry.size.x - scrollBarReserve_);
    auto arranged =
        splitter_->ArrangeIfNeeded(geometry.MakeChild({width, height}, {1, 0, 0, 1, 0, 0}, {}, {}));
    // 열 메뉴 자리 anchor는 원점에 크기 0이다(지점은 OpenAt이 준다 — 26.9절).
    if (arranged && columnMenu_) {
        arranged = columnMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return arranged;
}

Result<void> HeaderRow::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& whole = GetGeometry();
    if (style_.background.mode != BrushMode::None) {
        auto painted =
            list.TryAddBrush(whole, style_.background.Resolve(list.Theme(), list.ColorContext()),
                             LinearColor{1, 1, 1, 1}, layer);
        if (!painted) {
            return painted;
        }
    }

    if (style_.separator.mode == BrushMode::None || style_.separatorThickness <= 0.0f) {
        return Result<void>::Success();
    }

    const float top = math::Max(0.0f, whole.size.y - style_.separatorThickness);
    return list.TryAddBrush(
        whole.MakeChild({whole.size.x, style_.separatorThickness}, {1, 0, 0, 1, 0, top}, {}, {}),
        style_.separator.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1},
        layer);
}

void HeaderRow::SetCanSelectColumns(bool enabled) noexcept {
    canSelectColumns_ = enabled;
    if (!enabled && columnMenu_) {
        columnMenu_->Close();
    }
}

MenuAnchor* HeaderRow::ColumnMenu() const noexcept {
    return columnMenu_.Get();
}

Result<void> HeaderRow::OpenColumnMenu(Vec2 local, uint32 user) noexcept {
    if (!canSelectColumns_ || !columnMenu_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return columnMenu_->OpenAt(local, user, FocusCause::Pointer);
}

PointerReply HeaderRow::OnPointerEvent(const PointerEvent& event) noexcept {
    // 오른쪽 버튼을 놓은 자리에 열 메뉴를 연다(UE SHeaderRow::OnMouseButtonUp). 누름도 받아 둔다 —
    // 머리 칸(버튼)은 오른쪽 버튼을 쓰지 않아 여기로 올라온다.
    if (!canSelectColumns_ || event.source != PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != PointerEventType::Down && event.type != PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == PointerEventType::Up) {
        AffineTransform2D inverse;
        if (!GetGeometry().render.TryInverse(inverse)) {
            return Element::OnPointerEvent(event);
        }

        if (auto opened = OpenColumnMenu(inverse.Apply(event.position), event.userId); !opened) {
            Log::Warning(LogHeaderRow, "The column menu could not open: {Error}",
                         ErrorCodeName(opened.Error()));
        }
    }

    return {.handled = true};
}

bool HeaderRow::AreAllColumnsVisible() const noexcept {
    for (const Column& column : columns_) {
        if (!column.visible) {
            return false;
        }
    }

    return true;
}

bool HeaderRow::HasHideableColumn() const noexcept {
    for (const Column& column : columns_) {
        if (column.hideable) {
            return true;
        }
    }

    return false;
}

void HeaderRow::ToggleAllColumns() noexcept {
    const bool show = !AreAllColumnsVisible();
    for (usize i = 0; i < columns_.Size(); ++i) {
        if (columns_[i].hideable && columns_[i].visible != show) {
            if (auto set = SetColumnVisible(i, show); !set) {
                Log::Warning(LogHeaderRow, "Column {Column} visibility could not change: {Error}",
                             i, ErrorCodeName(set.Error()));
            }
        }
    }
}

Result<SharedPtr<Element>> HeaderRow::MakeColumnMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *columnMenu_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    // 항목은 UE OnGenerateSelectColumnsSubMenu(1181–1209행)와 같다: 모두 켜기·끄기 토글, 그 뒤
    // 열마다 보이기 체크(숨길 수 없는 열은 쓸 수 없음).
    MenuBuilder menu(context.Value(), columnMenu_.Get());
    menu.AddEntry(
        AreAllColumnsVisible() ? SelectNoColumnsLabel : SelectAllColumnsLabel,
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept { ToggleAllColumns(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([this]() noexcept { return HasHideableColumn(); }),
         .isChecked =
             Delegate<bool()>::CreateLambda([this]() noexcept { return AreAllColumnsVisible(); }),
         .check = MenuCheckKind::Check});
    for (usize i = 0; i < columns_.Size(); ++i) {
        const Column& column = columns_[i];
        menu.AddEntry(column.label.IsEmpty() ? column.id.View() : column.label.View(),
                      {.execute = Delegate<void()>::CreateLambda([this, i]() noexcept {
                           if (auto set = SetColumnVisible(i, !IsColumnVisible(i)); !set) {
                               Log::Warning(LogHeaderRow,
                                            "Column {Column} visibility could not change: {Error}",
                                            i, ErrorCodeName(set.Error()));
                           }
                       }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [this, i]() noexcept { return IsColumnHideable(i); }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [this, i]() noexcept { return IsColumnVisible(i); }),
                       .check = MenuCheckKind::Check});
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

} // namespace rocks::ui
