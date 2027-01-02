#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantTableView.h"

#include "../PlantGraphEditorLog.h"
#include "PlantTableRow.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Input/InputEvent.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/CenteredHint.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/KeyReply.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral EmptyTableText =
    Loc("PlantGraphEditor.Table.Empty", "Select a node that makes a plant.");
constexpr TextLiteral RowCountText = Loc("PlantGraphEditor.Table.RowCount", "{Rows} rows");
constexpr TextLiteral SelectedCountText =
    Loc("PlantGraphEditor.Table.SelectedCount", "{Rows} rows, {Selected} selected");

struct TableKindName {
    StringView id;
    TextLiteral label;
};

// PlantTableKind의 차례다.
constexpr TableKindName TableKindNames[PlantTableKindCount] = {
    {"Points", Loc("PlantGraphEditor.Table.Kind.Points", "Points")},
    {"Branches", Loc("PlantGraphEditor.Table.Kind.Branches", "Branches")},
    {"Leaves", Loc("PlantGraphEditor.Table.Kind.Leaves", "Leaves")},
    {"Bones", Loc("PlantGraphEditor.Table.Kind.Bones", "Bones")},
    {"Seeds", Loc("PlantGraphEditor.Table.Kind.Seeds", "Seeds")}};

constexpr float TableBarPadding = 4.0f;
constexpr float KindBoxWidth = 140.0f;
// 호스트가 자리를 정하지 않을 때의 크기다.
constexpr Vec2 TableDesiredSize{420.0f, 240.0f};

const TableKindName* FindKindName(StringView id) noexcept {
    for (const TableKindName& name : TableKindNames) {
        if (name.id == id) {
            return &name;
        }
    }

    return nullptr;
}

} // namespace

// 목록의 키는 줄의 번호 + 1이다. 정렬해도 고른 줄이 따라간다.
class PlantTableView::Rows final : public ui::TableRowSource {
public:
    Rows(const PlantTable& table, SharedPtr<ui::TextShaper> shaper,
         SharedPtr<ui::HeaderRow> header) noexcept
        : table_(&table), shaper_(Move(shaper)), header_(Move(header)) {
    }

    // 표가 사라지기 전에 부른다.
    void Forget() noexcept {
        table_ = nullptr;
    }

    uint32 RootCount() const noexcept override {
        return table_ != nullptr ? table_->RowCount() : 0;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return static_cast<uint64>(table_->RowAt(index)) + 1;
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        using Made = Result<SharedPtr<ui::Element>>;
        auto row = SharedPtr<PlantTableRow>::TryMake(allocator, allocator, header_);
        if (!row) {
            return Made::Failure(row.Error());
        }

        for (usize column = 0; column < header_->ColumnCount(); ++column) {
            auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
            if (!label) {
                return Made::Failure(label.Error());
            }

            Result<void> added =
                ui::EnableEllipsis(*label.Value(), allocator, shaper_, ui::NormalFontSize);
            if (added) {
                added = row.Value()->TryAddChild(label.Value());
            }

            if (!added) {
                return Made::Failure(added.Error());
            }
        }

        return Made::Success(row.Value());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        if (table_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        for (usize column = 0; column < row.ChildCount(); ++column) {
            char storage[64];
            FixedStringBuilder text{Span<char>(storage)};
            if (auto added = table_->AppendCell(static_cast<uint32>(item.key - 1), column, text);
                !added) {
                return added;
            }

            auto* const label = ui::ElementCast<ui::TextLabel>(row.ChildAt(column));
            if (auto bound = ui::BindPlainLabel(*label, shaper_, Text::FromValue(text.View()),
                                                ui::NormalFontSize);
                !bound) {
                return bound;
            }
        }

        return Result<void>::Success();
    }

private:
    const PlantTable* table_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::HeaderRow> header_;
};

PlantTableView::PlantTableView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), table_(allocator) {
}

PlantTableView::~PlantTableView() noexcept {
    RemoveList();
}

