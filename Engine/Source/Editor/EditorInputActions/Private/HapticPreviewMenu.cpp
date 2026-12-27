#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "HapticPreviewMenu.h"

#include "HapticPreview.h"

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>

namespace rocks::editor {

namespace {

constexpr StringView EffectMenuName = "AssetBrowser.AssetContextMenu.HapticEffectAsset";
constexpr StringView EffectToolBarName = "AssetEditor.HapticEffectEditor.ToolBar";

constexpr TextLiteral HeadingText = Loc("InputEditor.Haptic.Playback", "Playback");
constexpr TextLiteral PlayText = Loc("InputEditor.Haptic.Play", "Play");
constexpr TextLiteral PlayToolTipText =
    Loc("InputEditor.Haptic.PlayToolTip", "Plays the haptic effect on the first gamepad.");
constexpr TextLiteral StopText = Loc("InputEditor.Haptic.Stop", "Stop");
constexpr TextLiteral StopToolTipText =
    Loc("InputEditor.Haptic.StopToolTip", "Stops the haptic effect that is playing.");

ui::MenuAction PlayAction(HapticPreview& preview, AssetId effect) noexcept {
    HapticPreview* target = &preview;
    return {.execute = Delegate<void()>::CreateLambda(
                [target, effect]() noexcept { target->Play(effect); }),
            .canExecute =
                Delegate<bool()>::CreateLambda([effect]() noexcept { return !effect.IsNull(); }),
            .icon = ui::icons::Play,
            .toolTip = Text(PlayToolTipText)};
}

ui::MenuAction StopAction(HapticPreview& preview) noexcept {
    HapticPreview* target = &preview;
    return {.execute = Delegate<void()>::CreateLambda([target]() noexcept { target->Stop(); }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [target]() noexcept { return !target->Playing().IsNull(); }),
            .icon = ui::icons::Stop,
            .toolTip = Text(StopToolTipText)};
}

} // namespace

Result<void> AddHapticPreviewMenus(MenuRegistry& menus, const MenuOwnerToken& owner,
                                   HapticPreview& preview) noexcept {
    HapticPreview* target = &preview;
    auto added = menus.AddDynamicSection(
        owner, EffectMenuName,
        {.name = HapticPreviewMenuSection,
         .heading = Text(HeadingText),
         .insert = {.position = MenuInsertPosition::First}},
        {.menu = MenuDynamicFill::CreateLambda([target](ui::MenuBuilder& menu,
                                                        const MenuFillContext& context) noexcept {
             const auto* selected = context.Find<AssetContextMenuContext>();
             if (selected == nullptr) {
                 return Result<void>::Failure(ErrorCode::NotFound);
             }

             // 한 번에 하나만 재생한다.
             const AssetId effect = selected->assets.Size() == 1 ? selected->assets[0] : AssetId{};
             menu.AddEntry(PlayText, PlayAction(*target, effect));
             menu.AddEntry(StopText, StopAction(*target));
             return Result<void>::Success();
         })});
    if (!added) {
        return added;
    }

    return menus.AddDynamicSection(
        owner, EffectToolBarName, {.name = HapticPreviewMenuSection},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [target](ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept {
                 // 메뉴 편집기의 미리 보기에는 창이 없다.
                 const auto* window = context.Find<AssetEditorMenuContext>();
                 const AssetId effect = window != nullptr ? window->asset : AssetId{};
                 bar.AddButton(Text(PlayText), ui::icons::Play, PlayAction(*target, effect),
                               Text(PlayToolTipText));
                 bar.AddButton(Text(StopText), ui::icons::Stop, StopAction(*target),
                               Text(StopToolTipText));
                 return Result<void>::Success();
             })});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
