// layer info를 폴더에서 채우는 방식을 묻는 창(Docs/Design/Terrain 8.10.5절).
#include "TerrainAutoFillDialog.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainAutoFillOptions.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/CustomDialogButton.h>
#include <ToolElements/Dialogs/CustomDialogButtonRole.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr TextLiteral AutoFillTitle =
    Loc("TerrainEditor.Layers.AutoFill.Title", "Auto-Fill Target Layer Assets");
constexpr TextLiteral AutoFillFolderText =
    Loc("TerrainEditor.Layers.AutoFill.Folder",
        "This operation will assign the layer info assets found within the default asset folder "
        "{Folder} to the terrain's target layers.");
constexpr TextLiteral AutoFillCreateText =
    Loc("TerrainEditor.Layers.AutoFill.Create",
        "Create new assets in the default folder if none are found.");
constexpr TextLiteral AutoFillWhichText =
    Loc("TerrainEditor.Layers.AutoFill.Which", "Please specify which target layers should be set.");
constexpr TextLiteral AutoFillNewText =
    Loc("TerrainEditor.Layers.AutoFill.New", "Do you want to auto-fill all target layers?");
constexpr TextLiteral AutoFillUnassignedText =
    Loc("TerrainEditor.Layers.AutoFill.Unassigned", "Unassigned Layers Only");
constexpr TextLiteral AutoFillAllText = Loc("TerrainEditor.Layers.AutoFill.All", "All Layers");
constexpr TextLiteral AutoFillAcceptText = ui::CommonText::Ok;
constexpr TextLiteral AutoFillCancelText = ui::CommonText::Cancel;

// 단추의 차례다. New 도구의 창에는 첫 단추와 취소만 있다.
constexpr int32 AutoFillUnassignedButton = 0;
constexpr int32 AutoFillAllButton = 1;

constexpr float AutoFillWidth = 420.0f;
constexpr float AutoFillLineGap = 10.0f;

} // namespace

TerrainAutoFillDialog::TerrainAutoFillDialog(Allocator& allocator,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)) {
}

TerrainAutoFillDialog::~TerrainAutoFillDialog() = default;

Result<void> TerrainAutoFillDialog::Open(const ui::Element& from, StringView folder,
                                         bool isNewTerrain, AcceptCallback&& accept) noexcept {
    if (dialog_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto content = MakeContent(folder, isNewTerrain);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    ui::CustomDialogButton buttons[] = {
        {.text = Text(AutoFillUnassignedText),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(AutoFillAllText)},
        {.text = Text(AutoFillCancelText), .role = ui::CustomDialogButtonRole::Cancel}};
    ui::CustomDialogButton newButtons[] = {
        {.text = Text(AutoFillAcceptText),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(AutoFillCancelText), .role = ui::CustomDialogButtonRole::Cancel}};
    auto made = dialog.Value()->Initialize(
        {.title = Text(AutoFillTitle),
         .content = content.Value(),
         .buttons = isNewTerrain ? Span<ui::CustomDialogButton>(newButtons)
                                 : Span<ui::CustomDialogButton>(buttons)});
    if (!made) {
        return made;
    }

    dialog_ = dialog.Value();
    accept_ = Move(accept);
    isNewTerrain_ = isNewTerrain;
    const auto closed = [self = SharedFromThis()](int32 pressed) noexcept {
        self->Closed(pressed);
    };
    auto shown = dialog_->Show(from, ui::CustomDialog::ClosedCallback::CreateLambda(closed));
    if (!shown) {
        accept_ = {};
    }

    return shown;
}

Result<SharedPtr<ui::Element>> TerrainAutoFillDialog::MakeContent(StringView folder,
                                                                  bool isNewTerrain) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto create = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto explain = ui::MakePlainLabel(
        allocator_, shaper_, AutoFillFolderText.Format({{"Folder", Text::FromValue(folder)}}),
        ui::NormalFontSize);
    auto option =
        ui::MakePlainLabel(allocator_, shaper_, Text(AutoFillCreateText), ui::NormalFontSize);
    auto which = ui::MakePlainLabel(allocator_, shaper_,
                                    Text(isNewTerrain ? AutoFillNewText : AutoFillWhichText),
                                    ui::NormalFontSize);
    if (!lines || !create || !explain || !option || !which) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto made = explain.Value()->SetWrapping(AutoFillWidth, text::TextAlignment::Left);
    if (made) {
        made = create.Value()->TryAddChild(option.Value());
    }

    if (made) {
        made = create.Value()->SetState(ui::CheckState::Unchecked);
    }

    const SharedPtr<ui::Element> children[] = {explain.Value(), create.Value(), which.Value()};
    for (const SharedPtr<ui::Element>& child : children) {
        if (made) {
            made = lines.Value()->TryAddSlot(child, ui::Auto);
        }
    }

    if (made) {
        made = lines.Value()->SetSpacing(AutoFillLineGap);
    }

    if (!made) {
        return Made::Failure(made.Error());
    }

    create_ = create.Value();
    return Made::Success(lines.Value());
}

void TerrainAutoFillDialog::Closed(int32 pressed) noexcept {
    // 부르는 동안 이 객체가 다시 쓰이지 않게 먼저 옮긴다.
    const AcceptCallback accept = Move(accept_);
    const bool isAll = !isNewTerrain_ && pressed == AutoFillAllButton;
    if (pressed == AutoFillUnassignedButton || isAll) {
        accept.ExecuteIfBound(TerrainAutoFillOptions{.includesAssigned = isAll,
                                                     .createsMissing = create_->GetState() ==
                                                                       ui::CheckState::Checked});
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
