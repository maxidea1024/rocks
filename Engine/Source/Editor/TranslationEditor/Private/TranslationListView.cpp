#include "TranslationListView.h"

#include "TranslationEditing.h"
#include "TranslationEditorLog.h"
#include "TranslationListRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Platform/Fatal.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

namespace {

constexpr float StateColumnWidth = 48.0f;
constexpr float MinTextColumnWidth = 80.0f;
constexpr float KeyColumnShare = 1.0f;
constexpr float TextColumnShare = 1.6f;

// 목록의 키는 행 번호 + 1이다(0은 없는 키다).
constexpr uint64 ListKeyOf(usize row) noexcept {
    return static_cast<uint64>(row) + 1;
}

constexpr usize RowOfListKey(uint64 key) noexcept {
    return static_cast<usize>(key - 1);
}

} // namespace

// 목록의 행 소스다. 편집 상태가 보이라는 행을 그대로 낸다.
class TranslationListView::RowSource final : public ui::TableRowSource {
public:
    explicit RowSource(TranslationListView& view) noexcept : view_(view) {
    }

    uint32 RootCount() const noexcept override {
        return static_cast<uint32>(view_.editing_.Shown().Size());
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return ListKeyOf(view_.editing_.Shown()[index]);
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<TranslationListRow>::TryMake(allocator, allocator, view_.shaper_,
                                                          view_.header_);
        if (!row) {
            return Result<SharedPtr<ui::Element>>::Failure(row.Error());
        }

        auto ready = row.Value()->Initialize();
        return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                     : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        return view_.BindRow(ui::StaticElementCast<TranslationListRow>(row),
                             RowOfListKey(item.key));
    }

private:
    TranslationListView& view_;
};

TranslationListView::TranslationListView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                         ui::Platform platform,
                                         TranslationEditing& editing) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      editing_(editing) {
}

TranslationListView::~TranslationListView() noexcept = default;

Result<void> TranslationListView::Initialize(SelectHandler&& onSelect) noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto source = SharedPtr<RowSource>::TryMake(allocator_, *this);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!stack || !header || !source || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto list =
        SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, source.Value().ToSharedRef());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    onSelect_ = Move(onSelect);
    stack_ = stack.Value();
    header_ = header.Value();
    source_ = source.Value();
    menu_ = menu.Value();
    list_ = list.Value();
    menu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &TranslationListView::MakeMenu));
    Result<void> built = AddColumns();
    if (built) {
        built = list_->SetRowHeight(TranslationListRowHeight);
    }

    if (built) {
        built = stack_->TryAddSlot(header_, {});
    }

    if (built) {
        built = stack_->TryAddSlot(list_, ui::Fill(1));
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = TryAddChild(menu_);
    }

    if (!built) {
        return built;
    }

    TranslationListView* self = this;
    list_->SetHeaderRow(header_);
    list_->SetSelectionMode(ui::ListSelectionMode::Single);
    list_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
            if (self->syncing_) {
                return;
            }

            const Optional<uint64> key = self->list_->SelectedKey();
            self->onSelect_.ExecuteIfBound(key ? RowOfListKey(*key) : IndexNone);
        }));
    header_->SetOnSort(ui::HeaderRow::SortRequest::CreateRaw(this, &TranslationListView::Sort));
    // 열을 끌면 붙은 행이 칸을 다시 놓는다.
    header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        for (usize at = 0; at < self->list_->RowCount(); ++at) {
            self->list_->ChildAt(at)->InvalidateArrangement();
            self->list_->ChildAt(at)->InvalidatePaint();
        }
    }));
    return Result<void>::Success();
}

