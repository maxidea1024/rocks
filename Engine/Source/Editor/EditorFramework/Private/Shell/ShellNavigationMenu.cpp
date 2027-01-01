#include "ShellNavigationMenu.h"

#include "ShellNavigationBuild.h"
#include "ShellNavigationPreferences.h"

#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace ShellNavigationMenu_cpp {

namespace {

constexpr TextLiteral SectionText = Loc("Shell.Menu.Build.Navigation", "Navigation");
constexpr TextLiteral BuildText = Loc("Shell.Menu.Build.BuildPaths", "Build Paths");
constexpr TextLiteral BuildTip =
    Loc("Shell.Menu.Build.BuildPathsTip", "Builds the navmesh of the open level.");
constexpr TextLiteral CancelText =
    Loc("Shell.Menu.Build.CancelNavigation", "Cancel Navigation Build");
constexpr TextLiteral CancelTip =
    Loc("Shell.Menu.Build.CancelNavigationTip", "Stops the navigation build that is running.");
constexpr TextLiteral UpdateText =
    Loc("Shell.Menu.Build.UpdateNavigation", "Update Navigation Automatically");
constexpr TextLiteral UpdateTip =
    Loc("Shell.Menu.Build.UpdateNavigationTip",
        "Rebuilds the navmesh where the level changes. If this is off, use Build Paths to update "
        "it.");
constexpr TextLiteral NoLevelTip =
    Loc("Shell.Menu.Build.NavigationNoLevelTip", "Open a level to build its navmesh.");
constexpr TextLiteral ReadOnlyTip =
    Loc("Shell.Menu.Build.NavigationReadOnlyTip",
        "The open level is read-only, so its navmesh cannot be saved.");
constexpr TextLiteral BuildingTip =
    Loc("Shell.Menu.Build.NavigationBuildingTip", "Navigation is already being built.");
constexpr TextLiteral TryoutTip =
    Loc("Shell.Menu.Build.NavigationTryoutTip", "Stop the Tryout to build navigation.");
constexpr TextLiteral DisabledTip =
    Loc("Shell.Menu.Build.NavigationDisabledTip", "Navigation is turned off for the open level.");

} // namespace

} // namespace ShellNavigationMenu_cpp

ShellNavigationMenu::ShellNavigationMenu(MenuRegistry& registry, ShellNavigationBuild& build,
                                         ShellNavigationPreferences& preferences) noexcept
    : registry_(registry), build_(build), preferences_(preferences) {
}

Text ShellNavigationMenu::BuildToolTip(NavigationBuildOffReason reason) noexcept {
    using namespace ShellNavigationMenu_cpp;
    switch (reason) {
    case NavigationBuildOffReason::None:
        return Text(BuildTip);
    case NavigationBuildOffReason::NoLevel:
        return Text(NoLevelTip);
    case NavigationBuildOffReason::ReadOnlyLevel:
        return Text(ReadOnlyTip);
    case NavigationBuildOffReason::Building:
        return Text(BuildingTip);
    case NavigationBuildOffReason::Tryout:
        return Text(TryoutTip);
    case NavigationBuildOffReason::Disabled:
        return Text(DisabledTip);
    }

    return Text(BuildTip);
}

Result<void> ShellNavigationMenu::Register() noexcept {
    if (owner_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = registry_.CreateOwner("EditorFramework.Navigation");
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    owner_ = Move(owner.Value());
    Result<void> added = AddEntries();
    if (!added) {
        owner_.Reset();
    }

    return added;
}

Result<void> ShellNavigationMenu::AddEntries() noexcept {
    using namespace ShellNavigationMenu_cpp;
    if (auto added =
            registry_.AddSection(owner_, ShellBuildMenuName,
                                 {.name = ShellBuildNavigationSection, .heading = SectionText});
        !added) {
        return added;
    }

    ShellNavigationBuild* build = &build_;
    if (auto added = registry_.AddEntry(
            owner_, ShellBuildMenuName, ShellBuildNavigationSection,
            {.kind = MenuEntryKind::Action,
             .name = ShellBuildPathsEntry,
             .label = BuildText,
             .action = {.execute =
                            Delegate<void()>::CreateLambda([build]() noexcept { build->Build(); }),
                        .canExecute = Delegate<bool()>::CreateLambda([build]() noexcept {
                            return build->OffReason() == NavigationBuildOffReason::None;
                        }),
                        .toolTip = Text(BuildTip),
                        .describe = Delegate<Text()>::CreateLambda(
                            [build]() noexcept { return BuildToolTip(build->OffReason()); })}});
        !added) {
        return added;
    }

    if (auto added =
            registry_.AddEntry(owner_, ShellBuildMenuName, ShellBuildNavigationSection,
                               {.kind = MenuEntryKind::Action,
                                .name = ShellCancelNavigationEntry,
                                .label = CancelText,
                                .action = {.execute = Delegate<void()>::CreateLambda(
                                               [build]() noexcept { build->Cancel(); }),
                                           .canExecute = Delegate<bool()>::CreateLambda(
                                               [build]() noexcept { return build->IsBuilding(); }),
                                           .toolTip = Text(CancelTip)}});
        !added) {
        return added;
    }

    ShellNavigationPreferences* preferences = &preferences_;
    return registry_.AddEntry(
        owner_, ShellBuildMenuName, ShellBuildNavigationSection,
        {.kind = MenuEntryKind::Action,
         .name = ShellUpdateNavigationEntry,
         .label = UpdateText,
         .action = {.execute = Delegate<void()>::CreateLambda([preferences]() noexcept {
                        preferences->SetUpdatesAutomatically(!preferences->UpdatesAutomatically());
                    }),
                    .isChecked = Delegate<bool()>::CreateLambda(
                        [preferences]() noexcept { return preferences->UpdatesAutomatically(); }),
                    .check = ui::MenuCheckKind::Check,
                    .toolTip = Text(UpdateTip)}});
}

} // namespace rocks::editor
