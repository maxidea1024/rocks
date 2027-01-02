#include "ShellAssetEditors.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <UiFramework/Menus/MenuBuilder.h>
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
// 편집기 배치 파일 이름 앞부분이다(`AssetEditor-<name>` — MaterialEditor 5.7절 ME1b3 세부 9).
constexpr StringView AssetEditorLayoutPrefix = "AssetEditor-";
// 배치를 따로 저장하는 창(AssetEditorContent::layoutVariant)의 이름 앞에 온다.
constexpr StringView AssetEditorLayoutVariantMark = "-";
static_assert(AssetEditorLayoutPrefix.ByteCount() + AssetEditorNameMaxBytes <= MaxLayoutNameBytes,
              "the asset editor layout name must fit the layout file name limit");
constexpr StringView AssetEditorSaveEntry = "Save";
constexpr StringView AssetEditorSaveAllEntry = "SaveAll";
constexpr StringView AssetEditorChooseFilesToSaveEntry = "ChooseFilesToSave";

constexpr TextLiteral AssetEditorFileText = Loc("AssetEditor.Menu.File", "File");
constexpr TextLiteral AssetEditorEditText = Loc("AssetEditor.Menu.Edit", "Edit");
constexpr TextLiteral AssetEditorAssetText = Loc("AssetEditor.Menu.Asset", "Asset");
constexpr TextLiteral AssetEditorWindowText = Loc("AssetEditor.Menu.Window", "Window");
constexpr TextLiteral AssetEditorToolsText = Loc("AssetEditor.Menu.Tools", "Tools");
constexpr TextLiteral AssetEditorHelpText = Loc("AssetEditor.Menu.Help", "Help");
// 묶음 머리글이다(UE MainMenu.cpp RegisterFileMenu·RegisterEditMenu, AssetEditorToolkit.cpp
// "Actions").
constexpr TextLiteral AssetEditorSaveHeadingText = Loc("AssetEditor.Menu.File.SaveHeading", "Save");
constexpr TextLiteral AssetEditorHistoryHeadingText =
    Loc("AssetEditor.Menu.Edit.HistoryHeading", "History");
constexpr TextLiteral AssetEditorConfigurationHeadingText =
    Loc("AssetEditor.Menu.Edit.ConfigurationHeading", "Configuration");
constexpr TextLiteral AssetEditorActionsHeadingText =
    Loc("AssetEditor.Menu.Asset.ActionsHeading", "Actions");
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

MenuEntryDesc AssetEditorCommandEntry(StringView name, Guid command,
                                      ui::VectorImageKey icon = {}) noexcept {
    return MenuEntryDesc{
        .kind = MenuEntryKind::Command, .name = name, .action = {.icon = icon}, .command = command};
}

// 툴바 공통 묶음의 항목이다. 아이콘만 보이고(UE GenerateCommonActionsToolbar — 글은 좁아서 접힌
// 메뉴에만) 편집기 묶음의 글은 그대로다.
MenuEntryDesc AssetEditorToolBarEntry(StringView name, Guid command, Text label,
                                      ui::VectorImageKey icon) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::Command,
                         .name = name,
                         .label = Move(label),
                         .action = {.icon = icon},
                         .command = command,
                         .showLabel = false};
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

    if (registered) {
        registered = RegisterCommonEntries();
    }

    // Window 메뉴 맨 앞 편집기 탭 묶음이다(ME1b3 세부 8 — 동적, 창 docks의 listed 탭).
    if (registered) {
        ShellAssetEditors* self = this;
        registered = menus_.AddDynamicSection(
            menuOwner_, AssetEditorWindowMenuName,
            {.name = AssetEditorTabsSection, .insert = {.position = MenuInsertPosition::First}},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                     return self->FillTabs(menu, context);
                 })});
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
            AssetEditorToolBarEntry(AssetEditorSaveEntry, AssetEditorSaveCommand, {},
                                    ui::icons::Save));
    }

    if (registered) {
        registered = menus_.AddEntry(
            menuOwner_, AssetEditorDefaultToolBarName, AssetEditorCommonActionsSection,
            AssetEditorToolBarEntry(AssetEditorBrowseEntry, AssetEditorFindInAssetBrowserCommand,
                                    AssetEditorBrowseText, ui::icons::BrowseContent));
    }

    if (!registered) {
        menuOwner_.Reset();
    }

    return registered;
}

