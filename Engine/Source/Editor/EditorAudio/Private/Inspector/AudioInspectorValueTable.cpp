#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorValueTable.h"

#include "../EditorAudioLog.h"
#include "AudioInspectorTable.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Filtering/TextFilterCompare.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float ValueTablePadding = 4.0f;
constexpr float MinValueColumnWidth = 40.0f;

constexpr TextLiteral NoMatchingRowsText =
    Loc("AudioInspector.NoMatchingRows", "Nothing matches the search.");
constexpr TextLiteral RowsFailedText =
    Loc("AudioInspector.RowsFailed", "The rows could not be shown. See the Output Log.");

ui::StackSlot PaddedSlot() noexcept {
    return {.before = ValueTablePadding,
            .after = ValueTablePadding,
            .crossBefore = ValueTablePadding,
            .crossAfter = ValueTablePadding};
}

// 거르기가 보는 줄이다. 낱말은 모든 글자와 이름표 칸에서 찾고 `Name=Music`처럼 열을 고를 수 있다.
class ValueRowFilterTarget final : public ui::TextFilterTarget {
public:
    ValueRowFilterTarget(const AudioInspectorValueRow& row,
                         Span<const AudioInspectorValueColumn> columns) noexcept
        : row_(row), columns_(columns) {
    }

    bool TestText(StringView value, ui::TextFilterTextMode mode) const noexcept override {
        for (usize column = 0; column < columns_.Size(); ++column) {
            const AudioInspectorValueRow::Cell& cell = row_.At(column);
            if (!cell.value && ui::TextFilterCompareText(cell.Searchable(), value, mode)) {
                return true;
            }
        }

        return false;
    }

    bool TestKey(StringView key, StringView value, ui::TextFilterComparison comparison,
                 ui::TextFilterTextMode mode) const noexcept override {
        for (usize column = 0; column < columns_.Size(); ++column) {
            if (EqualsIgnoringAsciiCase(key, columns_[column].id)) {
                const AudioInspectorValueRow::Cell& cell = row_.At(column);
                return !cell.value &&
                       ui::TextFilterCompareValue(cell.Searchable(), value, comparison, mode);
            }
        }

        return false;
    }

private:
    const AudioInspectorValueRow& row_;
    Span<const AudioInspectorValueColumn> columns_;
};

// 빈 칸, 값, 글자의 차례다.
int CompareCells(const AudioInspectorValueRow::Cell& left,
                 const AudioInspectorValueRow::Cell& right) noexcept {
    const auto rank = [](const AudioInspectorValueRow::Cell& cell) noexcept {
        return cell.value ? 1 : (cell.Searchable().IsEmpty() ? 0 : 2);
    };
    if (const int order = rank(left) - rank(right); order != 0) {
        return order;
    }

    if (left.value) {
        return *left.value < *right.value ? -1 : (*right.value < *left.value ? 1 : 0);
    }

    return CompareIgnoringAsciiCase(left.Searchable(), right.Searchable());
}

} // namespace

// 테이블의 행 소스다. 키는 줄의 키다.
class AudioInspectorValueTable::RowSource final : public ui::TableRowSource {
public:
    explicit RowSource(AudioInspectorValueTable& table) noexcept : table_(table) {
    }

    uint32 RootCount() const noexcept override {
        return static_cast<uint32>(table_.visible_.Size());
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return table_.VisibleRow(index).Key();
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<AudioInspectorTableRow>::TryMake(allocator, allocator, table_.shaper_,
                                                              table_.header_);
        if (!row) {
            return Result<SharedPtr<ui::Element>>::Failure(row.Error());
        }

        auto ready = row.Value()->Initialize();
        return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                     : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        auto& shown = ui::StaticElementCast<AudioInspectorTableRow>(row);
        shown.SetItem(item);
        table_.BindRow(shown);
        return Result<void>::Success();
    }

