#include "ShellLightingMenu.h"

#include "ShellLightBake.h"
#include "ShellLightingPreferences.h"

#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace ShellLightingMenu_cpp {

namespace {

constexpr TextLiteral SectionText = Loc("Shell.Menu.Build.Lighting", "Lighting");
constexpr TextLiteral BuildText = Loc("Shell.Menu.Build.BuildLighting", "Build Lighting");
constexpr TextLiteral QualityText = Loc("Shell.Menu.Build.Quality", "Lighting Quality");
constexpr TextLiteral CancelText = Loc("Shell.Menu.Build.CancelLighting", "Cancel Lighting Build");
constexpr TextLiteral BuildTip =
    Loc("Shell.Menu.Build.BuildLightingTip", "Builds the static lighting of the open level.");
constexpr TextLiteral QualitySectionText = Loc("Shell.Menu.Build.QualityLevel", "Quality Level");
constexpr TextLiteral QualityTip =
    Loc("Shell.Menu.Build.QualityTip", "The quality that Build Lighting uses.");
constexpr TextLiteral PreviewText =
    Loc("Shell.Menu.Build.PreviewLighting", "Preview While Building");
constexpr TextLiteral PreviewTip =
    Loc("Shell.Menu.Build.PreviewLightingTip",
        "Shows the lighting in the level viewport while it is being built. If this is off when a "
        "build starts, that build has no preview.");
constexpr TextLiteral FollowText = Loc("Shell.Menu.Build.FollowEdits", "Update While Editing");
constexpr TextLiteral FollowTip =
    Loc("Shell.Menu.Build.FollowEditsTip",
        "Starts the build over with the new scene when you edit the level during the build. Turn "
        "it off to finish a long build with the scene it started with.");
constexpr TextLiteral BarsText = Loc("Shell.Menu.Build.ProgressBars", "Show Progress Bars");
constexpr TextLiteral BarsTip =
    Loc("Shell.Menu.Build.ProgressBarsTip",
        "Draws a green bar on each lightmap of the preview that shows how much of it is done.");
constexpr TextLiteral CancelTip =
    Loc("Shell.Menu.Build.CancelLightingTip", "Stops the lighting build that is running.");
constexpr TextLiteral NoLevelTip =
    Loc("Shell.Menu.Build.NoLevelTip", "Open a level to build its lighting.");
constexpr TextLiteral ReadOnlyTip =
    Loc("Shell.Menu.Build.ReadOnlyTip",
        "The open level is read-only, so its lighting cannot be saved.");
constexpr TextLiteral BuildingTip =
    Loc("Shell.Menu.Build.BuildingTip", "Lighting is already being built.");
constexpr TextLiteral TryoutTip =
    Loc("Shell.Menu.Build.TryoutTip", "Stop the Tryout to build lighting.");

struct QualityEntry {
    LightBakeQuality quality;
    StringView name;
    TextLiteral label;
    TextLiteral toolTip;
};

// UE와 같은 차례다.
constexpr QualityEntry Qualities[] = {
    {LightBakeQuality::Production, "Production", Loc("Shell.Menu.Build.Production", "Production"),
     Loc("Shell.Menu.Build.ProductionTip", "Slowest. Use it for the final lighting.")},
    {LightBakeQuality::High, "High", Loc("Shell.Menu.Build.High", "High"),
     Loc("Shell.Menu.Build.HighTip", "Close to the final result.")},
    {LightBakeQuality::Medium, "Medium", Loc("Shell.Menu.Build.Medium", "Medium"),
     Loc("Shell.Menu.Build.MediumTip", "Less noise than Preview.")},
    {LightBakeQuality::Preview, "Preview", Loc("Shell.Menu.Build.Preview", "Preview"),
     Loc("Shell.Menu.Build.PreviewTip", "Fastest. Use it while you work on the level.")},
};

} // namespace

} // namespace ShellLightingMenu_cpp

ShellLightingMenu::ShellLightingMenu(MenuRegistry& registry, ShellLightBake& bake,
                                     ShellLightingPreferences& preferences) noexcept
    : registry_(registry), bake_(bake), preferences_(preferences) {
}

Text ShellLightingMenu::BuildToolTip(LightBakeOffReason reason) noexcept {
    using namespace ShellLightingMenu_cpp;
    switch (reason) {
    case LightBakeOffReason::None:
        return Text(BuildTip);
    case LightBakeOffReason::NoLevel:
        return Text(NoLevelTip);
    case LightBakeOffReason::ReadOnlyLevel:
        return Text(ReadOnlyTip);
    case LightBakeOffReason::Building:
        return Text(BuildingTip);
    case LightBakeOffReason::Tryout:
        return Text(TryoutTip);
    }

    return Text(BuildTip);
}

