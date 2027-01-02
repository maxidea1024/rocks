#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserCommands.h"
#include "../AssetBrowserLog.h"
#include "../AssetBrowserWritablePath.h"
#include "../AssetEditorMissing.h"
#include "../Model/AssetBrowserIcons.h"
#include "AssetBrowserMenus.h"
#include "AssetBrowserTexts.h"
#include "AssetBrowserView.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <Localization/Loc.h>
#include <Platform/OpenFileWithDefaultApp.h>
#include <Platform/RevealInFileManager.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/CommonText.h>

// 고른 에셋의 메뉴와 조작이다(Docs/Design/RocksStrata 25장 STD82 — UE FAssetContextMenu·
// FAssetFileContextMenu): 열기, 저장, 폴더와 파일 관리자에서 보이기, 경로 복사, 임포트 원본.
namespace rocks::editor {

namespace AssetBrowserViewItems_cpp {

namespace {

constexpr StringView LineBreak = "\n";

constexpr TextLiteral EditText = Loc("AssetBrowser.Menu.Edit", "Edit...");
constexpr TextLiteral EditToolTipText =
    Loc("AssetBrowser.Menu.EditToolTip", "Opens the selected item(s) for edit");
constexpr TextLiteral RenameToolTipText =
    Loc("AssetBrowser.Menu.RenameToolTip", "Rename the selected item.");
constexpr TextLiteral DuplicateToolTipText =
    Loc("AssetBrowser.Menu.DuplicateToolTip", "Create a copy of the selected item(s).");
constexpr TextLiteral SaveText = Loc("AssetBrowser.Menu.Save", "Save");
constexpr TextLiteral SaveToolTipText =
    Loc("AssetBrowser.Menu.SaveToolTip", "Saves the item to file.");
constexpr TextLiteral DeleteToolTipText =
    Loc("AssetBrowser.Menu.DeleteToolTip", "Delete the selected items.");
constexpr TextLiteral ImportIntoText = Loc("AssetBrowser.Menu.ImportInto", "Import...");
constexpr TextLiteral ReimportText = Loc("AssetBrowser.Menu.Reimport", "Reimport");
constexpr TextLiteral ReimportToolTipText =
    Loc("AssetBrowser.Menu.ReimportToolTip",
        "Reimport the selected asset(s) from the source file on disk.");
constexpr TextLiteral ReimportWithNewFileText =
    Loc("AssetBrowser.Menu.ReimportWithNewFile", "Reimport With New File");
constexpr TextLiteral ReimportWithNewFileToolTipText =
    Loc("AssetBrowser.Menu.ReimportWithNewFileToolTip",
        "Reimport the selected asset from a new source file on disk.");
constexpr TextLiteral OpenSourceLocationText =
    Loc("AssetBrowser.Menu.OpenSourceLocation", "Open Source Location");
constexpr TextLiteral OpenSourceLocationToolTipText =
    Loc("AssetBrowser.Menu.OpenSourceLocationToolTip",
        "Opens the folder containing the source of the selected asset(s).");
constexpr TextLiteral OpenExternalText =
    Loc("AssetBrowser.Menu.OpenInExternalEditor", "Open In External Editor");
constexpr TextLiteral OpenExternalToolTipText =
    Loc("AssetBrowser.Menu.OpenInExternalEditorToolTip",
        "Open the selected asset(s) in the default external editor.");
constexpr TextLiteral ShowOnDiskToolTipText =
    Loc("AssetBrowser.Menu.ShowAssetInExplorerToolTip", "Finds this asset on disk");
constexpr TextLiteral CopyReferenceText = Loc("AssetBrowser.Menu.CopyReference", "Copy Reference");
constexpr TextLiteral CopyReferenceToolTipText =
    Loc("AssetBrowser.Menu.CopyReferenceToolTip",
        "Copies reference paths for the selected assets to the clipboard.");
constexpr TextLiteral CopyPathToolTipText =
    Loc("AssetBrowser.Menu.CopyPathToolTip",
        "Copies the paths of the selected assets to the clipboard.");
constexpr TextLiteral CopyFilePathText = Loc("AssetBrowser.Menu.CopyFilePath", "Copy File Path");
constexpr TextLiteral CopyFilePathToolTipText =
    Loc("AssetBrowser.Menu.CopyFilePathToolTip",
        "Copies the file paths on disk for the selected assets to the clipboard.");

Delegate<bool()> Enabled(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
}

// 줄마다 하나씩 잇는다.
Result<void> AddLine(String& text, StringView line) noexcept {
    if (!text.IsEmpty()) {
        if (auto broken = text.TryAppend(LineBreak); !broken) {
            return broken;
        }
    }

    return text.TryAppend(line);
}

} // namespace

} // namespace AssetBrowserViewItems_cpp

bool AssetBrowserView::HasSelection() const noexcept {
    const ui::ListView* view = AssetView();
    return view != nullptr && !view->SelectedKeys().IsEmpty();
}

bool AssetBrowserView::CanOpenSelection() const noexcept {
    const ui::ListView* view = AssetView();
    if (view == nullptr) {
        return false;
    }

    for (const uint64 key : view->SelectedKeys()) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid() || IsPendingCreate(key) || IsPendingFolder(key)) {
            continue;
        }