    void SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept override {
        ui::StaticElementCast<AudioInspectorTableRow>(row).SetSelected(selected);
    }

private:
    AudioInspectorValueTable& table_;
};

AudioInspectorValueTable::AudioInspectorValueTable(Allocator& allocator,
                                                   const AudioInspectorViewArgs& args) noexcept
    : Element(allocator), allocator_(allocator), preferences_(args.preferences),
      shaper_(args.shaper), assets_(allocator, args), rows_(allocator), visible_(allocator),
      filter_(allocator) {
}

AudioInspectorValueTable::~AudioInspectorValueTable() noexcept = default;

Result<void> AudioInspectorValueTable::Initialize(AudioInspectorValueTableArgs&& args) noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.columns.IsEmpty() || !args.format.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto menu = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!stack || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    stack_ = stack.Value();
    rowMenu_ = menu.Value();
    rowMenu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &AudioInspectorValueTable::MakeRowMenu));
    Result<void> built = args_->searchHint ? BuildSearch() : Result<void>::Success();
    if (built) {
        built = BuildTable();
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = TryAddChild(rowMenu_);
    }

    if (built) {
        Refresh();
    }

    return built;
}

Result<void> AudioInspectorValueTable::BuildSearch() noexcept {
    auto search = SharedPtr<ui::SearchBox>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    AudioInspectorValueTable* self = this;
    auto ready = search.Value()->Initialize(
        {.hint = *args_->searchHint,
         .fontSize = ui::NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [self](StringView text) noexcept { self->ApplySearch(text); })});
    return ready ? stack_->TryAddSlot(search.Value(), PaddedSlot()) : Move(ready);
}

Result<void> AudioInspectorValueTable::BuildTable() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto source = SharedPtr<RowSource>::TryMake(allocator_, *this);
    auto hint = ui::MakePlainLabel(allocator_, shaper_, args_->emptyText, ui::NormalFontSize);
    if (!header || !source || !hint) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    header_ = header.Value();
    source_ = source.Value();
    hint_ = hint.Value();
    hint_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    const AudioInspectorColumnStore store{.preferences = preferences_, .table = args_->name};
    Result<void> built = header_->Initialize(ui::NormalFontSize);
    for (usize column = 0; column < args_->columns.Size() && built; ++column) {
        const AudioInspectorValueColumn& look = args_->columns[column];
        auto added = header_->AddColumn({.id = look.id,
                                         .label = look.text,
                                         .toolTip = look.toolTip,
                                         .width = look.weight,
                                         .minWidth = MinValueColumnWidth,
                                         .sortable = args_->sortable,
                                         .sortMode = SortModeOf(column),
                                         .hideable = column != 0,
                                         .visible = store.Shows(column, look.id)});
        built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (!built) {
        return built;
    }

    header_->SetCanSelectColumns(true);
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, source_.ToSharedRef());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list_ = list.Value();
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    list_->SetHeaderRow(header_);
    if (auto linked = LinkAudioInspectorColumns(allocator_, *header_, *list_, store); !linked) {
        return linked;
    }

    AudioInspectorValueTable* self = this;
    header_->SetOnSort(ui::HeaderRow::SortRequest::CreateLambda(
        [self](usize column, ui::ColumnSortMode mode) noexcept { self->SortBy(column, mode); }));
    list_->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
        if (const AudioInspectorValueRow* row = self->Find(key); row != nullptr) {
            self->assets_.Open(row->Asset());
        }
    }));
    built = list_->SetRowHeight(AudioInspectorRowHeight);
    if (built) {
        built = stack_->TryAddSlot(header_, {});
    }

    if (built) {
        built = stack_->TryAddSlot(hint_, PaddedSlot());
    }

    return built ? stack_->TryAddSlot(list_, ui::Fill(1)) : Move(built);
}

void AudioInspectorValueTable::Begin() noexcept {
    count_ = 0;
    visible_.Clear();
}

