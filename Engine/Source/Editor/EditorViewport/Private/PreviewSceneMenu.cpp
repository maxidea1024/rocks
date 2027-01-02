#include "PreviewSceneMenu.h"

#include <Core/Move.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

// 글은 UE와 같다(UnrealEdViewportToolbar CreateAssetViewerProfileSubmenu,
// AdvancedPreviewSceneMenus).
constexpr TextLiteral PreviewSceneMenuLabel =
    Loc("EditorViewport.PreviewScene.MenuLabel", "Preview Scene");
constexpr TextLiteral PreviewSceneMenuToolTip =
    Loc("EditorViewport.PreviewScene.ToolTip", "Preview Scene: {Profile}");
constexpr TextLiteral PreviewSceneMenuEmptyToolTip =
    Loc("EditorViewport.PreviewScene.EmptyToolTip",
        "Select the Preview Scene Profile for this viewport.");
constexpr TextLiteral PreviewSceneProfilesHeading =
    Loc("EditorViewport.PreviewScene.ProfilesHeading", "Preview Scene Profiles");
constexpr TextLiteral PreviewSceneOptionsHeading =
    Loc("EditorViewport.PreviewScene.OptionsHeading", "Preview Scene Options");
constexpr TextLiteral PreviewSceneProfileToolTip =
    Loc("EditorViewport.PreviewScene.ProfileToolTip", "Set this profile as active");
constexpr TextLiteral PreviewSceneProfileKeysToolTip =
    Loc("EditorViewport.PreviewScene.ProfileKeysToolTip",
        "Set this profile as active\nUse {Previous} to navigate to the previous profile\nUse "
        "{Next} to navigate to the next profile");
constexpr TextLiteral PreviewSceneBackgroundLabel =
    Loc("EditorViewport.PreviewScene.Background", "Background");
constexpr TextLiteral PreviewSceneFloorLabel = Loc("EditorViewport.PreviewScene.Floor", "Floor");
constexpr TextLiteral PreviewScenePostProcessingLabel =
    Loc("EditorViewport.PreviewScene.PostProcessing", "Post Processing");
constexpr TextLiteral PreviewSceneSettingsLabel =
    Loc("EditorViewport.PreviewScene.Settings", "Preview Scene Settings...");
constexpr TextLiteral PreviewSceneSettingsToolTip =
    Loc("EditorViewport.PreviewScene.SettingsToolTip",
        "Open the tab that edits the lighting and background profiles.");

// id의 단축키 글이다(없으면 빈 글).
Text ShortcutText(const ui::CommandList& commands, Guid id) noexcept {
    const ui::CommandInfo* info = commands.Definitions().Find(id);
    const ui::KeyChord chord =
        info != nullptr ? ui::FirstValidChord(commands.Bindings().Chords(*info)) : ui::KeyChord{};
    auto text = chord.IsValid() ? ui::KeyChordText(chord) : Result<Text>::Success(Text());
    return text ? Move(text.Value()) : Text();
}

// 프로필 줄의 설명이다. 넘기는 키가 둘 다 있으면 함께 알린다.
Text ProfileToolTip(const ui::CommandList* commands) noexcept {
    if (commands != nullptr) {
        Text previous = ShortcutText(*commands, EditorViewportPreviousProfileCommand);
        Text next = ShortcutText(*commands, EditorViewportNextProfileCommand);
        if (!previous.IsEmpty() && !next.IsEmpty()) {
            return Text::Format(Text(PreviewSceneProfileKeysToolTip),
                                {{"Previous", Move(previous)}, {"Next", Move(next)}});
        }
    }

    return Text(PreviewSceneProfileToolTip);
}

void AddPreviewProfiles(ui::MenuBuilder& menu, EditorPreviewViewport& viewport) noexcept {
    const AssetPreviewSettings* settings = viewport.ProfileSettings();
    if (settings == nullptr || settings->profiles.IsEmpty()) {
        return;
    }

    menu.BeginSection(Text(PreviewSceneProfilesHeading));
    EditorPreviewViewport* target = &viewport;
    for (usize index = 0; index < settings->profiles.Size(); ++index) {
        menu.AddEntry(PreviewProfileLabel(settings->profiles[index].name.View(), index),
                      {.execute = Delegate<void()>::CreateLambda(
                           [target, index]() noexcept { target->SelectProfile(index); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [target]() noexcept { return target->CanSelectProfile(); }),
                       .isChecked = Delegate<bool()>::CreateLambda([target, index]() noexcept {
                           const AssetPreviewSettings* now = target->ProfileSettings();
                           return now != nullptr && SelectedPreviewProfileIndex(*now) == index;
                       }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = ProfileToolTip(viewport.Commands())});
    }
}

} // namespace

Result<void> FillPreviewSceneMenu(ui::MenuBuilder& menu, EditorPreviewViewport& viewport) noexcept {
    AddPreviewProfiles(menu, viewport);
    if (const ui::CommandList* commands = viewport.Commands()) {
        menu.BeginSection(Text(PreviewSceneOptionsHeading));
        menu.AddCommand(EditorViewportToggleEnvironmentCommand, *commands, ui::MenuCheckKind::Check,
                        {}, Text(PreviewSceneBackgroundLabel));
        menu.AddCommand(EditorViewportToggleFloorCommand, *commands, ui::MenuCheckKind::Check, {},
                        Text(PreviewSceneFloorLabel));
        menu.AddCommand(EditorViewportTogglePostProcessingCommand, *commands,
                        ui::MenuCheckKind::Check, {}, Text(PreviewScenePostProcessingLabel));
    }

    if (viewport.CanOpenSettings()) {
        EditorPreviewViewport* target = &viewport;
        menu.AddSeparator();
        menu.AddEntry(Text(PreviewSceneSettingsLabel),
                      {.execute = Delegate<void()>::CreateLambda(
                           [target]() noexcept { target->OpenSettings(); }),
                       .icon = panel_icons::PreviewScene,
                       .toolTip = Text(PreviewSceneSettingsToolTip)});
    }

    return Result<void>::Success();
}

void AppendPreviewSceneCombo(ui::ToolBarBuilder& bar, EditorPreviewViewport& viewport) noexcept {
    const AssetPreviewSettings* settings = viewport.ProfileSettings();
    const AssetPreviewProfile* profile = SelectedPreviewProfile(settings);
    Text toolTip =
        profile != nullptr
            ? Text::Format(
                  Text(PreviewSceneMenuToolTip),
                  {{"Profile", PreviewProfileLabel(profile->name.View(),
                                                   SelectedPreviewProfileIndex(*settings))}})
            : Text(PreviewSceneMenuEmptyToolTip);
    EditorPreviewViewport* target = &viewport;
    bar.SetBlockResize({.priority = EditorViewportPreviewScenePriority});
    bar.AddIconComboButton(Text(PreviewSceneMenuLabel), panel_icons::PreviewScene,
                           ui::MenuFill::CreateLambda([target](ui::MenuBuilder& menu) noexcept {
                               return FillPreviewSceneMenu(menu, *target);
                           }),
                           toolTip);
}

} // namespace rocks::editor
