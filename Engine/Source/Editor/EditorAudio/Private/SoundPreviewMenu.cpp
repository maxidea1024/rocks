#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundPreviewMenu.h"

#include "SoundPreviewPlayer.h"

#include <Core/Move.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PlaybackHeadingText = Loc("EditorAudio.Menu.Playback", "Playback");
constexpr TextLiteral PlayText = Loc("EditorAudio.Menu.Play", "Play");
constexpr TextLiteral PlayToolTipText =
    Loc("EditorAudio.Menu.PlayToolTip", "Plays the selected sound.");
constexpr TextLiteral RestartText = Loc("EditorAudio.Menu.Restart", "Restart");
constexpr TextLiteral RestartToolTipText =
    Loc("EditorAudio.Menu.RestartToolTip", "Restarts the selected sound.");
constexpr TextLiteral StopText = Loc("EditorAudio.Menu.Stop", "Stop");
constexpr TextLiteral StopToolTipText =
    Loc("EditorAudio.Menu.StopToolTip", "Stops the selected sound.");
constexpr TextLiteral StopOtherText = Loc("EditorAudio.Menu.StopOther", "Stop ({Name})");
constexpr TextLiteral StopOtherToolTipText =
    Loc("EditorAudio.Menu.StopOtherToolTip", "Stops the currently previewing (other) sound.");

// 들을 수 있는 종류의 문맥 메뉴다(AssetContextMenuPrefix + 형식 이름).
constexpr StringView PreviewableMenus[] = {"AssetBrowser.AssetContextMenu.SoundClip",
                                           "AssetBrowser.AssetContextMenu.SoundGraph",
                                           "AssetBrowser.AssetContextMenu.DialogueLine"};

} // namespace

SoundPreviewMenuState SoundPreviewMenuStateOf(const SoundPreviewPlayer& player,
                                              Span<const AssetId> selected) noexcept {
    SoundPreviewMenuState state;
    state.asset = selected.Size() == 1 ? selected[0] : AssetId{};
    state.playing = player.IsPlaying(state.asset);
    state.other = state.playing ? AssetId{} : player.Playing();
    return state;
}

Result<MenuOwnerToken> RegisterSoundPreviewMenus(MenuRegistry& menus, SoundPreviewPlayer& player,
                                                 ModuleLease lease) noexcept {
    auto owner = menus.CreateOwner("EditorAudio", Move(lease));
    if (!owner) {
        return owner;
    }

    SoundPreviewPlayer* target = &player;
    for (const StringView name : PreviewableMenus) {
        auto added = menus.AddDynamicSection(
            owner.Value(), name,
            {.name = SoundPreviewMenuSection,
             .heading = Text(PlaybackHeadingText),
             .insert = {.position = MenuInsertPosition::Last}},
            {.menu = MenuDynamicFill::CreateLambda(
                 [target](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                     return FillSoundPreviewMenu(*target, menu, context);
                 })});
        if (!added) {
            return Result<MenuOwnerToken>::Failure(added.Error());
        }
    }

    return owner;
}

Result<void> FillSoundPreviewMenu(SoundPreviewPlayer& player, ui::MenuBuilder& menu,
                                  const MenuFillContext& context) noexcept {
    const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 켜짐과 글자는 메뉴를 연 때의 상태다.
    SoundPreviewPlayer* target = &player;
    const SoundPreviewMenuState state = SoundPreviewMenuStateOf(player, selected->assets);
    const AssetId asset = state.asset;
    const bool single = !asset.IsNull();
    const bool playing = state.playing;
    menu.AddEntry(
        playing ? RestartText : PlayText,
        {.execute =
             Delegate<void()>::CreateLambda([target, asset]() noexcept { target->Play(asset); }),
         .canExecute = Delegate<bool()>::CreateLambda([single]() noexcept { return single; }),
         .icon = ui::icons::Play,
         .toolTip = playing ? RestartToolTipText : PlayToolTipText});
    const bool other = !state.other.IsNull();
    const bool canStop = playing || other;
    menu.AddEntry(
        other ? Text::Format(StopOtherText, {{"Name", player.NameOf(state.other)}})
              : Text(StopText),
        {.execute = Delegate<void()>::CreateLambda([target]() noexcept { target->Stop(); }),
         .canExecute = Delegate<bool()>::CreateLambda([canStop]() noexcept { return canStop; }),
         .icon = ui::icons::Stop,
         .toolTip = other ? StopOtherToolTipText : StopToolTipText});
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