AudioInspectorValueRow* AudioInspectorValueTable::Add(uint64 key, AssetId asset) noexcept {
    if (count_ == rows_.Size() && !rows_.TryPushBack(AudioInspectorValueRow(allocator_))) {
        return nullptr;
    }

    AudioInspectorValueRow& row = rows_[count_];
    if (!row.Reset(key, asset, args_->columns.Size())) {
        return nullptr;
    }

    ++count_;
    return &row;
}

void AudioInspectorValueTable::End() noexcept {
    Refresh();
}

void AudioInspectorValueTable::Clear() noexcept {
    cellFailed_ = false;
    Begin();
    End();
}

void AudioInspectorValueTable::SetLive(bool live) noexcept {
    if (live_ != live) {
        live_ = live;
        ForEachAudioInspectorRow(
            *list_, Delegate<void(AudioInspectorTableRow&)>::CreateLambda(
                        [live](AudioInspectorTableRow& row) noexcept { row.SetFaded(!live); }));
    }
}

bool AudioInspectorValueTable::Before(uint32 left, uint32 right) const noexcept {
    const int order = args_->sortable
                          ? CompareCells(rows_[left].At(sortColumn_), rows_[right].At(sortColumn_))
                          : 0;
    // 값이 같으면 더한 차례다. 값이 흔들려도 같은 값끼리는 자리를 바꾸지 않는다.
    if (order == 0) {
        return left < right;
    }

    return sortDescending_ ? order > 0 : order < 0;
}

void AudioInspectorValueTable::Refresh() noexcept {
    visible_.Clear();
    auto reserved = visible_.TryReserve(count_);
    if (!reserved && !rowsFailed_) {
        Log::Error(LogEditorAudio, "The Audio Inspector could not show its rows ({Error})",
                   ErrorCodeName(reserved.Error()));
    }

    rowsFailed_ = !reserved;
    if (reserved) {
        for (usize index = 0; index < count_; ++index) {
            if (filter_.Matches(ValueRowFilterTarget(rows_[index], args_->columns))) {
                (void)visible_.TryPushBack(static_cast<uint32>(index));
            }
        }
    }

    algo::Sort(visible_.View(),
               [this](uint32 left, uint32 right) noexcept { return Before(left, right); });
    RefreshAudioInspectorList(*list_, static_cast<uint32>(visible_.Size()));
    ForEachAudioInspectorRow(*list_,
                             Delegate<void(AudioInspectorTableRow&)>::CreateLambda(
                                 [this](AudioInspectorTableRow& row) noexcept { BindRow(row); }));
    UpdateHint();
}

