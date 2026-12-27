#include "LevelScriptMenu.h"

#include "LevelScriptOpener.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace level_script_menu_file {

namespace {

// UE "Level Blueprints"·"Open Level Blueprint"·"Edit the Level Blueprint for the current level"다
// (LevelEditorToolBar.cpp, LevelEditorActions.cpp).
constexpr TextLiteral LevelScriptsHeading = Loc("LevelEditor.Sparks.LevelScripts", "Level Scripts");
constexpr TextLiteral OpenLevelScriptText =
    Loc("LevelEditor.Sparks.OpenLevelScript", "Open Level Script");
constexpr TextLiteral OpenLevelScriptToolTip =
    Loc("LevelEditor.Sparks.OpenLevelScriptToolTip", "Edit the level script for the current level");
constexpr ui::VectorImageKey LevelScriptIcon =
    ui::VectorImageKey::FromPath("ClassIcons/LevelScript");

} // namespace

} // namespace level_script_menu_file

using namespace level_script_menu_file;

LevelScriptMenu::LevelScriptMenu(Allocator& allocator, LevelScriptOpener& opener) noexcept
    : allocator_(allocator), opener_(opener) {
}

Result<void> LevelScriptMenu::Register(MenuRegistry& registry,
                                       const MenuOwnerToken& owner) noexcept {
    return registry.AddDynamicSection(
        owner, LevelEditorSparksMenuName,
        {.name = LevelEditorLevelScriptSection,
         .heading = Text(LevelScriptsHeading),
         .insert = {.position = MenuInsertPosition::Before,
                    .target = LevelEditorProjectSettingsSection}},
        {.menu = MenuDynamicFill::CreateRaw(this, &LevelScriptMenu::Fill)});
}

Result<void> LevelScriptMenu::Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
    const LevelEditorMenuContext* found = fill.Find<LevelEditorMenuContext>();
    const LevelEditorMenuContext context = found != nullptr ? *found : LevelEditorMenuContext{};
    LevelScriptOpener* opener = &opener_;
    auto open = Delegate<void()>::TryCreateLambda(allocator_, [opener, context]() noexcept {
        if (context.window != nullptr) {
            opener->Open(context, *context.window);
        }
    });
    if (!open) {
        return Result<void>::Failure(open.Error());
    }

    auto enabled = Delegate<bool()>::TryCreateLambda(allocator_, [context]() noexcept {
        return context.window != nullptr && LevelScriptOpener::CanOpen(context);
    });
    if (!enabled) {
        return Result<void>::Failure(enabled.Error());
    }

    menu.AddEntry(Text(OpenLevelScriptText), {.execute = Move(open.Value()),
                                              .canExecute = Move(enabled.Value()),
                                              .icon = LevelScriptIcon,
                                              .toolTip = Text(OpenLevelScriptToolTip)});
    return Result<void>::Success();
}

} // namespace rocks::editor
