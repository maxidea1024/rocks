#include "SaveContentList.h"

#include "SaveContentListRow.h"
#include "SaveContentListSource.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace SaveContentList_cpp {

namespace {

// UE SPackagesDialog·PackagesDialogModule 문구다.
constexpr TextLiteral MessageText = Loc("Shell.SaveContent.Message", "Select Content to Save");
constexpr TextLiteral AssetColumnText = Loc("Shell.SaveContent.AssetColumn", "Asset");
constexpr TextLiteral FileColumnText = Loc("Shell.SaveContent.FileColumn", "File");
constexpr TextLiteral TypeColumnText = Loc("Shell.SaveContent.TypeColumn", "Type");
constexpr TextLiteral MenuHeadingText = Loc("Shell.SaveContent.MenuHeading", "Asset");
constexpr TextLiteral CopyFileText = Loc("Shell.SaveContent.CopyFile", "Copy File Path");
constexpr TextLiteral CopyFileToolTip =
    Loc("Shell.SaveContent.CopyFileToolTip", "Copies the file path on disk to the clipboard.");
constexpr TextLiteral CopyPathText = Loc("Shell.SaveContent.CopyPath", "Copy Package Path");
constexpr TextLiteral CopyPathToolTip =
    Loc("Shell.SaveContent.CopyPathToolTip", "Copies the package path to the clipboard.");

// 글 아래 간격과 열 폭이다(UE SPackagesDialog·SPackagesDialogDefs). 채움 열은 비율이다.
constexpr float MessageGap = 8.0f;
constexpr float CheckColumnWidth = 38.0f;
constexpr float StateColumnWidth = 22.0f;
constexpr float AssetColumnFill = 5.0f;
constexpr float FileColumnFill = 7.0f;
constexpr float TypeColumnFill = 2.0f;

constexpr StringView LineBreak = "\n";

TextContextSnapshot TextContext() noexcept {
    const TextContextProvider* provider = DefaultTextContextProvider();
    return provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source();
}

bool ContainsAsset(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace SaveContentList_cpp

SaveContentList::SaveContentList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                 Array<SaveContentRow>&& rows) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), rows_(Move(rows)),
      chosen_(allocator), typeNames_(allocator), order_(allocator) {
}

SaveContentList::~SaveContentList() noexcept = default;

Result<void> SaveContentList::Initialize() noexcept {
    using namespace SaveContentList_cpp;
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    for (usize index = 0; index < rows_.Size(); ++index) {
        String typeName(allocator_);
        Result<void> added = Result<void>::Success();
        if (rows_[index].typeName.IsValid()) {
            auto shown = ResolveText(rows_[index].typeName, TextContext());
            added = shown ? typeName.TryAssign(shown.Value().value.View())
                          : Result<void>::Failure(shown.Error());
        }

        if (added) {
            added = typeNames_.TryPushBack(Move(typeName));
        }

        if (added) {
            added = chosen_.TryPushBack(true);
        }

        if (added) {
            added = order_.TryPushBack(index);
        }

        if (!added) {
            return added;
        }
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto source = SharedPtr<SaveContentListSource>::TryMake(allocator_, *this);
    auto menu = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!stack || !source || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    stack_ = stack.Value();
    source_ = source.Value();
    rowMenu_ = menu.Value();
    auto built = BuildMessage(*stack_);
    if (built) {
        built = BuildHeader(*stack_);
    }

    if (built) {
        built = BuildView(*stack_);
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = TryAddChild(rowMenu_);
    }

    if (!built) {
        return built;
    }

    rowMenu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &SaveContentList::MakeRowMenu));
    SortBy(SaveContentAssetColumn, ui::ColumnSortMode::Ascending);
    return Result<void>::Success();
}

Result<void> SaveContentList::BuildMessage(ui::VerticalStack& stack) noexcept {
    auto message = ui::MakePlainLabel(allocator_, shaper_, SaveContentList_cpp::MessageText,
                                      ui::NormalFontSize);
    return message ? stack.TryAddSlot(message.Value(), {.after = SaveContentList_cpp::MessageGap})
                   : Result<void>::Failure(message.Error());
}