Result<void> PlantTableView::Initialize(Callbacks&& callbacks) noexcept {
    if (kinds_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    callbacks_ = Move(callbacks);
    auto kinds = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto count = ui::MakePlainLabel(allocator_, shaper_, Text::FromValue({}), ui::NormalFontSize);
    auto hint = ui::MakeCenteredHint(allocator_, shaper_, Text(EmptyTableText),
                                     ui::ColorRef{ui::ColorSource::SubduedForeground});
    if (!kinds || !count || !hint) {
        return Result<void>::Failure(!kinds   ? kinds.Error()
                                     : !count ? count.Error()
                                              : hint.Error());
    }

    ui::TextComboBox* const box = kinds.Value().Get();
    Result<void> ready = box->Initialize(
        {.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [this](int32, StringView id, ui::SelectionCause) noexcept { ChooseKind(id); }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([box](usize index) noexcept {
             const TableKindName* const name = FindKindName(box->OptionAt(index));
             return name != nullptr ? Text(name->label) : Text();
         })});
    if (ready) {
        ready = TryAddChild(kinds.Value());
    }

    if (ready) {
        ready = TryAddChild(count.Value());
    }

    if (ready) {
        ready = TryAddChild(hint.Value());
    }

    if (!ready) {
        return ready;
    }

    kinds_ = Move(kinds.Value());
    count_ = Move(count.Value());
    hint_ = Move(hint.Value());
    kinds_->SetVisibility(ui::Visibility::Collapsed);
    count_->SetVisibility(ui::Visibility::Collapsed);
    return Result<void>::Success();
}

void PlantTableView::Show(const PlantValue& value, uint64 job) noexcept {
    if (!kinds_ || job == job_) {
        return;
    }

    job_ = job;
    Result<void> shown = table_.Show(value);
    if (shown) {
        shown = Refresh();
    }

    if (!shown) {
        Log::Error(LogPlantGraphEditor, "The data table could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
        Clear();
        // 같은 결과로 프레임마다 다시 해 보지 않는다.
        job_ = job;
    }
}

void PlantTableView::Clear() noexcept {
    job_ = 0;
    table_.Clear();
    if (kinds_) {
        (void)Refresh();
    }
}

void PlantTableView::Release() noexcept {
    callbacks_ = {};
    Clear();
}

Result<void> PlantTableView::Refresh() noexcept {
    const Span<const PlantTableColumn> columns = table_.Columns();
    const bool isEmpty = columns.IsEmpty();
    kinds_->SetVisibility(isEmpty ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    count_->SetVisibility(isEmpty ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    hint_->SetVisibility(isEmpty ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (auto shown = ShowKinds(); !shown) {
        return shown;
    }

    if (isEmpty || columns.Data() != shownColumns_.Data() ||
        columns.Size() != shownColumns_.Size()) {
        RemoveList();
        if (!isEmpty) {
            if (auto built = BuildList(); !built) {
                return built;
            }
        }
    } else {
        for (usize column = 0; column < columns.Size(); ++column) {
            const PlantTable::Order order = table_.GetOrder();
            const ui::ColumnSortMode mode = column != order.column ? ui::ColumnSortMode::None
                                            : order.isDescending   ? ui::ColumnSortMode::Descending
                                                                   : ui::ColumnSortMode::Ascending;
            if (auto set = header_->SetSortMode(column, mode); !set) {
                return set;
            }
        }

        list_->ClearSelection();
        list_->Refresh();
    }

    FollowSelection();
    return Result<void>::Success();
}

Result<void> PlantTableView::BuildList() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    if (auto ready =
            header.Value()->Initialize(ui::NormalFontSize, ui::SplitterResizeMode::FixedPosition);
        !ready) {
        return ready;
    }

    const PlantTable::Order order = table_.GetOrder();
    const Span<const PlantTableColumn> columns = table_.Columns();
    for (usize column = 0; column < columns.Size(); ++column) {
        const ui::ColumnSortMode mode = column != order.column ? ui::ColumnSortMode::None
                                        : order.isDescending   ? ui::ColumnSortMode::Descending
                                                               : ui::ColumnSortMode::Ascending;
        if (auto added = header.Value()->AddColumn({.id = columns[column].id,
                                                    .label = Text(columns[column].label),
                                                    .toolTip = Text(columns[column].toolTip),
                                                    .sizing = ui::HeaderColumnSizing::Manual,
                                                    .width = columns[column].width,
                                                    .sortMode = mode});
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    auto rows = SharedPtr<Rows>::TryMake(allocator_, table_, shaper_, header.Value());
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    // 목록이 행을 다 돌려줄 때까지 줄을 붙잡는다.
    auto list = SharedPtr<ui::ListView>::TryMake(
        allocator_, allocator_, SharedRef<ui::TableRowSource>(rows.Value().ToSharedRef()));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    header.Value()->SetCanSelectColumns(true);
    header.Value()->SetOnSort(ui::HeaderRow::SortRequest::CreateLambda(
        [this](usize column, ui::ColumnSortMode mode) noexcept {
            Sort(column, mode == ui::ColumnSortMode::Descending);
        }));
    header.Value()->SetOnColumnsChanged(
        Delegate<void()>::CreateLambda([view = list.Value().Get()]() noexcept {
            for (usize at = 0; at < view->RowCount(); ++at) {
                view->ChildAt(at)->InvalidateArrangement();
                view->ChildAt(at)->InvalidatePaint();
            }
        }));
    list.Value()->SetSelectionMode(ui::ListSelectionMode::Multi);
    list.Value()->SetHeaderRow(header.Value());
    list.Value()->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [this](ui::SelectionCause) noexcept { FollowSelection(); }));
    Result<void> ready = list.Value()->SetRowHeight(PlantTableRowHeight);
    if (ready) {
        ready = TryAddChild(header.Value());
    }

    if (ready) {
        ready = TryAddChild(list.Value());
        if (!ready) {
            RemoveChild(*header.Value());
        }
    }

    if (!ready) {
        header.Value()->SetOnColumnsChanged({});
        return ready;
    }

    rows_ = Move(rows.Value());
    header_ = Move(header.Value());
    list_ = Move(list.Value());
    shownColumns_ = columns;
    return Result<void>::Success();
}

void PlantTableView::RemoveList() noexcept {
    shownColumns_ = {};
    if (!list_) {
        return;
    }

    // 머리글과 목록은 누름을 다 다룰 때까지 더 살 수 있다.
    header_->SetOnSort({});
    header_->SetOnColumnsChanged({});
    list_->SetOnSelectionChanged({});
    rows_->Forget();
    RemoveChild(*list_);
    RemoveChild(*header_);
    list_.Reset();
    header_.Reset();
    rows_.Reset();
}

Result<void> PlantTableView::ShowKinds() noexcept {
    StringView ids[PlantTableKindCount];
    usize count = 0;
    int32 selected = -1;
    for (uint32 kind = 0; kind < PlantTableKindCount; ++kind) {
        if (!table_.Has(static_cast<PlantTableKind>(kind))) {
            continue;
        }

        if (static_cast<PlantTableKind>(kind) == table_.Kind()) {
            selected = static_cast<int32>(count);
        }

        ids[count++] = TableKindNames[kind].id;
    }

    isSettingKinds_ = true;
    Result<void> shown = kinds_->SetOptions(Span<const StringView>(ids, count));
    if (shown) {
        shown = kinds_->Select(selected);
    }

    isSettingKinds_ = false;
    return shown;
}

void PlantTableView::ShowCount() noexcept {
    const usize selected = list_ ? list_->SelectedKeys().Size() : 0;
    const auto rows = static_cast<uint64>(table_.RowCount());
    const Text text =
        selected == 0 ? Text::Format(RowCountText, {{"Rows", rows}})
                      : Text::Format(SelectedCountText,
                                     {{"Rows", rows}, {"Selected", static_cast<uint64>(selected)}});
    if (auto bound = ui::BindPlainLabel(*count_, shaper_, text, ui::NormalFontSize); !bound) {
        Log::Warning(LogPlantGraphEditor, "The row count could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

void PlantTableView::ChooseKind(StringView id) noexcept {
    const TableKindName* const name = FindKindName(id);
    if (isSettingKinds_ || name == nullptr) {
        return;
    }

    Result<void> shown = table_.SetKind(static_cast<PlantTableKind>(name - TableKindNames));
    if (shown) {
        shown = Refresh();
    }

    if (!shown) {
        Log::Error(LogPlantGraphEditor, "The data table could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
    }
}

void PlantTableView::Sort(usize column, bool isDescending) noexcept {
    Result<void> sorted = table_.SetOrder({.column = column, .isDescending = isDescending});
    for (usize other = 0; sorted && other < header_->ColumnCount(); ++other) {
        sorted = header_->SetSortMode(other, other != column ? ui::ColumnSortMode::None
                                             : isDescending  ? ui::ColumnSortMode::Descending
                                                             : ui::ColumnSortMode::Ascending);
    }

    if (!sorted) {
        Log::Error(LogPlantGraphEditor, "The data table could not be sorted ({Error})",
                   ErrorCodeName(sorted.Error()));
    }

    // 고른 줄은 그대로 두고 맨 위부터 보인다.
    list_->RefreshItems();
    (void)list_->SetScrollOffset(0.0);
}

Result<void> PlantTableView::SelectedRows(Array<uint32>& rows) const noexcept {
    if (!list_) {
        return Result<void>::Success();
    }

    const Span<const uint64> keys = list_->SelectedKeys();
    if (auto sized = rows.TryReserve(keys.Size()); !sized) {
        return sized;
    }

    for (const uint64 key : keys) {
        // 자리를 미리 잡았다.
        (void)rows.TryPushBack(static_cast<uint32>(key - 1));
    }

    return table_.SortRows(rows.View());
}

void PlantTableView::FollowSelection() noexcept {
    ShowCount();
    Array<PlantTableMark> marks(allocator_);
    const Span<const uint64> keys = list_ ? list_->SelectedKeys() : Span<const uint64>();
    for (const uint64 key : keys) {
        if (marks.Size() >= MaxMarks) {
            break;
        }

        if (auto added = table_.AppendMarks(static_cast<uint32>(key - 1), MaxMarks, marks);
            !added) {
            Log::Warning(LogPlantGraphEditor,
                         "The selected rows could not be shown in the preview ({Error})",
                         ErrorCodeName(added.Error()));
            break;
        }
    }

    callbacks_.onMarked.ExecuteIfBound(marks.View());
}

Result<void> PlantTableView::CopySelection() noexcept {
    Array<uint32> rows(allocator_);
    if (auto listed = SelectedRows(rows); !listed) {
        return listed;
    }

    if (rows.IsEmpty() || !callbacks_.writeClipboardText.IsBound()) {
        return Result<void>::Success();
    }

    StringBuilder text(allocator_);
    if (auto added = table_.AppendRows(rows.View(), text); !added) {
        return added;
    }

    return callbacks_.writeClipboardText.Execute(text.View());
}

ui::KeyReply PlantTableView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const bool isCommand = (key.chord.control || key.chord.super) && !key.chord.alt;
    if (key.input.type != input::InputEventType::KeyDown || !isCommand ||
        key.input.key != input::Key::C || !list_) {
        return Element::OnKeyEvent(key);
    }

    if (auto copied = CopySelection(); !copied) {
        Log::Error(LogPlantGraphEditor, "The selected rows could not be copied ({Error})",
                   ErrorCodeName(copied.Error()));
    }

    return ui::KeyReply::Handled();
}

SharedPtr<ui::Element> PlantTableView::FocusDelegate() const noexcept {
    return SharedPtr<ui::Element>(list_);
}

Vec2 PlantTableView::ComputeDesiredSize(float) const noexcept {
    return TableDesiredSize;
}

Result<void> PlantTableView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!kinds_) {
        return Result<void>::Success();
    }

    if (!list_) {
        return ui::ArrangeCenteredHint(*hint_, geometry);
    }

    const auto place = [&geometry](ui::Element& element, Vec2 at, Vec2 size) noexcept {
        return element.ArrangeIfNeeded(geometry.MakeChild(
            {math::Max(size.x, 0.0f), math::Max(size.y, 0.0f)}, {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    const Vec2 area = geometry.size;
    const float boxHeight = kinds_->GetDesiredSize().y;
    const float barHeight = boxHeight + TableBarPadding * 2.0f;
    auto placed = place(*kinds_, {TableBarPadding, TableBarPadding}, {KindBoxWidth, boxHeight});
    if (placed) {
        const float height = count_->GetDesiredSize().y;
        const float left = KindBoxWidth + TableBarPadding * 3.0f;
        placed = place(*count_, {left, (barHeight - height) * 0.5f},
                       {area.x - left - TableBarPadding, height});
    }

    const float headerHeight = header_->GetDesiredSize().y;
    if (placed) {
        placed = place(*header_, {0.0f, barHeight}, {area.x, headerHeight});
    }

    const float top = barHeight + headerHeight;
    return placed ? place(*list_, {0.0f, top}, {area.x, area.y - top}) : Move(placed);
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
