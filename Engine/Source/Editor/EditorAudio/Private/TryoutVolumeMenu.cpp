#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TryoutVolumeMenu.h"

#include "TryoutVolumeControl.h"

#include <Core/Move.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

// Tryout viewport 툴바의 Volume 줄이다(Docs/Design/AudioSystem 3.60c.3절).
namespace rocks::editor {

namespace {

constexpr TextLiteral TryoutSettingsHeading =
    Loc("EditorAudio.TryoutVolume.SettingsHeading", "Settings");
constexpr TextLiteral TryoutVolumeLabel = Loc("EditorAudio.TryoutVolume.Volume", "Volume");

} // namespace

Result<MenuOwnerToken> RegisterTryoutVolumeMenu(MenuRegistry& menus, TryoutAudio& tryout,
                                                Allocator& allocator, ModuleLease lease) noexcept {
    auto owner = menus.CreateOwner("EditorAudio.TryoutVolume", Move(lease));
    if (!owner) {
        return owner;
    }

    TryoutAudio* target = &tryout;
    Allocator* memory = &allocator;
    auto added = menus.AddDynamicSection(
        owner.Value(), ShellTryoutViewportSettingsMenuName,
        {.name = ShellTryoutViewportSettingsSection,
         .heading = Text(TryoutSettingsHeading),
         .insert = {.position = MenuInsertPosition::First}},
        {.menu = MenuDynamicFill::CreateLambda(
             [target, memory](ui::MenuBuilder& menu, const MenuFillContext&) noexcept {
                 auto control = SharedPtr<TryoutVolumeControl>::TryMake(*memory, *memory, *target);
                 if (!control) {
                     return Result<void>::Failure(control.Error());
                 }

                 if (auto ready = control.Value()->Initialize(); !ready) {
                     return ready;
                 }

                 menu.AddWidget(Text(TryoutVolumeLabel), control.Value());
                 return Result<void>::Success();
             })});
    if (!added) {
        return Result<MenuOwnerToken>::Failure(added.Error());
    }

    return owner;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
