#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TypefaceEntryTile.h"

#include "FontFaceNames.h"
#include "FontIssueMarker.h"
#include "TypefaceEntryNames.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/IconButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace typeface_entry_tile_file {

constexpr TextLiteral NameToolTipText = Loc(
    "FontEditor.Entry.NameToolTip", "The name of this font within the font family (click to edit)");
constexpr TextLiteral ChooseFileToolTipText =
    Loc("FontEditor.Entry.ChooseFileToolTip", "Choose a font file from this computer");
constexpr TextLiteral SubFaceToolTipText =
    Loc("FontEditor.Entry.SubFaceToolTip", "The face of the font file to use");
constexpr TextLiteral RemoveToolTipText =
    Loc("FontEditor.Entry.RemoveToolTip", "Remove this font from the font family");

// 칸의 크기다(UE의 180 × 120).
constexpr Vec2 TileSize{180.0f, 120.0f};
constexpr ui::VectorImageKey FolderIcon = ui::VectorImageKey::FromPath("AssetBrowser/FolderOpen");

} // namespace typeface_entry_tile_file

} // namespace

using namespace typeface_entry_tile_file;

TypefaceEntryTile::TypefaceEntryTile(Allocator& allocator,
                                     SharedPtr<CompositeFontPanelContext> context) noexcept
    : SizeBox(allocator), allocator_(allocator), context_(Move(context)) {
}

Result<void> TypefaceEntryTile::Initialize() noexcept {
    if (card_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto card = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!card || !column) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const ui::StyleSpacing spacing = ui::DefaultStyleMetrics().spacing;
    Result<void> built = column.Value()->SetSpacing(spacing.small);
    if (built) {
        built = BuildName(*column.Value());
    }

    if (built) {
        built = BuildFace(*column.Value());
    }

    if (built) {
        built = BuildSubFaces(*column.Value());
    }

    if (built) {
        built = BuildRemove(*column.Value());
    }

    if (built) {
        built = card.Value()->SetPadding(
            {spacing.medium, spacing.medium, spacing.medium, spacing.medium});
    }

    if (built) {
        built = card.Value()->TryAddChild(SharedPtr<ui::Element>(column.Value()));
    }

    if (built) {
        built = SetSizeRange(TileSize, {TileSize.x, NumericLimits<float>::Max()});
    }

    if (built) {
        built = TryAddChild(SharedPtr<ui::Element>(card.Value()));
    }

    if (built) {
        card_ = Move(card.Value());
    }

    return built;
}

