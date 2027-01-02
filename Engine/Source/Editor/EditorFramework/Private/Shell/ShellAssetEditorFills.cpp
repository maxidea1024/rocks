#include "ShellAssetEditors.h"
#include "ShellAssetEditing.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Commands/HistoryMenuText.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 에셋 편집기 창의 메뉴 가운데 글이나 켜짐이 창의 상태를 따르는 항목이다(Docs/Design/RocksStrata
// 33.16절 — UE FMainMenu, FAssetEditorToolkit::FillDefaultAssetMenuCommands).
namespace rocks::editor {

namespace {

namespace asset_editor_fills_file {

// UE AssetEditorToolkit.cpp 1252행 "Find in Content Browser..."다. 명령 글은 "Browse to Asset"이다.
constexpr TextLiteral FindText =
    Loc("AssetEditor.Menu.Asset.FindInAssetBrowser", "Find in Asset Browser...");
constexpr TextLiteral ReimportText = Loc("AssetEditor.Menu.Asset.Reimport", "Reimport {Name}...");
constexpr TextLiteral ReimportToolTipText =
    Loc("AssetEditor.Menu.Asset.ReimportToolTip", "Reimports this {Type}");

constexpr ui::VectorImageKey ReimportIcon = ui::VectorImageKey::FromPath("MeshEditor/Reimport");

// 에셋 창에서도 되는 주 창 명령이다. Save Current Level은 넣지 않는다 — Ctrl+S는 그 창의 에셋을
// 저장한다.
constexpr Guid SharedCommands[] = {MainFrameSaveAllCommand, MainFrameChooseFilesToSaveCommand,
                                   MainFrameKeyboardShortcutsCommand};

} // namespace asset_editor_fills_file

} // namespace

using namespace asset_editor_fills_file;

Result<void> ShellAssetEditors::MakeSharedCommands(Entry& entry) noexcept {
    const ui::CommandList* source = services_.mainFrameCommands;
    if (services_.mainFrame == nullptr || source == nullptr) {
        return Result<void>::Success();
    }

    auto shared = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *services_.mainFrame,
                                                      bindings_);
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    for (const Guid command : SharedCommands) {
        auto mapped = shared.Value()->Map(
            command, {.execute = Delegate<void()>::CreateLambda(
                          [source, command]() noexcept { (void)source->Execute(command); }),
                      .canExecute = Delegate<bool()>::CreateLambda([source, command]() noexcept {
                          return source->IsMapped(command) && source->IsEnabled(command);
                      })});
        if (!mapped) {
            return mapped;
        }
    }

    entry.shared = Move(shared.Value());
    return Result<void>::Success();
}

Result<void> ShellAssetEditors::FillHistory(ui::MenuBuilder& menu,
                                            const MenuFillContext& context) const noexcept {
    const AssetEditorMenuContext* editor = context.Find<AssetEditorMenuContext>();
    const Entry* entry = editor != nullptr ? FindEntry(editor->asset) : nullptr;
    const ui::CommandList* commands = context.FindCommands(GenericUndoCommand);
    if (entry == nullptr || commands == nullptr) {
        return Result<void>::Success();
    }

    menu.AddEntry(UndoMenuText(entry->document),
                  CommandMenuAction(*commands, GenericUndoCommand, Text()),
                  CommandShortcut(*commands, GenericUndoCommand));
    menu.AddEntry(RedoMenuText(entry->document),
                  CommandMenuAction(*commands, GenericRedoCommand, Text()),
                  CommandShortcut(*commands, GenericRedoCommand));
    return Result<void>::Success();
}

Result<void> ShellAssetEditors::FillAssetActions(ui::MenuBuilder& menu,
                                                 const MenuFillContext& context) const noexcept {
    if (const ui::CommandList* commands =
            context.FindCommands(AssetEditorFindInAssetBrowserCommand)) {
        menu.AddCommand(AssetEditorFindInAssetBrowserCommand, *commands, ui::MenuCheckKind::None,
                        {}, FindText);
    }

    const AssetEditorMenuContext* editor = context.Find<AssetEditorMenuContext>();
    const Entry* entry = editor != nullptr ? FindEntry(editor->asset) : nullptr;
    if (entry == nullptr || !entry->reimport || !entry->reimport->CanReimport()) {
        return Result<void>::Success();
    }

    String name(allocator_);
    if (auto named = AssetName(entry->id, name); !named) {
        return named;
    }

    const AssetKindDesc* kind = kinds_ != nullptr ? kinds_->Find(entry->editorType) : nullptr;
    // 메뉴가 열린 동안 창이 닫힐 수 있으므로 누를 때 id로 다시 찾는다.
    const ShellAssetEditors* self = this;
    const AssetId asset = entry->id;
    menu.AddEntry(Text::Format(ReimportText, {{"Name", Text::FromValue(name.View())}}),
                  {.execute = Delegate<void()>::CreateLambda([self, asset]() noexcept {
                       const Entry* live = self->FindEntry(asset);
                       if (live == nullptr || !live->reimport) {
                           return;
                       }

                       if (auto requested = live->reimport->Request(AssetReimportMode::Recorded);
                           !requested) {
                           Log::Warning(LogEditorFramework,
                                        "The asset could not be reimported ({Error})",
                                        ErrorCodeName(requested.Error()));
                       }
                   }),
                   .icon = ReimportIcon,
                   .toolTip = kind != nullptr ? Text::Format(ReimportToolTipText,
                                                             {{"Type", kind->displayName.Clone()}})
                                              : Text()});
    return Result<void>::Success();
}

} // namespace rocks::editor