Result<void> TranslationListView::AddColumns() noexcept {
    if (auto ready = header_->Initialize(ui::NormalFontSize); !ready) {
        return ready;
    }

    const TranslationSortOrder order = editing_.SortOrder();
    const auto modeOf = [order](TranslationColumn column) noexcept {
        if (order.column != column) {
            return ui::ColumnSortMode::None;
        }

        return order.descending ? ui::ColumnSortMode::Descending : ui::ColumnSortMode::Ascending;
    };
    // TranslationColumn의 차례다.
    const ui::HeaderColumnArgs columns[] = {
        {.id = "State",
         .label = Text(Loc("TranslationEditor.Column.State", "State")),
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = StateColumnWidth,
         .align = ui::StackAlignment::Center,
         .sortMode = modeOf(TranslationColumn::State),
         .hideable = false},
        {.id = "Key",
         .label = Text(Loc("TranslationEditor.Column.Key", "Key")),
         .width = KeyColumnShare,
         .minWidth = MinTextColumnWidth,
         .sortMode = modeOf(TranslationColumn::Key),
         .hideable = false},
        {.id = "Source",
         .label = Text(Loc("TranslationEditor.Column.Source", "Source")),
         .width = TextColumnShare,
         .minWidth = MinTextColumnWidth,
         .sortMode = modeOf(TranslationColumn::Source),
         .hideable = false},
        {.id = "Translation",
         .label = Text(Loc("TranslationEditor.Column.Translation", "Translation")),
         .width = TextColumnShare,
         .minWidth = MinTextColumnWidth,
         .sortMode = modeOf(TranslationColumn::Translation),
         .hideable = false},
    };
    for (const ui::HeaderColumnArgs& column : columns) {
        if (auto added = header_->AddColumn(column); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TranslationListView::BindRow(TranslationListRow& shown, usize row) noexcept {
    const TranslationWorkspace& workspace = editing_.Workspace();
    const TextSourceInspection& source = workspace.Inspection().sources[row];
    return shown.Bind({.key = source.key,
                       .source = source.source,
                       .translation = editing_.EditedText(row),
                       .state = workspace.Rows()[row].state,
                       .draft = editing_.HasDraft(row)});
}

void TranslationListView::Refresh() noexcept {
    if (!list_) {
        return;
    }

    list_->Refresh();
    syncing_ = true;
    list_->ClearSelection();
    if (const usize row = editing_.SelectedRow(); row != IndexNone) {
        if (auto selected = list_->SetItemSelection(ListKeyOf(row), true); !selected) {
            Log::Warning(LogTranslationEditor, "The selected text could not be shown ({Error})",
                         ErrorCodeName(selected.Error()));
        }
    }

    syncing_ = false;
}

void TranslationListView::RefreshShown() noexcept {
    list_->RefreshItems();
}

void TranslationListView::RefreshRow(usize row) noexcept {
    TranslationListRow* shown = FindRow(row);
    if (shown == nullptr) {
        return;
    }

    if (auto bound = BindRow(*shown, row); !bound) {
        Log::Warning(LogTranslationEditor, "The edited text could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

void TranslationListView::RevealSelected() noexcept {
    const usize selected = editing_.SelectedRow();
    const Span<const usize> shown = editing_.Shown();
    for (usize index = 0; index < shown.Size(); ++index) {
        if (shown[index] == selected) {
            (void)list_->ScrollIndexIntoView(static_cast<uint32>(index));
            return;
        }
    }
}

TranslationListRow* TranslationListView::FindRow(usize row) const noexcept {
    for (usize at = 0; at < list_->RowCount(); ++at) {
        if (list_->ItemAtRow(at).key == ListKeyOf(row)) {
            return ui::ElementCast<TranslationListRow>(list_->ChildAt(at));
        }
    }

    return nullptr;
}

void TranslationListView::Sort(usize column, ui::ColumnSortMode mode) noexcept {
    const auto sorted = static_cast<TranslationColumn>(column);
    if (auto set = editing_.SetSortOrder(
            {.column = sorted, .descending = mode == ui::ColumnSortMode::Descending});
        !set) {
        Log::Warning(LogTranslationEditor, "The texts could not be sorted ({Error})",
                     ErrorCodeName(set.Error()));
        return;
    }

    for (usize at = 0; at < header_->ColumnCount(); ++at) {
        (void)header_->SetSortMode(at, at == column ? mode : ui::ColumnSortMode::None);
    }

    Refresh();
}

StringView TranslationListView::TextToCopy(CopiedText what) const noexcept {
    const usize row = editing_.SelectedRow();
    if (row == IndexNone) {
        return {};
    }

    const TextSourceInspection& source = editing_.Workspace().Inspection().sources[row];
    switch (what) {
    case CopiedText::Key:
        return source.key;
    case CopiedText::Source:
        return source.source;
    case CopiedText::Translation:
        return editing_.EditedText(row);
    }

    platform::Fatal("TranslationListView: unknown copy target");
}

void TranslationListView::Copy(CopiedText what) noexcept {
    const StringView text = TextToCopy(what);
    if (text.IsEmpty() || platform_.writeClipboardText == nullptr) {
        return;
    }

    if (auto copied = platform_.writeClipboardText(text); !copied) {
        Log::Warning(LogTranslationEditor, "The text could not be copied ({Error})",
                     ErrorCodeName(copied.Error()));
    }
}

Result<SharedPtr<ui::Element>> TranslationListView::MakeMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    TranslationListView* self = this;
    ui::MenuBuilder menu(context.Value(), menu_.Get());
    const auto copy = [self](CopiedText what) noexcept -> ui::MenuAction {
        return {.execute =
                    Delegate<void()>::CreateLambda([self, what]() noexcept { self->Copy(what); }),
                .canExecute = Delegate<bool()>::CreateLambda(
                    [self, what]() noexcept { return !self->TextToCopy(what).IsEmpty(); })};
    };
    menu.AddEntry(Text(Loc("TranslationEditor.Menu.CopyKey", "Copy Key")), copy(CopiedText::Key));
    menu.AddEntry(Text(Loc("TranslationEditor.Menu.CopySource", "Copy Source Text")),
                  copy(CopiedText::Source));
    menu.AddEntry(Text(Loc("TranslationEditor.Menu.CopyTranslation", "Copy Translation")),
                  copy(CopiedText::Translation));
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

Vec2 TranslationListView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> TranslationListView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged = stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    return arranged ? menu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {})) : Move(arranged);
}

ui::PointerReply TranslationListView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!list_ || event.button != input::MouseButton::Right ||
        event.type != ui::PointerEventType::Up) {
        return Element::OnPointerEvent(event);
    }

    for (usize at = 0; at < list_->RowCount(); ++at) {
        if (!list_->ChildAt(at)->GetGeometry().Contains(event.position)) {
            continue;
        }

        const uint64 key = list_->ItemAtRow(at).key;
        if (!list_->IsSelected(key)) {
            (void)list_->SetItemSelection(key, true);
        }

        ui::AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto opened = menu_->OpenAt(inverse.Apply(event.position), event.userId,
                                            ui::FocusCause::Pointer);
                !opened) {
                Log::Warning(LogTranslationEditor,
                             "The translation list menu could not open ({Error})",
                             ErrorCodeName(opened.Error()));
            }
        }

        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

ui::KeyReply TranslationListView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 목록에서 복사 키는 고른 행의 키를 복사한다.
    const bool command = key.chord.control || key.chord.super;
    if (key.input.type == input::InputEventType::KeyDown && command && !key.chord.alt &&
        !key.chord.shift && key.input.key == input::Key::C) {
        Copy(CopiedText::Key);
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks::editor
