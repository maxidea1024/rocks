#include "ShellToolBar.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Layout/Overlay.h>

// 주 툴바의 Add 콤보 몫이다(Docs/Design/RocksStrata 36장 36.3절 16 — UE
// FLevelEditorToolBar::RegisterAddMenu·FLevelEditorActionCallbacks::ImportContent).
namespace rocks::editor {

namespace {

constexpr TextLiteral ToolBarAddText = Loc("Shell.ToolBar.Add", "Add");
constexpr TextLiteral ToolBarAddToolTip =
    Loc("Shell.ToolBar.AddToolTip", "Quickly add to the project.");
constexpr TextLiteral GetContentHeadingText = Loc("Shell.AddMenu.GetContent", "Get Content");
constexpr TextLiteral ImportContentText = Loc("Shell.AddMenu.ImportContent", "Import Content...");
constexpr TextLiteral ImportContentToolTip =
    Loc("Shell.AddMenu.ImportContentToolTip", "Import Content into a specified location");
// 경로 대화상자 제목과 처음 폴더다(UE ChooseImportRootContentPath, Path = "/Game").
constexpr TextLiteral ImportContentTitleText =
    Loc("Shell.Dialog.ImportContentTitle", "Choose a location to import the content into");
constexpr StringView ImportContentDefaultFolder = "/Game";
constexpr TextLiteral ImportFailedTitleText = Loc("Shell.Error.ImportTitle", "Import Content");
constexpr TextLiteral ImportFailedText =
    Loc("Shell.Error.Import", "The content could not be imported into ''{Path}'' ({Error}).");

} // namespace

Result<void> ShellToolBar::RegisterAddEntries() noexcept {
    auto added = registry_.RegisterMenu(owner_, ShellAddQuickMenuName);
    if (added) {
        added = registry_.AddSection(owner_, ShellAddQuickMenuName,
                                     {.name = ShellAddGetContentSection,
                                      .heading = Text(GetContentHeadingText),
                                      .insert = {.position = MenuInsertPosition::First}});
    }

    if (added) {
        added = registry_.AddEntry(
            owner_, ShellAddQuickMenuName, ShellAddGetContentSection,
            {.kind = MenuEntryKind::Action,
             .name = ShellAddImportContentEntry,
             .label = ImportContentText,
             .action = {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                            if (auto opened = ImportContent(); !opened) {
                                Log::Warning(LogEditorFramework,
                                             "Import Content could not open its path dialog "
                                             "({Error})",
                                             ErrorCodeName(opened.Error()));
                            }
                        }),
                        .canExecute = Delegate<bool()>::CreateLambda(
                            [this]() noexcept { return CanImportContent(); }),
                        .toolTip = ImportContentToolTip}});
    }

    if (added) {
        added = registry_.AddEntry(
            owner_, ShellMainToolBarName, ShellToolBarContentSection,
            {.kind = MenuEntryKind::SubMenu,
             .name = ShellToolBarAddContentEntry,
             .label = ToolBarAddText,
             .action = {.icon = ShellAddContentIcon,
                        .toolTip = ToolBarAddToolTip,
                        .overlayIcon = ShellAddContentBadgeIcon,
                        .overlayColor = ui::ColorRef::FromTheme(ui::ThemeSlot::AccentGreen)},
             .subMenu = ShellAddQuickMenuName});
    }

    return added;
}

bool ShellToolBar::CanImportContent() const noexcept {
    return host_ && assetBrowsing_.CanOpenPathDialog();
}

bool ShellToolBar::IsChoosingImportFolder() const noexcept {
    return assetBrowsing_.IsPathDialogOpen();
}

Result<void> ShellToolBar::ImportContent() noexcept {
    if (!CanImportContent()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ShellToolBar* self = this;
    return assetBrowsing_.OpenPathDialog(
        *host_,
        {.title = Text(ImportContentTitleText),
         .mode = PathPickerMode::Folder,
         .defaultFolder = ImportContentDefaultFolder},
        PathDialogCallback::CreateLambda(
            [self](StringView folder) noexcept { self->ImportInto(folder); }));
}

void ShellToolBar::ImportInto(StringView folder) noexcept {
    auto imported = assetBrowsing_.ImportInto(folder);
    if (imported) {
        Log::Info(LogEditorFramework, "Import Content opened the import for '{Path}'", folder);
        return;
    }

    Log::Error(LogEditorFramework, "The content could not be imported into '{Path}' ({Error})",
               folder, ErrorCodeName(imported.Error()));
    ShowImportError(folder, imported.Error());
}

void ShellToolBar::ShowImportError(StringView folder, ErrorCode error) noexcept {
    if (!host_) {
        return;
    }

    if (message_ && message_->IsOpen()) {
        (void)message_->Close();
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    if (shown) {
        shown = dialog.Value()->Initialize(
            {.category = ui::AppMessageCategory::Error,
             .type = ui::AppMessageType::Ok,
             .message =
                 Text::Format(ImportFailedText, {{"Path", Text::FromValue(folder)},
                                                 {"Error", Text::FromValue(ErrorCodeName(error))}}),
             .title = ImportFailedTitleText});
    }

    if (shown) {
        message_ = dialog.Value();
        shown = message_->Show(*host_, ui::MessageDialog::ResultCallback::CreateLambda(
                                           [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework,
                     "The Import Content error message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor
