#include "ShellAssetEditors.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>

// 에셋 편집기 메뉴 등록이다(Docs/Design/MaterialEditor 5.7절 ME1b2 세부 5 — UE 에셋 편집기 메뉴
// 막대 File·Edit·Asset·Window·Tools·Help).
namespace rocks::editor {

namespace {

constexpr StringView AssetEditorMenuOwnerName = "AssetEditor";
constexpr StringView AssetEditorMenuRoot = "AssetEditor.";
constexpr StringView AssetEditorMainMenuSuffix = ".MainMenu";
constexpr StringView AssetEditorToolBarSuffix = ".ToolBar";
constexpr StringView AssetEditorMenuSeparator = ".";
constexpr StringView AssetEditorSaveEntry = "Save";
constexpr StringView AssetEditorUndoEntry = "Undo";
constexpr StringView AssetEditorRedoEntry = "Redo";
constexpr StringView AssetEditorFindInAssetBrowserEntry = "FindInAssetBrowser";

constexpr TextLiteral AssetEditorFileText = Loc("AssetEditor.Menu.File", "File");
constexpr TextLiteral AssetEditorEditText = Loc("AssetEditor.Menu.Edit", "Edit");
constexpr TextLiteral AssetEditorAssetText = Loc("AssetEditor.Menu.Asset", "Asset");
constexpr TextLiteral AssetEditorWindowText = Loc("AssetEditor.Menu.Window", "Window");
constexpr TextLiteral AssetEditorToolsText = Loc("AssetEditor.Menu.Tools", "Tools");
constexpr TextLiteral AssetEditorHelpText = Loc("AssetEditor.Menu.Help", "Help");
// Asset 메뉴 항목 글이다(UE AssetEditorToolkit.cpp 1252행 "Find in Content Browser..." — 명령 글은
// "Browse to Asset").
constexpr TextLiteral AssetEditorFindInAssetBrowserText =
    Loc("AssetEditor.Menu.Asset.FindInAssetBrowser", "Find in Asset Browser...");
// 툴바 공통 묶음 항목이다(UE AssetEditorToolkit.cpp 1436행 툴바 글 "Browse").
constexpr StringView AssetEditorBrowseEntry = "Browse";
constexpr TextLiteral AssetEditorBrowseText = Loc("AssetEditor.ToolBar.Browse", "Browse");

// 막대 항목 하나다(항목 이름·공통 하위 메뉴·글·자리, 주 창 하위 메뉴를 부모로 쓰면 그 이름).
struct AssetEditorBarItem {
    StringView entry;
    StringView common;
    TextLiteral label;
    MenuInsertPosition position;
    StringView shellParent;
};

constexpr AssetEditorBarItem AssetEditorBarItems[] = {
    {AssetEditorFileEntry,
     AssetEditorFileMenuName,
     AssetEditorFileText,
     MenuInsertPosition::First,
     {}},
    {AssetEditorEditEntry,
     AssetEditorEditMenuName,
     AssetEditorEditText,
     MenuInsertPosition::Default,
     {}},
    {AssetEditorAssetEntry,
     AssetEditorAssetMenuName,
     AssetEditorAssetText,
     MenuInsertPosition::Default,
     {}},
    {AssetEditorWindowEntry, AssetEditorWindowMenuName, AssetEditorWindowText,
     MenuInsertPosition::Default, ShellWindowMenuName},
    {AssetEditorToolsEntry, AssetEditorToolsMenuName, AssetEditorToolsText,
     MenuInsertPosition::Default, ShellToolsMenuName},
    {AssetEditorHelpEntry, AssetEditorHelpMenuName, AssetEditorHelpText, MenuInsertPosition::Last,
     ShellHelpMenuName},
};

Result<void> AppendAssetEditorMenuName(String& out, StringView name, StringView suffix) noexcept {
    out.Clear();
    Result<void> built = out.TryAppend(AssetEditorMenuRoot);
    if (built) {
        built = out.TryAppend(name);
    }

    if (built) {
        built = out.TryAppend(suffix);
    }

    return built;
}

MenuEntryDesc AssetEditorBarEntry(const AssetEditorBarItem& item, StringView subMenu) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::SubMenu,
                         .name = item.entry,
                         .label = item.label,
                         .subMenu = subMenu,
                         .insert = {.position = item.position}};
}

