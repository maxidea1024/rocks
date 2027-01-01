#include "AssistantAskMenus.h"

#include "AssistantStyle.h"
#include "EditorAgentLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetKindMenuNames.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Logs/OutputLog.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr StringView AskSection = "Assistant";
constexpr TextLiteral AskLabel = Loc("EditorAgent.Menu.Ask", "Ask Assistant");

ui::MenuAction AskAction(Delegate<void()>&& execute, Text&& toolTip) noexcept {
    return {.execute = Move(execute), .icon = assistant_icons::Assistant, .toolTip = Move(toolTip)};
}

} // namespace

Result<void> AssistantAskMenus::Register(MenuRegistry& menus, StringView owner, Handlers&& handlers,
                                         ModuleLease&& lease) noexcept {
    auto made = menus.CreateOwner(owner, Move(lease));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    owner_ = Move(made.Value());
    handlers_ = Move(handlers);
    Result<void> added = AddOutliner(menus);
    if (added) {
        added = AddAssets(menus);
    }

    if (added) {
        added = AddLog(menus);
    }

    return added;
}

void AssistantAskMenus::Reset() noexcept {
    owner_.Reset();
    handlers_ = {};
}

Result<void> AssistantAskMenus::AddOutliner(MenuRegistry& menus) noexcept {
    Result<void> added =
        menus.AddSection(owner_, OutlinerContextMenuName,
                         {.name = AskSection, .insert = {.position = MenuInsertPosition::Last}});
    if (!added) {
        return added;
    }

    return menus.AddEntry(
        owner_, OutlinerContextMenuName, AskSection,
        {.kind = MenuEntryKind::Action,
         .name = AskSection,
         .label = AskLabel,
         .action = AskAction(Delegate<void()>::CreateLambda(
                                 [this]() noexcept { handlers_.askSelection.ExecuteIfBound(); }),
                             Loc("EditorAgent.Menu.AskSelectionTip",
                                 "Ask the AI agent about the selected objects"))});
}

Result<void> AssistantAskMenus::AddAssets(MenuRegistry& menus) noexcept {
    return menus.AddDynamicSection(
        owner_, AssetContextMenuBase,
        {.name = AskSection, .insert = {.position = MenuInsertPosition::Last}},
        {.menu = MenuDynamicFill::CreateLambda(
             [this](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                 // 폴더에는 붙일 것이 없다.
                 const auto* const selected = context.Find<AssetContextMenuContext>();
                 if (selected == nullptr || selected->assets.IsEmpty()) {
                     return Result<void>::Success();
                 }

                 // 고른 것은 브라우저가 다음 메뉴를 열기 전까지만 있으므로 복사한다.
                 auto assets = SharedPtr<Array<AssetId>>::TryMake(allocator_, allocator_);
                 if (!assets) {
                     return Result<void>::Failure(assets.Error());
                 }

                 if (auto copied = assets.Value()->TryAppend(selected->assets); !copied) {
                     return copied;
                 }

                 menu.AddEntry(AskLabel,
                               AskAction(Delegate<void()>::CreateLambda(
                                             [this, assets = assets.Value()]() noexcept {
                                                 handlers_.askAssets.ExecuteIfBound(assets->View());
                                             }),
                                         Loc("EditorAgent.Menu.AskAssetsTip",
                                             "Ask the AI agent about the selected assets")));
                 return Result<void>::Success();
             })});
}

Result<void> AssistantAskMenus::AddLog(MenuRegistry& menus) noexcept {
    return menus.AddDynamicSection(
        owner_, ShellOutputLogContextMenuName, {.name = AskSection},
        {.menu = MenuDynamicFill::CreateLambda([this](ui::MenuBuilder& menu,
                                                      const MenuFillContext& context) noexcept {
             // 메뉴가 열려 있는 동안 산다.
             ui::OutputLog* const log = context.Find<ui::OutputLog>();
             if (log == nullptr) {
                 return Result<void>::Failure(ErrorCode::NotFound);
             }

             ui::MenuAction action = AskAction(
                 Delegate<void()>::CreateLambda([this, log]() noexcept {
                     String lines(allocator_);
                     if (auto read = log->SelectedText(lines); !read) {
                         Log::Warning(LogEditorAgent,
                                      "The selected log lines could not be read ({Error})",
                                      ErrorCodeName(read.Error()));
                         return;
                     }

                     handlers_.askLog.ExecuteIfBound(lines.View());
                 }),
                 Loc("EditorAgent.Menu.AskLogTip",
                     "Ask the AI agent about the selected log lines"));
             action.canExecute =
                 Delegate<bool()>::CreateLambda([log]() noexcept { return log->HasSelection(); });
             menu.AddEntry(AskLabel, Move(action));
             return Result<void>::Success();
         })});
}

} // namespace rocks::editor