void AudioInspectorValueTable::UpdateHint() noexcept {
    if (!visible_.IsEmpty()) {
        hint_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    Hint wanted = count_ != 0 ? Hint::NoMatches : Hint::NoRows;
    TextLiteral text = count_ != 0 ? NoMatchingRowsText : args_->emptyText;
    if (rowsFailed_) {
        wanted = Hint::Failed;
        text = RowsFailedText;
    }

    if (wanted != shownHint_) {
        shownHint_ = wanted;
        (void)ui::BindPlainLabel(*hint_, shaper_, text, ui::NormalFontSize);
    }

    hint_->SetVisibility(ui::Visibility::HitTestInvisible);
}

const AudioInspectorValueRow* AudioInspectorValueTable::Find(uint64 key) const noexcept {
    for (usize index = 0; index < count_; ++index) {
        if (rows_[index].Key() == key) {
            return &rows_[index];
        }
    }

    return nullptr;
}

void AudioInspectorValueTable::BindRow(AudioInspectorTableRow& row) noexcept {
    // 사라진 줄의 행은 다음 배치가 거둔다.
    const AudioInspectorValueRow* values = Find(row.Key());
    if (values == nullptr) {
        return;
    }

    row.SetFaded(!live_);
    for (usize column = 0; column < args_->columns.Size(); ++column) {
        // 초에 20번 고치므로 한 번만 적는다.
        if (auto bound = BindCell(row, *values, column); !bound && !cellFailed_) {
            cellFailed_ = true;
            Log::Warning(LogEditorAudio, "The Audio Inspector could not show {Column} ({Error})",
                         args_->columns[column].id, ErrorCodeName(bound.Error()));
        }
    }
}

Result<void> AudioInspectorValueTable::BindCell(AudioInspectorTableRow& row,
                                                const AudioInspectorValueRow& values,
                                                usize column) noexcept {
    const AudioInspectorValueRow::Cell& cell = values.At(column);
    if (cell.label) {
        // 한 열에서 원문이 같으면 문구도 같다.
        const auto stamp = static_cast<int64>(Hash<StringView>{}(cell.label->Source()));
        return row.Shows(column, stamp) ? Result<void>::Success()
                                        : row.SetValue(column, stamp, Text(*cell.label));
    }

    if (!cell.value) {
        return row.SetText(column, cell.text.View());
    }

    return row.Shows(column, cell.value)
               ? Result<void>::Success()
               : row.SetValue(column, *cell.value, args_->format.Execute(column, *cell.value));
}

void AudioInspectorValueTable::SortBy(usize column, ui::ColumnSortMode mode) noexcept {
    // 테이블은 늘 한 열로 정렬한다.
    sortColumn_ = column;
    sortDescending_ = mode == ui::ColumnSortMode::Descending;
    for (usize at = 0; at < header_->ColumnCount(); ++at) {
        (void)header_->SetSortMode(at, SortModeOf(at));
    }

    Refresh();
}

ui::ColumnSortMode AudioInspectorValueTable::SortModeOf(usize column) const noexcept {
    if (!args_->sortable || column != sortColumn_) {
        return ui::ColumnSortMode::None;
    }

    return sortDescending_ ? ui::ColumnSortMode::Descending : ui::ColumnSortMode::Ascending;
}

void AudioInspectorValueTable::ApplySearch(StringView text) noexcept {
    // 다 쓰지 않은 식은 틀린 식이다. 그동안은 맞는 줄이 없다고 보인다.
    (void)filter_.Parse(text);
    Refresh();
}

Array<AssetId> AudioInspectorValueTable::SelectedAssets() const noexcept {
    Array<AssetId> assets(allocator_);
    for (const uint64 key : list_->SelectedKeys()) {
        const AudioInspectorValueRow* row = Find(key);
        if (row != nullptr && !row->Asset().IsNull()) {
            (void)assets.TryPushBack(row->Asset());
        }
    }

    return assets;
}

Result<SharedPtr<ui::Element>> AudioInspectorValueTable::MakeRowMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *rowMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), rowMenu_.Get());
    assets_.AddEntries(menu, *this);
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

AudioInspectorTableRow* AudioInspectorValueTable::FindShownRow(uint64 key) const noexcept {
    return FindAudioInspectorRow(*list_, key);
}

bool AudioInspectorValueTable::IsHintShown() const noexcept {
    return hint_->GetVisibility() != ui::Visibility::Collapsed;
}

Vec2 AudioInspectorValueTable::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AudioInspectorValueTable::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged = stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    return arranged ? rowMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}))
                    : Move(arranged);
}

ui::KeyReply AudioInspectorValueTable::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && key.input.key == input::Key::Enter &&
        !key.chord.control && !key.chord.alt) {
        const Array<AssetId> selected = SelectedAssets();
        if (!selected.IsEmpty() && assets_.CanOpen(selected[selected.Size() - 1])) {
            assets_.Open(selected[selected.Size() - 1]);
            return ui::KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply AudioInspectorValueTable::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    return list_ && OpenAudioInspectorRowMenu(*this, *list_, *rowMenu_, event)
               ? ui::PointerReply{.handled = true}
               : Element::OnPointerEvent(event);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