Result<void> TypefaceEntryTile::BuildName(ui::StackPanel& column) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = context_->ui.shaper;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator_, allocator_, shaper);
    auto name = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, shaper,
                                                           context_->ui.platform);
    if (!row || !marker || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    TypefaceEntryTile* self = this;
    Result<void> built = name.Value()->Initialize(
        {.fontSize = context_->ui.fontSize,
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [self](StringView text, Text& error) noexcept {
                 return self->CheckName(text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [self](StringView text, ui::TextCommitReason) noexcept { self->CommitName(text); })});
    if (built) {
        built = ui::SetTextToolTip(*name.Value(), allocator_, shaper, Text(NameToolTipText));
    }

    if (built) {
        built = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(marker.Value()),
                                        {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(name.Value()),
            {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = column.TryAddSlot(SharedPtr<ui::Element>(row.Value()), ui::Auto);
    }

    if (built) {
        marker_ = Move(marker.Value());
        name_ = Move(name.Value());
    }

    return built;
}

Result<void> TypefaceEntryTile::BuildFace(ui::StackPanel& column) noexcept {
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    TypefaceEntryTile* self = this;
    auto box = InspectorObjectEntryBox::Make(
        allocator_, context_->ui,
        {.allowedType = GeneratedType<FontFace>::Id(),
         .current = Delegate<ObjectHandle()>::CreateLambda(
             [self]() noexcept { return self->entry_.seen.face; }),
         .onChanged = Delegate<void(ObjectHandle)>::CreateLambda(
             [self](ObjectHandle face) noexcept { self->PickFace(face); }),
         .enabled = Delegate<bool()>::CreateLambda(
             [self]() noexcept { return self->context_->CanEdit(); })});
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    auto choose =
        ui::MakeIconButton(allocator_, context_->ui.shaper, FolderIcon, Text(ChooseFileToolTipText),
                           Delegate<void()>::CreateLambda([self]() noexcept {
                               if (self->context_->CanEdit()) {
                                   self->context_->chooseFile.ExecuteIfBound(self->entry_);
                               }
                           }));
    if (!choose) {
        return Result<void>::Failure(choose.Error());
    }

    Result<void> built = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    if (built) {
        built = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(box.Value()),
            {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(choose.Value()),
                                        {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = column.TryAddSlot(SharedPtr<ui::Element>(row.Value()), ui::Auto);
    }

    if (built) {
        faceBox_ = Move(box.Value());
        chooseFile_ = Move(choose.Value());
    }

    return built;
}

Result<void> TypefaceEntryTile::BuildSubFaces(ui::StackPanel& column) noexcept {
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, context_->ui.shaper);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    TypefaceEntryTile* self = this;
    Result<void> built = combo.Value()->Initialize(
        {.fontSize = context_->ui.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [self](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 if (cause != ui::SelectionCause::Direct) {
                     self->PickSubFace(index);
                 }
             })});
    if (built) {
        combo.Value()->SetVisibility(ui::Visibility::Collapsed);
        built = ui::SetTextToolTip(*combo.Value(), allocator_, context_->ui.shaper,
                                   Text(SubFaceToolTipText));
    }

    if (built) {
        built = column.TryAddSlot(SharedPtr<ui::Element>(combo.Value()), ui::Auto);
    }

    if (built) {
        subFaces_ = Move(combo.Value());
    }

    return built;
}

Result<void> TypefaceEntryTile::BuildRemove(ui::StackPanel& column) noexcept {
    TypefaceEntryTile* self = this;
    auto remove = ui::MakeIconButton(
        allocator_, context_->ui.shaper, ui::icons::Delete, Text(RemoveToolTipText),
        Delegate<void()>::CreateLambda([self]() noexcept {
            CompositeFontPanelContext& context = *self->context_;
            if (context.CanEdit()) {
                (void)context.Accept(context.edits->RemoveEntry(self->entry_));
            }
        }));
    if (!remove) {
        return Result<void>::Failure(remove.Error());
    }

    // 칸이 줄의 높이로 늘어나면 단추는 아래에 붙는다.
    if (auto added = column.TryAddSlot(SharedPtr<ui::Element>(remove.Value()),
                                       {.rule = ui::StackSizeRule::Fill,
                                        .alignment = ui::StackAlignment::Center,
                                        .mainAlignment = ui::StackAlignment::End});
        !added) {
        return added;
    }

    remove_ = Move(remove.Value());
    return Result<void>::Success();
}

Result<void> TypefaceEntryTile::Sync(const FontFamilyView& family, uint32 index,
                                     const FontIssueNotes& notes) noexcept {
    if (!card_ || index >= family.entries.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TypefaceEntryView& seen = family.entries[index];
    const bool isSame =
        bound_ && entry_.family.IsSame(family.ref) && entry_.index == index && entry_.seen == seen;
    if (!isSame) {
        name_->CancelEditMode();
    }

    const bool canEdit = context_->CanEdit();
    bound_ = true;
    entry_ = {.family = family.ref, .index = index, .seen = seen};
    name_->SetReadOnly(!canEdit);
    chooseFile_->SetEnabled(canEdit && context_->chooseFile.IsBound());
    remove_->SetVisibility(canEdit ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    Result<void> shown = name_->IsInEditMode() ? Result<void>::Success() : ShowName();
    if (shown) {
        shown = faceBox_->Refresh();
    }

    if (shown) {
        shown = ShowSubFaces();
    }

    if (shown) {
        shown = marker_->Show(notes);
    }

    return shown ? card_->SetStyleBrush(FontIssueBrush(ui::ThemeSlot::Panel, notes)) : Move(shown);
}

Result<void> TypefaceEntryTile::ShowName() noexcept {
    String name(allocator_);
    if (auto written = context_->WriteName(entry_.seen.name, name); !written) {
        return written;
    }

    return name.View() == name_->GetText() ? Result<void>::Success() : name_->SetText(name.View());
}

Result<void> TypefaceEntryTile::ShowSubFaces() noexcept {
    // 보이던 파일을 쥔 채 연다. 먼저 놓으면 이 칸만 쓰는 파일은 맞출 때마다 다시 읽힌다.
    SharedPtr<const EditedFontFile> file;
    if (!entry_.seen.face.IsNull() && context_->openFace.IsBound()) {
        // 읽지 못하는 face의 까닭은 검사와 미리보기가 알린다.
        if (auto opened = context_->openFace.Execute(entry_.seen.face); opened) {
            file = Move(opened.Value());
        }
    }

    file_ = Move(file);

    // 하위 face가 하나면 고를 것이 없다.
    if (!file_ || file_->faces.Size() <= 1) {
        subFaces_->SetVisibility(ui::Visibility::Collapsed);
        return Result<void>::Success();
    }

    const int32 count = static_cast<int32>(file_->faces.Size());
    const int32 chosen = entry_.seen.subFaceIndex;
    subFaces_->SetVisibility(ui::Visibility::Visible);
    subFaces_->SetEnabled(context_->CanEdit());
    return ShowFontFaceNames(*subFaces_, *file_, chosen >= 0 && chosen < count ? chosen : -1);
}

bool TypefaceEntryTile::CheckName(StringView text, Text& error) const noexcept {
    const FontFamilyView* const family =
        context_->names != nullptr ? context_->view.Find(entry_.family) : nullptr;
    if (family == nullptr) {
        // 놓였거나 사라진 것이다. 확정이 버린다.
        return true;
    }

    const auto checked = CheckTypefaceEntryName(*context_->names, *family, entry_.index, text);
    if (!checked || checked.Value() == TypefaceNameProblem::None) {
        return true;
    }

    error = TypefaceNameProblemText(checked.Value());
    return false;
}

void TypefaceEntryTile::CommitName(StringView text) noexcept {
    CompositeFontPanelContext& context = *context_;
    if (context.CanEdit() && context.Accept(context.edits->RenameEntry(entry_, text))) {
        // 다음에 맞출 때까지 고친 이름을 보인다.
        (void)context.Accept(name_->SetText(text));
    }
}

void TypefaceEntryTile::PickFace(ObjectHandle face) noexcept {
    CompositeFontPanelContext& context = *context_;
    if (context.CanEdit()) {
        (void)context.Accept(context.edits->SetEntryFace(entry_, face));
    }
}

void TypefaceEntryTile::PickSubFace(int32 index) noexcept {
    CompositeFontPanelContext& context = *context_;
    if (context.CanEdit() && index >= 0) {
        (void)context.Accept(context.edits->SetEntrySubFace(entry_, index));
    }
}

void TypefaceEntryTile::BeginRename(uint32 user) noexcept {
    name_->EnterEditingMode(user);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