Result<void> SaveContentList::BuildHeader(ui::VerticalStack& stack) noexcept {
    using namespace SaveContentList_cpp;
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!header || !check) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    header_ = header.Value();
    allCheck_ = check.Value();
    SaveContentList* self = this;
    allCheck_->BindState(
        Delegate<ui::CheckState()>::CreateLambda([self]() noexcept { return self->AllState(); }));
    allCheck_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([self](ui::CheckState state) noexcept {
            self->SetAllChosen(state == ui::CheckState::Checked);
        }));

    auto built = header_->Initialize(ui::NormalFontSize);
    // 상태 열의 아이콘은 아직 없다(쓰기 권한과 리비전 관리 경고의 자리다).
    const ui::HeaderColumnArgs columns[] = {
        {.id = "Chosen",
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = CheckColumnWidth,
         .align = ui::StackAlignment::Center,
         .sortable = false,
         .hideable = false,
         .content = allCheck_},
        {.id = "State",
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = StateColumnWidth,
         .sortable = false,
         .hideable = false},
        {.id = "Asset", .label = AssetColumnText, .width = AssetColumnFill, .hideable = false},
        {.id = "File", .label = FileColumnText, .width = FileColumnFill, .hideable = false},
        {.id = "Type", .label = TypeColumnText, .width = TypeColumnFill, .hideable = false}};
    for (const ui::HeaderColumnArgs& column : columns) {
        if (built) {
            auto added = header_->AddColumn(column);
            built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    if (!built) {
        return built;
    }

    header_->SetOnSort(ui::HeaderRow::SortRequest::CreateLambda(
        [self](usize column, ui::ColumnSortMode mode) noexcept { self->SortBy(column, mode); }));
    // 열 폭이 바뀌면 행이 칸을 다시 놓는다.
    header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        for (usize at = 0; self->view_ && at < self->view_->RowCount(); ++at) {
            self->view_->ChildAt(at)->InvalidateArrangement();
        }
    }));
    return stack.TryAddSlot(header_, {});
}

Result<void> SaveContentList::BuildView(ui::VerticalStack& stack) noexcept {
    auto view = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, source_.ToSharedRef());
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    view_ = view.Value();
    view_->SetSelectionMode(ui::ListSelectionMode::Multi);
    view_->SetHeaderRow(header_);
    auto built = view_->SetRowHeight(SaveContentRowHeight);
    return built ? stack.TryAddSlot(view_, ui::Fill(1)) : Move(built);
}

void SaveContentList::SetChosen(usize index, bool chosen) noexcept {
    using namespace SaveContentList_cpp;
    if (index >= chosen_.Size()) {
        return;
    }

    chosen_[index] = chosen;
    for (usize other = 0; other < chosen_.Size(); ++other) {
        const bool linked = chosen ? ContainsAsset(rows_[index].first.View(), rows_[other].id)
                                   : ContainsAsset(rows_[other].first.View(), rows_[index].id);
        if (other != index && linked) {
            chosen_[other] = chosen;
        }
    }

    // 칸은 상태를 묶어 보인다(다음 속성 갱신에서 따라온다).
    InvalidatePaint();
}

void SaveContentList::SetAllChosen(bool chosen) noexcept {
    for (bool& each : chosen_) {
        each = chosen;
    }

    InvalidatePaint();
}

void SaveContentList::ToggleRow(usize index, bool chosen) noexcept {
    if (!view_ || !view_->IsSelected(KeyOf(index))) {
        SetChosen(index, chosen);
        return;
    }

    for (const uint64 key : view_->SelectedKeys()) {
        SetChosen(IndexOf(key), chosen);
    }
}

ui::CheckState SaveContentList::AllState() const noexcept {
    usize count = 0;
    for (const bool each : chosen_) {
        count += each ? 1 : 0;
    }

    if (count == chosen_.Size()) {
        return ui::CheckState::Checked;
    }

    return count == 0 ? ui::CheckState::Unchecked : ui::CheckState::Indeterminate;
}

int SaveContentList::CompareRows(usize left, usize right) const noexcept {
    const SaveContentRow& a = rows_[left];
    const SaveContentRow& b = rows_[right];
    int compared = 0;
    if (sortColumn_ == SaveContentTypeColumn) {
        compared = StringView::CompareBytes(typeNames_[left].View(), typeNames_[right].View());
    }

    if (compared == 0 && sortColumn_ != SaveContentFileColumn) {
        compared = StringView::CompareBytes(a.name.View(), b.name.View());
    }

    return compared != 0 ? compared : StringView::CompareBytes(a.path.View(), b.path.View());
}

void SaveContentList::SortBy(usize column, ui::ColumnSortMode mode) noexcept {
    if (!header_ || mode == ui::ColumnSortMode::None || column < SaveContentAssetColumn ||
        column > SaveContentTypeColumn) {
        return;
    }

    sortColumn_ = column;
    sortMode_ = mode;
    order_.Sort([this](usize left, usize right) noexcept {
        const int compared = CompareRows(left, right);
        return sortMode_ == ui::ColumnSortMode::Ascending ? compared < 0 : compared > 0;
    });
    for (usize each = SaveContentAssetColumn; each <= SaveContentTypeColumn; ++each) {
        // 범위 안의 열이라 실패하지 않는다.
        (void)header_->SetSortMode(each, each == column ? mode : ui::ColumnSortMode::None);
    }

    view_->RefreshItems();
}