        if (entry.folder || (kinds_ != nullptr &&
                             kinds_->CanOpen(model_.Type(model_.ItemAt(entry.index).type).id))) {
            return true;
        }
    }

    return false;
}

Text AssetBrowserView::SelectionEditToolTip() noexcept {
    const ui::ListView* view = AssetView();
    if (view == nullptr || view->SelectedKeys().Size() != 1 || CanOpenSelection()) {
        return EditToolTipText;
    }

    const uint64 key = view->SelectedKeys()[0];
    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    if (!entry.IsValid() || entry.folder || IsPendingCreate(key) || IsPendingFolder(key)) {
        return EditToolTipText;
    }

    const AssetBrowserItem& item = model_.ItemAt(entry.index);
    return AssetEditorMissingText(session_, kinds_, model_.Type(item.type).id, item.path.View());
}

void AssetBrowserView::OpenSelection() noexcept {
    Array<uint64> keys(allocator_);
    if (const ui::ListView* view = AssetView();
        view == nullptr || !keys.TryAppend(view->SelectedKeys())) {
        return;
    }

    // 여는 동안 모델이 다시 지어질 수 있어 키로 매번 찾는다.
    for (const uint64 key : keys) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid()) {
            continue;
        }

        if (!entry.folder) {
            OpenAsset(entry.index);
        } else if (keys.Size() == 1) {
            Navigate(entry.index, true);
        }
    }
}

bool AssetBrowserView::CanSaveSelection() const noexcept {
    const ui::ListView* view = AssetView();
    if (view == nullptr || saving_ == nullptr || (actions_ && actions_->IsBusy())) {
        return false;
    }

    for (const uint64 key : view->SelectedKeys()) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (entry.IsValid() && !entry.folder && !IsPendingCreate(key) &&
            IsAssetBrowserWritablePath(session_.Layout(), model_.ItemAt(entry.index).path.View())) {
            return true;
        }
    }

    return false;
}

void AssetBrowserView::SaveSelection() noexcept {
    Array<AssetId> assets(allocator_);
    if (!CanSaveSelection() || !SelectedAssets(assets)) {
        return;
    }

    // 실패는 서비스가 대화상자로 알린다.
    (void)saving_->SaveAssets(assets.View());
}

void AssetBrowserView::OpenParentFolder() noexcept {
    if (const AssetBrowserFolder* folder = model_.Folder(CurrentFolder())) {
        Navigate(folder->parent, true);
    }
}

void AssetBrowserView::ShowSelectionInFolder() noexcept {
    Array<uint64> keys(allocator_);
    const ui::ListView* view = AssetView();
    if (view == nullptr || view->SelectedKeys().IsEmpty()) {
        return;
    }

    Result<void> shown = keys.TryAppend(view->SelectedKeys());
    if (shown) {
        shown = ShowInFolder(keys.View());
    }

    if (!shown) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not show the selection in its folder ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void AssetBrowserView::CopySelectionPaths() noexcept {
    const ui::ListView* view = AssetView();
    if (view == nullptr) {
        return;
    }

    String text(allocator_);
    for (const uint64 key : shown_) {
        if (view->IsSelected(key) && !AssetBrowserViewItems_cpp::AddLine(text, PathOfKey(key))) {
            Log::Warning(LogAssetBrowser, "The Asset Browser could not list the paths to copy");
            return;
        }
    }

    WriteClipboard(text.View());
}

bool AssetBrowserView::SelectionFiles(Array<String>& out) const noexcept {
    const ui::ListView* view = AssetView();
    if (view == nullptr) {
        return false;
    }

    for (const uint64 key : shown_) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!view->IsSelected(key) || !entry.IsValid() || entry.folder) {
            continue;
        }

        auto parsed = ParseLogicalPath(allocator_, model_.ItemAt(entry.index).path.View());
        if (!parsed) {
            continue;
        }

        auto found = session_.Service().Index().FindByPath(parsed.Value());
        if (!found || found.Value()->derived) {
            continue;
        }

        const StringView content = session_.Layout().ContentDirectory(found.Value()->mount);
        String file(allocator_);
        if (content.IsEmpty() || !file.TryAssign(content) || !file.TryAppend("/") ||
            !file.TryAppend(found.Value()->fileName.View()) || !out.TryPushBack(Move(file))) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not list the files of the selection");
            return false;
        }
    }

    return !out.IsEmpty();
}