Result<void> ShellAssetEditors::RegisterCommonEntries() noexcept {
    // File "Save" 묶음이다(UE FMainMenu::RegisterFileMenu에 에셋 편집기가 Save를 맨 앞에 더한다).
    auto added =
        menus_.AddSection(menuOwner_, AssetEditorFileMenuName,
                          {.name = AssetEditorFileSection, .heading = AssetEditorSaveHeadingText});
    const struct {
        StringView name;
        Guid command;
        ui::VectorImageKey icon;
        bool shared;
    } saves[] = {
        {AssetEditorSaveEntry, AssetEditorSaveCommand, ui::icons::Save, false},
        {AssetEditorSaveAllEntry, MainFrameSaveAllCommand, {}, true},
        {AssetEditorChooseFilesToSaveEntry, MainFrameChooseFilesToSaveCommand, {}, true},
    };
    for (const auto& save : saves) {
        if (!added) {
            return added;
        }

        MenuEntryDesc entry = AssetEditorCommandEntry(save.name, save.command, save.icon);
        if (save.shared) {
            // 주 창 명령을 받지 못한 창에는 항목이 없다.
            entry.isShown = Delegate<bool(const MenuFillContext&)>::CreateLambda(
                [command = save.command](const MenuFillContext& context) noexcept {
                    return context.FindCommands(command) != nullptr;
                });
        }

        added = menus_.AddEntry(menuOwner_, AssetEditorFileMenuName, AssetEditorFileSection,
                                Move(entry));
    }

    // 글이 기록과 에셋을 따르는 묶음은 열 때마다 채운다.
    const ShellAssetEditors* self = this;
    if (added) {
        added = menus_.AddDynamicSection(
            menuOwner_, AssetEditorEditMenuName,
            {.name = AssetEditorEditHistorySection,
             .heading = AssetEditorHistoryHeadingText,
             .insert = {.position = MenuInsertPosition::First}},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                     return self->FillHistory(menu, context);
                 })});
    }

    // 설정 화면 모듈이 항목을 더한다(주 창 Edit와 같다).
    if (added) {
        added = menus_.AddSection(menuOwner_, AssetEditorEditMenuName,
                                  {.name = ShellEditConfigurationSection,
                                   .heading = AssetEditorConfigurationHeadingText,
                                   .insert = {.position = MenuInsertPosition::Last}});
    }

    if (added) {
        added = menus_.AddDynamicSection(
            menuOwner_, AssetEditorAssetMenuName,
            {.name = AssetEditorAssetSection, .heading = AssetEditorActionsHeadingText},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                     return self->FillAssetActions(menu, context);
                 })});
    }

    return added;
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

Result<void> ShellAssetEditors::RememberTabs(Entry& entry) noexcept {
    const ui::DockManager& docks = *entry.content.docks;
    for (usize index = 0; index < docks.RegisteredCount(); ++index) {
        auto info = docks.TabInfo(index);
        if (!info) {
            return Result<void>::Failure(info.Error());
        }

        bool known = false;
        for (const String& tab : entry.tabs) {
            known = known || tab.View() == info.Value().id;
        }

        if (known) {
            continue;
        }

        String id(allocator_);
        auto added = id.TryAssign(info.Value().id);
        if (added) {
            added = entry.tabs.TryPushBack(Move(id));
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ShellAssetEditors::FillTabs(ui::MenuBuilder& menu,
                                         const MenuFillContext& context) noexcept {
    // 독 영역이 있고 내용을 놓지 않은 창만 탭 묶음이 있다(기본 공장 창·닫히는 창은 비어 사라진다 —
    // 놓은 내용의 탭 생성기를 부르지 않는다, AssetEditorContent 계약).
    const AssetEditorMenuContext* editor = context.Find<AssetEditorMenuContext>();
    Entry* entry = editor != nullptr ? FindEntry(editor->asset) : nullptr;
    if (entry == nullptr || !entry->content.docks) {
        return Result<void>::Success();
    }

    if (auto remembered = RememberTabs(*entry); !remembered) {
        return remembered;
    }

    // 항목을 먼저 모은다(중간에 실패하면 이 묶음에 아무것도 더하지 않는다).
    struct TabItem {
        Text label;
        Delegate<void()> execute;
        Delegate<bool()> isChecked;
        ui::VectorImageKey icon;
    };

    Array<TabItem> items(allocator_);
    ShellAssetEditors* self = this;
    const AssetId asset = entry->id;
    for (const String& tab : entry->tabs) {
        // 창 밖에 띄운 탭은 그 창의 영역에 등록돼 있다.
        const ui::DockManager* area = TabArea(*entry, tab.View());
        const Optional<ui::DockTabInfo> info =
            area != nullptr ? area->FindTabInfo(tab.View()) : Optional<ui::DockTabInfo>();
        if (!info.HasValue() || !info.Value().listed) {
            continue;
        }

        // 누를 때 창과 탭 id로 다시 찾는다(메뉴가 열린 동안 창이 닫히거나 등록이 바뀌어도 된다 —
        // UE PopulateTabSpawnerMenu Invoke: 닫힌 탭은 닫힌 자리에 되살리고 열린 탭은 앞으로).
        String captured(allocator_);
        if (auto copied = captured.TryAssign(info.Value().id); !copied) {
            return copied;
        }

        auto execute = Delegate<void()>::TryCreateLambda(
            allocator_, [self, asset, tab = Move(captured)]() noexcept {
                self->OpenEditorTab(asset, tab.View());
            });
        if (!execute) {
            return Result<void>::Failure(execute.Error());
        }

        String shown(allocator_);
        if (auto copied = shown.TryAssign(info.Value().id); !copied) {
            return copied;
        }

        auto isChecked = Delegate<bool()>::TryCreateLambda(
            allocator_, [self, asset, tab = Move(shown)]() noexcept {
                return self->IsEditorTabOpen(asset, tab.View());
            });
        if (!isChecked) {
            return Result<void>::Failure(isChecked.Error());
        }

        TabItem item{.label = info.Value().displayName != nullptr
                                  ? info.Value().displayName->Clone()
                                  : Text::FromValue(info.Value().id),
                     .execute = Move(execute.Value()),
                     .isChecked = Move(isChecked.Value()),
                     .icon = info.Value().icon};
        if (auto pushed = items.TryPushBack(Move(item)); !pushed) {
            return pushed;
        }
    }

    if (items.IsEmpty()) {
        return Result<void>::Success();
    }

    if (editor->displayName != nullptr) {
        menu.BeginSection(*editor->displayName);
    }

    for (TabItem& item : items) {
        menu.AddEntry(item.label, {.execute = Move(item.execute),
                                   .isChecked = Move(item.isChecked),
                                   .check = ui::MenuCheckKind::Mark,
                                   .icon = item.icon});
    }

    return Result<void>::Success();
}

const ui::DockManager* ShellAssetEditors::TabArea(const Entry& entry,
                                                  StringView tab) const noexcept {
    return services_.docks != nullptr && entry.window != nullptr
               ? services_.docks->FindTabArea(*entry.window, tab)
               : entry.content.docks.Get();
}

bool ShellAssetEditors::IsEditorTabOpen(AssetId asset, StringView tab) const noexcept {
    const Entry* entry = FindEntry(asset);
    const ui::DockManager* area =
        entry != nullptr && entry->content.docks ? TabArea(*entry, tab) : nullptr;
    const Optional<ui::DockTabInfo> info =
        area != nullptr ? area->FindTabInfo(tab) : Optional<ui::DockTabInfo>();
    return info.HasValue() && info.Value().open;
}

void ShellAssetEditors::OpenEditorTab(AssetId asset, StringView tab) noexcept {
    // 창이 닫히는 중이거나 내용을 놓았으면 아무것도 하지 않는다(놓은 내용의 탭 생성기를 부르지
    // 않는다).
    const Entry* entry = FindEntry(asset);
    if (entry == nullptr || !entry->content.docks) {
        return;
    }

    if (auto opened = entry->content.docks->InvokeTab(tab); !opened) {
        Log::Warning(LogEditorFramework,
                     "The asset editor tab '{Tab}' could not be opened ({Error})", tab,
                     ErrorCodeName(opened.Error()));
    }
}

LayoutFile* ShellAssetEditors::LayoutOf(Entry& entry) noexcept {
    // 배치 파일이 꺼졌거나 독 영역이 없거나(기본 공장) 등록 편집기가 아니면 없다.
    if (layoutDirectory_.IsEmpty() || !entry.content.docks || entry.editorType == TypeId{}) {
        return nullptr;
    }

    EditorMenus* menus = nullptr;
    for (UniquePtr<EditorMenus>& candidate : editorMenus_) {
        if (candidate->name.View() == entry.editorName.View()) {
            menus = candidate.Get();
            break;
        }
    }

    if (menus == nullptr) {
        return nullptr;
    }

    const StringView variant = entry.content.layoutVariant;
    for (UniquePtr<EditorLayout>& layout : menus->layouts) {
        if (layout->variant.View() == variant) {
            return layout->file.Get();
        }
    }

    // 판은 등록에서 읽는다 — 등록이 이미 빠졌으면 판을 모르므로 파일을 만들지 않는다(판 0으로 쓰지
    // 않는다).
    if (extensions_.AssetEditorName(entry.editorType) != entry.editorName.View()) {
        Log::Warning(LogEditorFramework,
                     "The asset editor '{Editor}' is no longer registered; its layout is not saved",
                     entry.editorName.View());
        return nullptr;
    }

    const uint32 version = extensions_.AssetEditorLayoutVersion(entry.editorType);
    auto layout = UniquePtr<EditorLayout>::TryMake(allocator_, allocator_);
    Result<void> ready =
        layout ? layout.Value()->variant.TryAssign(variant) : Result<void>::Failure(layout.Error());
    const StringView parts[] = {AssetEditorLayoutPrefix, entry.editorName.View(),
                                variant.IsEmpty() ? StringView() : AssetEditorLayoutVariantMark,
                                variant};
    for (usize at = 0; ready && at < 4; ++at) {
        ready = layout.Value()->fileName.TryAppend(parts[at]);
    }

    if (ready) {
        auto file = UniquePtr<LayoutFile>::TryMake(allocator_, allocator_, layoutDirectory_.View(),
                                                   layout.Value()->fileName.View(), version);
        if (file) {
            layout.Value()->file = Move(file.Value());
        } else {
            ready = Result<void>::Failure(file.Error());
        }
    }

    if (ready) {
        ready = menus->layouts.TryPushBack(Move(layout.Value()));
    }

    if (!ready) {
        Log::Warning(LogEditorFramework,
                     "The asset editor '{Editor}' layout file could not be made ({Error})",
                     entry.editorName.View(), ErrorCodeName(ready.Error()));
        return nullptr;
    }

    return menus->layouts[menus->layouts.Size() - 1]->file.Get();
}

void ShellAssetEditors::RestoreLayout(Entry& entry) noexcept {
    LayoutFile* layout = LayoutOf(entry);
    if (layout == nullptr) {
        return;
    }

    // 상태(Missing·VersionChanged·Rejected·Unreadable)는 LayoutFile이 로그를 남긴다 — 그때는 공장
    // 기본 배치가 남는다.
    if (auto restored = layout->Restore(*entry.content.docks); !restored) {
        Log::Warning(LogEditorFramework,
                     "The asset editor '{Editor}' layout could not be restored ({Error}); this "
                     "window does not save its layout",
                     entry.editorName.View(), ErrorCodeName(restored.Error()));
        // 복원을 판정하지 못한 창은 저장하지 않는다(공장 기본 배치로 사용자 파일을 덮지 않게).
        entry.layoutSaved = true;
    }
}

void ShellAssetEditors::SaveLayout(Entry& entry) noexcept {
    if (entry.layoutSaved) {
        return;
    }

    entry.layoutSaved = true;
    LayoutFile* layout = LayoutOf(entry);
    // 읽지 못한 파일은 덮어쓰지 않는다(LayoutFile이 처음 한 번 Error를 남긴다).
    if (layout == nullptr || layout->IsSaveBlocked()) {
        return;
    }

    if (auto saved = layout->Save(*entry.content.docks); !saved) {
        Log::Warning(LogEditorFramework,
                     "The asset editor '{Editor}' layout could not be saved ({Error})",
                     entry.editorName.View(), ErrorCodeName(saved.Error()));
    }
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