Result<SharedPtr<ui::Element>> SaveContentList::MakeRowMenu() noexcept {
    using namespace SaveContentList_cpp;
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *rowMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    SaveContentList* self = this;
    ui::MenuBuilder menu(context.Value(), rowMenu_.Get());
    menu.BeginSection(MenuHeadingText);
    menu.AddEntry(CopyFileText, {.execute = Delegate<void()>::CreateLambda(
                                     [self]() noexcept { self->CopySelectedFiles(); }),
                                 .canExecute = Delegate<bool()>::CreateLambda(
                                     [self]() noexcept { return self->HasSelectedFile(); }),
                                 .toolTip = CopyFileToolTip});
    menu.AddEntry(CopyPathText, {.execute = Delegate<void()>::CreateLambda(
                                     [self]() noexcept { self->CopySelectedPaths(); }),
                                 .toolTip = CopyPathToolTip});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

bool SaveContentList::HasSelectedFile() const noexcept {
    for (usize index = 0; view_ && index < rows_.Size(); ++index) {
        if (view_->IsSelected(KeyOf(index)) && !rows_[index].file.IsEmpty()) {
            return true;
        }
    }

    return false;
}

void SaveContentList::CopySelectedFiles() noexcept {
    CopySelected(&SaveContentRow::file);
}

void SaveContentList::CopySelectedPaths() noexcept {
    CopySelected(&SaveContentRow::path);
}

void SaveContentList::CopySelected(String SaveContentRow::* field) noexcept {
    String lines(allocator_);
    Result<void> made = Result<void>::Success();
    for (usize at = 0; made && view_ && at < order_.Size(); ++at) {
        const String& line = rows_[order_[at]].*field;
        if (!view_->IsSelected(KeyOf(order_[at])) || line.IsEmpty()) {
            continue;
        }

        if (!lines.IsEmpty()) {
            made = lines.TryAppend(SaveContentList_cpp::LineBreak);
        }

        if (made) {
            made = lines.TryAppend(line.View());
        }
    }

    if (made) {
        made = platform::WriteClipboardText(lines.View());
    }

    if (!made) {
        Log::Warning(LogEditorFramework, "The Save Content paths could not be copied ({Error})",
                     ErrorCodeName(made.Error()));
    }
}

ui::HeaderRow* SaveContentList::Header() const noexcept {
    return header_.Get();
}

ui::ListView* SaveContentList::View() const noexcept {
    return view_.Get();
}

ui::CheckBox* SaveContentList::AllCheck() const noexcept {
    return allCheck_.Get();
}

ui::MenuAnchor* SaveContentList::RowMenu() const noexcept {
    return rowMenu_.Get();
}

ui::CheckBox* SaveContentList::RowCheck(usize index) const noexcept {
    for (usize at = 0; view_ && at < view_->RowCount(); ++at) {
        if (view_->ItemAtRow(at).key == KeyOf(index)) {
            return ui::StaticElementCast<SaveContentListRow>(*view_->ChildAt(at)).Check();
        }
    }

    return nullptr;
}

Vec2 SaveContentList::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> SaveContentList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged = stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    return arranged ? rowMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}))
                    : Move(arranged);
}

ui::PointerReply SaveContentList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 행에서 오른쪽 단추를 놓으면 행 메뉴다(ListView는 왼쪽 누름만 받는다). 누른 행이 골라져 있지
    // 않으면 그것만 고른다(UE STableRow).
    if (!view_ || event.button != input::MouseButton::Right ||
        event.type != ui::PointerEventType::Up || !view_->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    for (usize at = 0; at < view_->RowCount(); ++at) {
        if (!view_->ChildAt(at)->GetGeometry().Contains(event.position)) {
            continue;
        }

        const uint64 key = view_->ItemAtRow(at).key;
        Result<void> opened = Result<void>::Success();
        if (!view_->IsSelected(key)) {
            view_->ClearSelection();
            opened = view_->SetItemSelection(key, true);
        }

        ui::AffineTransform2D inverse;
        if (opened && GetGeometry().render.TryInverse(inverse)) {
            opened = rowMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                      ui::FocusCause::Pointer);
        }

        if (!opened) {
            Log::Warning(LogEditorFramework, "The Save Content menu could not open ({Error})",
                         ErrorCodeName(opened.Error()));
        }

        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

} // namespace rocks::editor