void AssetBrowserView::ShowSelectionInExplorer() noexcept {
    Array<String> files(allocator_);
    if (!SelectionFiles(files)) {
        return;
    }

    for (const String& file : files) {
        if (const auto shown = platform::RevealInFileManager(file.Data(), file.ByteCount());
            !shown) {
            Log::Warning(LogAssetBrowser, "{Path} could not be shown in the file manager ({Error})",
                         file.View(), ErrorCodeName(FileErrorCode(shown)));
        }
    }
}

void AssetBrowserView::CopySelectionFiles() noexcept {
    Array<String> files(allocator_);
    String text(allocator_);
    if (!SelectionFiles(files)) {
        return;
    }

    for (const String& file : files) {
        if (!AssetBrowserViewItems_cpp::AddLine(text, file.View())) {
            Log::Warning(LogAssetBrowser, "The Asset Browser could not list the files to copy");
            return;
        }
    }

    WriteClipboard(text.View());
}

void AssetBrowserView::OpenSelectionSources(bool external) noexcept {
    Array<StringView> paths(allocator_);
    if (!SelectedAssetPaths(paths)) {
        return;
    }

    for (const StringView path : paths) {
        AssetImportStatus status(allocator_);
        AssetOperationReport report(allocator_);
        if (auto read = session_.ReimportStatus(path, status, report); !read) {
            Log::Warning(LogAssetBrowser, "The source of '{Path}' could not be found ({Error})",
                         path, ErrorCodeName(read.Error()));
            continue;
        }

        for (const AssetImportSourceStatus& source : status.sources) {
            if (source.state != AssetDiagnosticCode::None || source.path.IsEmpty()) {
                Log::Warning(LogAssetBrowser, "The source '{Source}' of '{Path}' was not found",
                             source.path.IsEmpty() ? source.relative.View() : source.path.View(),
                             path);
                continue;
            }

            const StringView file = source.path.View();
            const auto opened =
                external ? platform::OpenFileWithDefaultApp(file.Data(), file.ByteCount())
                         : platform::RevealInFileManager(file.Data(), file.ByteCount());
            if (!opened) {
                Log::Warning(LogAssetBrowser, "The source '{Source}' could not be opened ({Error})",
                             file, ErrorCodeName(FileErrorCode(opened)));
            }
        }
    }
}

void AssetBrowserView::WriteClipboard(StringView text) noexcept {
    if (text.IsEmpty()) {
        return;
    }

    if (auto written = platform::WriteClipboardText(text); !written) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not write to the clipboard ({Error})",
                     ErrorCodeName(written.Error()));
    }
}