MenuEntryDesc AssetEditorCommandEntry(StringView name, Guid command, Text label = {},
                                      ui::VectorImageKey icon = {}) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::Command,
                         .name = name,
                         .label = Move(label),
                         .action = {.icon = icon},
                         .command = command};
}

} // namespace

Result<void> ShellAssetEditors::RegisterMenus() noexcept {
    if (menuOwner_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = menus_.CreateOwner(AssetEditorMenuOwnerName);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    // 공통 막대와 하위 메뉴 여섯이다. Window·Tools·Help는 주 창 채우기를 물려받는다(세부 5).
    Result<void> registered =
        menus_.RegisterMenu(menuOwner_, AssetEditorMainMenuName, {.kind = MenuKind::MenuBar});
    for (const AssetEditorBarItem& item : AssetEditorBarItems) {
        if (!registered) {
            break;
        }

        registered = menus_.RegisterMenu(menuOwner_, item.common, {.parent = item.shellParent});
        if (registered) {
            registered = menus_.AddEntry(menuOwner_, AssetEditorMainMenuName, {},
                                         AssetEditorBarEntry(item, item.common));
        }
    }

    // 공통 항목은 명령 항목이다(창 명령 목록에서 찾는다 — MenuAction에 문맥 인자가 없다).
    if (registered) {
        registered =
            menus_.AddEntry(menuOwner_, AssetEditorFileMenuName, AssetEditorFileSection,
                            AssetEditorCommandEntry(AssetEditorSaveEntry, AssetEditorSaveCommand));
    }

    if (registered) {
        registered =
            menus_.AddEntry(menuOwner_, AssetEditorEditMenuName, AssetEditorEditHistorySection,
                            AssetEditorCommandEntry(AssetEditorUndoEntry, GenericUndoCommand));
    }

    if (registered) {
        registered =
            menus_.AddEntry(menuOwner_, AssetEditorEditMenuName, AssetEditorEditHistorySection,
                            AssetEditorCommandEntry(AssetEditorRedoEntry, GenericRedoCommand));
    }

    if (registered) {
        registered = menus_.AddEntry(menuOwner_, AssetEditorAssetMenuName, AssetEditorAssetSection,
                                     AssetEditorCommandEntry(AssetEditorFindInAssetBrowserEntry,
                                                             AssetEditorFindInAssetBrowserCommand,
                                                             AssetEditorFindInAssetBrowserText));
    }

    // 툴바 공통 묶음이다(ME1b2b 세부 1 — UE GenerateCommonActionsToolbar Save·Browse). 뒤 구분선은
    // 편집기 묶음의 묶음 구분선이 맡는다(툴바 채우기가 묶음마다 BeginSection — 겹치지 않게).
    if (registered) {
        registered = menus_.RegisterMenu(menuOwner_, AssetEditorDefaultToolBarName,
                                         {.kind = MenuKind::ToolBar});
    }

    if (registered) {
        registered = menus_.AddEntry(
            menuOwner_, AssetEditorDefaultToolBarName, AssetEditorCommonActionsSection,
            AssetEditorCommandEntry(AssetEditorSaveEntry, AssetEditorSaveCommand, {},
                                    ui::icons::Save));
    }

    if (registered) {
        registered = menus_.AddEntry(
            menuOwner_, AssetEditorDefaultToolBarName, AssetEditorCommonActionsSection,
            AssetEditorCommandEntry(AssetEditorBrowseEntry, AssetEditorFindInAssetBrowserCommand,
                                    AssetEditorBrowseText, ui::icons::BrowseContent));
    }

    if (!registered) {
        menuOwner_.Reset();
    }

    return registered;
}

Result<void> ShellAssetEditors::NameEditorMenus(Entry& entry) noexcept {
    Result<void> named = AppendAssetEditorMenuName(entry.mainMenu, entry.editorName.View(),
                                                   AssetEditorMainMenuSuffix);
    if (named) {
        named = AppendAssetEditorMenuName(entry.toolBar, entry.editorName.View(),
                                          AssetEditorToolBarSuffix);
    }

    return named;
}

Result<void> ShellAssetEditors::EnsureEditorMenus(StringView name, TypeId type) noexcept {
    for (UniquePtr<EditorMenus>& menus : editorMenus_) {
        if (menus->name.View() == name) {
            menus->type = type;
            return Result<void>::Success();
        }
    }

    auto made = UniquePtr<EditorMenus>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    EditorMenus& menus = *made.Value();
    menus.type = type;
    Result<void> registered = menus.name.TryAssign(name);
    if (registered) {
        registered = editorMenus_.TryEnsureCapacity(editorMenus_.Size() + 1);
    }

    if (registered) {
        auto owner = menus_.CreateOwner(AssetEditorMenuOwnerName);
        registered = owner ? Result<void>::Success() : Result<void>::Failure(owner.Error());
        if (owner) {
            menus.owner = Move(owner.Value());
        }
    }

    // 편집기 막대는 공통 막대를 부모로 두고, 같은 이름 하위 메뉴 항목 여섯이 자기 하위 메뉴를
    // 가리켜 부모 항목을 대신한다(25.5절 1). 하위 메뉴는 공통 하위 메뉴를 부모로 둔다.
    String bar(allocator_);
    String sub(allocator_);
    if (registered) {
        registered = AppendAssetEditorMenuName(bar, name, AssetEditorMainMenuSuffix);
    }

    if (registered) {
        registered =
            menus_.RegisterMenu(menus.owner, bar.View(),
                                {.kind = MenuKind::MenuBar, .parent = AssetEditorMainMenuName});
    }

    for (const AssetEditorBarItem& item : AssetEditorBarItems) {
        if (!registered) {
            break;
        }

        sub.Clear();
        registered = sub.TryAppend(bar.View());
        if (registered) {
            registered = sub.TryAppend(AssetEditorMenuSeparator);
        }

        if (registered) {
            registered = sub.TryAppend(item.entry);
        }

        if (registered) {
            registered = menus_.RegisterMenu(menus.owner, sub.View(), {.parent = item.common});
        }

        if (registered) {
            registered =
                menus_.AddEntry(menus.owner, bar.View(), {}, AssetEditorBarEntry(item, sub.View()));
        }
    }

    // 편집기 툴바는 공통 툴바를 부모로 둔다(공통 묶음이 먼저 온다 — ME1b2b 세부 1).
    if (registered) {
        registered = AppendAssetEditorMenuName(bar, name, AssetEditorToolBarSuffix);
    }

    if (registered) {
        registered = menus_.RegisterMenu(
            menus.owner, bar.View(),
            {.kind = MenuKind::ToolBar, .parent = AssetEditorDefaultToolBarName});
    }

    if (!registered) {
        // 소유자를 놓으면 더한 것이 모두 빠진다.
        return registered;
    }

    // 위에서 확보했으므로 실패하지 않는다.
    (void)editorMenus_.TryPushBack(Move(made.Value()));
    return Result<void>::Success();
}

void ShellAssetEditors::DropOrphanEditorMenus() noexcept {
    for (usize at = 0; at < editorMenus_.Size();) {
        const EditorMenus& menus = *editorMenus_[at];
        // 기본 공장 메뉴와 아직 등록된 편집기 메뉴는 남긴다.
        const bool kept =
            menus.type == TypeId{} || extensions_.AssetEditorName(menus.type) == menus.name.View();
        bool used = false;
        for (const UniquePtr<Entry>& entry : entries_) {
            used = used || entry->editorName.View() == menus.name.View();
        }

        if (kept || used) {
            ++at;
            continue;
        }

        (void)editorMenus_.TryRemoveAt(at);
    }
}

} // namespace rocks::editor