Result<void> ShellLightingMenu::Register() noexcept {
    if (owner_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = registry_.CreateOwner("EditorFramework.Lighting");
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

Result<void> ShellLightingMenu::AddEntries() noexcept {
    using namespace ShellLightingMenu_cpp;
    ShellLightBake* bake = &bake_;
    if (auto added =
            registry_.AddSection(owner_, ShellBuildMenuName,
                                 {.name = ShellBuildLightingSection, .heading = SectionText});
        !added) {
        return added;
    }

    auto added = registry_.AddEntry(
        owner_, ShellBuildMenuName, ShellBuildLightingSection,
        {.kind = MenuEntryKind::Action,
         .name = ShellBuildLightingEntry,
         .label = BuildText,
         .action = {.execute = Delegate<void()>::CreateLambda([bake]() noexcept { bake->Build(); }),
                    .canExecute = Delegate<bool()>::CreateLambda([bake]() noexcept {
                        return bake->OffReason() == LightBakeOffReason::None;
                    }),
                    .toolTip = Text(BuildTip),
                    .describe = Delegate<Text()>::CreateLambda(
                        [bake]() noexcept { return BuildToolTip(bake->OffReason()); })}});
    if (added) {
        added = AddQualities();
    }

    if (added) {
        added = AddPreviewChecks();
    }

    if (added) {
        added =
            registry_.AddEntry(owner_, ShellBuildMenuName, ShellBuildLightingSection,
                               {.kind = MenuEntryKind::Action,
                                .name = ShellCancelLightingEntry,
                                .label = CancelText,
                                .action = {.execute = Delegate<void()>::CreateLambda(
                                               [bake]() noexcept { bake->Cancel(); }),
                                           .canExecute = Delegate<bool()>::CreateLambda(
                                               [bake]() noexcept { return bake->IsBuilding(); }),
                                           .toolTip = Text(CancelTip)}});
    }

    return added;
}

Result<void> ShellLightingMenu::AddQualities() noexcept {
    using namespace ShellLightingMenu_cpp;
    if (auto made = registry_.RegisterMenu(owner_, ShellLightingQualityMenuName); !made) {
        return made;
    }

    if (auto added = registry_.AddEntry(owner_, ShellBuildMenuName, ShellBuildLightingSection,
                                        {.kind = MenuEntryKind::SubMenu,
                                         .name = ShellLightingQualityEntry,
                                         .label = QualityText,
                                         .action = {.toolTip = Text(QualityTip)},
                                         .subMenu = ShellLightingQualityMenuName});
        !added) {
        return added;
    }

    if (auto added = registry_.AddSection(
            owner_, ShellLightingQualityMenuName,
            {.name = ShellLightingQualitySection, .heading = QualitySectionText});
        !added) {
        return added;
    }

    ShellLightingPreferences* preferences = &preferences_;
    for (const QualityEntry& entry : Qualities) {
        const LightBakeQuality quality = entry.quality;
        auto added = registry_.AddEntry(
            owner_, ShellLightingQualityMenuName, ShellLightingQualitySection,
            {.kind = MenuEntryKind::Action,
             .name = entry.name,
             .label = entry.label,
             .action = {
                 .execute = Delegate<void()>::CreateLambda(
                     [preferences, quality]() noexcept { preferences->SetQuality(quality); }),
                 .isChecked = Delegate<bool()>::CreateLambda([preferences, quality]() noexcept {
                     return preferences->Quality() == quality;
                 }),
                 .check = ui::MenuCheckKind::Radio,
                 .toolTip = Text(entry.toolTip)}});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ShellLightingMenu::AddPreviewChecks() noexcept {
    using namespace ShellLightingMenu_cpp;
    ShellLightingPreferences* preferences = &preferences_;
    if (auto added = registry_.AddEntry(
            owner_, ShellBuildMenuName, ShellBuildLightingSection,
            {.kind = MenuEntryKind::Action,
             .name = ShellPreviewLightingEntry,
             .label = PreviewText,
             .action = {.execute = Delegate<void()>::CreateLambda([preferences]() noexcept {
                            preferences->SetShowsPreview(!preferences->ShowsPreview());
                        }),
                        .isChecked = Delegate<bool()>::CreateLambda(
                            [preferences]() noexcept { return preferences->ShowsPreview(); }),
                        .check = ui::MenuCheckKind::Check,
                        .toolTip = Text(PreviewTip)}});
        !added) {
        return added;
    }

    // 아래 둘은 미리보기가 있어야 뜻이 있다.
    if (auto added = registry_.AddEntry(
            owner_, ShellBuildMenuName, ShellBuildLightingSection,
            {.kind = MenuEntryKind::Action,
             .name = ShellFollowEditsEntry,
             .label = FollowText,
             .action = {.execute = Delegate<void()>::CreateLambda([preferences]() noexcept {
                            preferences->SetFollowsEdits(!preferences->FollowsEdits());
                        }),
                        .canExecute = Delegate<bool()>::CreateLambda(
                            [preferences]() noexcept { return preferences->ShowsPreview(); }),
                        .isChecked = Delegate<bool()>::CreateLambda(
                            [preferences]() noexcept { return preferences->FollowsEdits(); }),
                        .check = ui::MenuCheckKind::Check,
                        .toolTip = Text(FollowTip)}});
        !added) {
        return added;
    }

    return registry_.AddEntry(
        owner_, ShellBuildMenuName, ShellBuildLightingSection,
        {.kind = MenuEntryKind::Action,
         .name = ShellLightingBarsEntry,
         .label = BarsText,
         .action = {.execute = Delegate<void()>::CreateLambda([preferences]() noexcept {
                        preferences->SetShowsProgressBars(!preferences->ShowsProgressBars());
                    }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [preferences]() noexcept { return preferences->ShowsPreview(); }),
                    .isChecked = Delegate<bool()>::CreateLambda(
                        [preferences]() noexcept { return preferences->ShowsProgressBars(); }),
                    .check = ui::MenuCheckKind::Check,
                    .toolTip = Text(BarsTip)}});
}

} // namespace rocks::editor