void AssetBrowserView::FillItemMenuSection(AssetBrowserMenuSection section,
                                           ui::MenuBuilder& menu) noexcept {
    using namespace AssetBrowserViewItems_cpp;
    AssetBrowserView* self = this;
    const uint32 user = menuUser_;
    const AssetBrowserMenuState state = MenuState();
    switch (section) {
    case AssetBrowserMenuSection::Reimport:
        // 빈 에셋에 원본을 넣는 항목은 쓸 수 있을 때만 있다(23.5절 7).
        if (state.importInto) {
            menu.AddEntry(ImportIntoText, {.execute = Delegate<void()>::CreateLambda(
                                               [self]() noexcept { self->ImportIntoSelection(); }),
                                           .icon = AssetImportIcon});
        }

        // 임포트한 에셋만 골랐을 때만 묶음이 있다(UE AreImportedAssetActionsVisible).
        if (!state.reimport) {
            break;
        }

        menu.AddEntry(ReimportText, {.execute = Delegate<void()>::CreateLambda(
                                         [self]() noexcept { self->ReimportSelection(); }),
                                     .icon = AssetReimportIcon,
                                     .toolTip = ReimportToolTipText});
        if (state.reimportWithFile) {
            menu.AddEntry(ReimportWithNewFileText,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self]() noexcept { self->ReimportSelectionWithNewFile(); }),
                           .icon = AssetReimportIcon,
                           .toolTip = ReimportWithNewFileToolTipText});
        }

        menu.AddEntry(OpenSourceLocationText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->OpenSelectionSources(false); }),
                       .icon = AssetShowOnDiskIcon,
                       .toolTip = OpenSourceLocationToolTipText});
        menu.AddEntry(OpenExternalText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->OpenSelectionSources(true); }),
                       .icon = AssetOpenExternalIcon,
                       .toolTip = OpenExternalToolTipText});
        break;
    case AssetBrowserMenuSection::Edit:
        menu.AddEntry(EditText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->OpenSelection(); }),
                       .canExecute = Enabled(CanOpenSelection()),
                       .icon = ui::icons::Edit,
                       .toolTip = SelectionEditToolTip()},
                      ShortcutOf(AssetBrowserOpenCommand));
        menu.AddEntry(ui::CommonText::Rename,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->BeginRename(user); }),
                       .canExecute = Enabled(state.rename),
                       .icon = AssetRenameIcon,
                       .toolTip = RenameToolTipText},
                      ShortcutOf(GenericRenameCommand));
        menu.AddEntry(ui::CommonText::Duplicate,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->DuplicateSelection(user); }),
                       .canExecute = Enabled(state.duplicate),
                       .icon = AssetDuplicateIcon,
                       .toolTip = DuplicateToolTipText},
                      ShortcutOf(GenericDuplicateCommand));
        menu.AddEntry(SaveText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->SaveSelection(); }),
                       .canExecute = Enabled(CanSaveSelection()),
                       .icon = ui::icons::Save,
                       .toolTip = SaveToolTipText},
                      ShortcutOf(AssetBrowserSaveCommand));
        menu.AddEntry(ui::CommonText::Delete,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->DeleteSelection(); }),
                       .canExecute = Enabled(state.remove),
                       .icon = ui::icons::Delete,
                       .toolTip = DeleteToolTipText},
                      ShortcutOf(GenericDeleteCommand));
        break;
    case AssetBrowserMenuSection::Explore: {
        Array<String> files(allocator_);
        menu.AddEntry(AssetBrowserShowInFolderCommandText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->ShowSelectionInFolder(); }),
                       .icon = ui::icons::BrowseContent,
                       .toolTip = AssetBrowserShowInFolderCommandToolTipText},
                      ShortcutOf(AssetBrowserShowInFolderCommand));
        menu.AddEntry(AssetBrowserShowInExplorerText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->ShowSelectionInExplorer(); }),
                       .canExecute = Enabled(SelectionFiles(files)),
                       .icon = AssetShowOnDiskIcon,
                       .toolTip = ShowOnDiskToolTipText});
        break;
    }
    case AssetBrowserMenuSection::References: {
        // 고른 에셋마다 한 줄이다(33.11절 4). UE의 Object Path와 Package Path는 여기서 같은
        // 경로라 항목 하나다.
        String references(allocator_);
        Array<String> files(allocator_);
        menu.AddEntry(CopyReferenceText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->CopyReferences(); }),
                       .canExecute = Enabled(SelectionReferenceText(references)),
                       .icon = ui::icons::Copy,
                       .toolTip = CopyReferenceToolTipText},
                      ShortcutOf(GenericCopyCommand));
        menu.AddEntry(AssetBrowserCopyPathText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->CopySelectionPaths(); }),
                       .icon = ui::icons::Copy,
                       .toolTip = CopyPathToolTipText},
                      ShortcutOf(AssetBrowserCopyPathCommand));
        menu.AddEntry(CopyFilePathText, {.execute = Delegate<void()>::CreateLambda(
                                             [self]() noexcept { self->CopySelectionFiles(); }),
                                         .canExecute = Enabled(SelectionFiles(files)),
                                         .icon = ui::icons::Copy,
                                         .toolTip = CopyFilePathToolTipText});
        // 고른 에셋 전부를 뿌리로 연다(33.14절 4).
        menu.AddEntry(AssetBrowserReferenceViewerCommandText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->ShowSelectionReferences(); }),
                       .canExecute = Enabled(CanShowSelectionReferences()),
                       .icon = panel_icons::ReferenceViewer,
                       .toolTip = AssetBrowserReferenceViewerToolTipText},
                      ShortcutOf(AssetBrowserReferenceViewerCommand));
        break;
    }
    default:
        break;
    }
}

} // namespace rocks::editor
