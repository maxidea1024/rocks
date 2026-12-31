#include "AnimationPreviewMenus.h"

#include "../EditorAnimationLog.h"
#include "AnimationPreview.h"
#include "AnimationPreviewCommands.h"
#include "AnimationPreviewControl.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace animation_preview_menus {

using Command = AnimationPreviewCommand;
using ControlRef = WeakPtr<AnimationPreviewControl>;

constexpr TextLiteral SpeedHeading =
    Loc("AnimationPreview.Playback.SpeedHeading", "Playback Speed");
constexpr TextLiteral CustomSpeedText =
    Loc("AnimationPreview.Playback.CustomSpeed", "Custom Speed:");
constexpr TextLiteral CustomSpeedToolTipText =
    Loc("AnimationPreview.Playback.CustomSpeedToolTip", "Set Custom Speed.");
constexpr TextLiteral AnimationMenuText = Loc("AnimationPreview.Show.Animation", "Animation");
constexpr TextLiteral AnimationMenuToolTipText =
    Loc("AnimationPreview.Show.AnimationToolTip", "Animation-related options");
constexpr TextLiteral SceneHeading =
    Loc("AnimationPreview.Show.SceneElementsHeading", "Scene Elements");
constexpr TextLiteral RootMotionHeading =
    Loc("AnimationPreview.Show.RootMotionHeading", "Root Motion");
constexpr TextLiteral AnimationHeading = Loc("AnimationPreview.Show.AnimationHeading", "Animation");

constexpr TextLiteral LodToolTipText =
    Loc("AnimationPreview.Lod.ToolTip", "Set the Level of Detail of the viewport.");
constexpr TextLiteral LodHeading = Loc("AnimationPreview.Lod.Heading", "Preview LODs");
constexpr TextLiteral LodAutoText = Loc("AnimationPreview.Lod.Auto", "LOD Auto");
constexpr TextLiteral LodAutoToolTipText =
    Loc("AnimationPreview.Lod.AutoToolTip", "Automatically select the Level of Detail.");
constexpr TextLiteral LodText = Loc("AnimationPreview.Lod.Number", "LOD {Lod}");
constexpr TextLiteral LodNumberToolTipText =
    Loc("AnimationPreview.Lod.NumberToolTip", "Sets the Level of Detail to {Lod}");
constexpr ui::VectorImageKey LodIcon = ui::VectorImageKey::FromPath("Viewport/Lod");

// 메뉴 숫자 칸의 폭이다(UE 메뉴 숫자 칸 MinDesiredWidth).
constexpr float SpinWidth = 100.0f;

Result<SharedPtr<ui::SpinBox>> MakeCustomSpeed(const ControlRef& weak,
                                               const SharedPtr<ui::TextShaper>& shaper,
                                               Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::SpinBox>>;
    const SharedPtr<AnimationPreviewControl> control = weak.Lock();
    if (!control) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto made = SharedPtr<ui::SpinBox>::TryMake(
        allocator, allocator, shaper,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    if (!made) {
        return made;
    }

    ui::SpinBox& spin = *made.Value();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(ui::NumericKind::Double);
    }

    if (ready) {
        ready = spin.SetValueRange(AnimationPreviewSpeed::MinCustom, {});
    }

    if (ready) {
        ready = spin.SetSliderRange(AnimationPreviewSpeed::MinCustom,
                                    AnimationPreviewSpeed::MaxCustomSlider);
    }

    if (ready) {
        ready = spin.SetMinDesiredWidth(SpinWidth);
    }

    if (ready) {
        ready = spin.SetValue(control->Speed().Custom());
    }

    if (ready) {
        ready = ui::SetTextToolTip(spin, allocator, shaper, CustomSpeedToolTipText);
    }

    if (ready) {
        ready = spin.BindEnabled(Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<AnimationPreviewControl> target = weak.Lock();
            return target && target->CanPlay();
        }));
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    spin.SetOnChanged(Delegate<void(double)>::CreateLambda([weak](double speed) noexcept {
        if (const SharedPtr<AnimationPreviewControl> target = weak.Lock()) {
            // 칸이 범위로 자른 값이라 거절되지 않는다.
            (void)target->SetCustomSpeed(speed);
        }
    }));
    return made;
}

Result<void> FillAnimationMenu(ui::MenuBuilder& menu, const ui::CommandList& commands,
                               uint64 domain, AnimationPreviewKind kind) noexcept {
    menu.BeginSection(Text(RootMotionHeading));
    for (const Command command :
         {Command::RootMotionIgnore, Command::RootMotionLoop, Command::RootMotionLoopAndReset}) {
        if (!HasAnimationPreviewCommand(kind, command)) {
            continue;
        }

        menu.AddCommand(AnimationPreviewCommandId(domain, command), commands,
                        ui::MenuCheckKind::Radio);
    }

    menu.BeginSection(Text(AnimationHeading));
    for (const Command command : {Command::PostProcess, Command::Events}) {
        menu.AddCommand(AnimationPreviewCommandId(domain, command), commands,
                        ui::MenuCheckKind::Check);
    }

    return Result<void>::Success();
}

Text LodLabel(int32 lod) noexcept {
    return lod == AnimationPreview::AutoLod ? Text(LodAutoText) : LodText.Format({{"Lod", lod}});
}

Text LodToolTip(int32 lod) noexcept {
    return lod == AnimationPreview::AutoLod ? Text(LodAutoToolTipText)
                                            : LodNumberToolTipText.Format({{"Lod", lod}});
}

void ChooseLod(const ControlRef& weak, int32 lod) noexcept {
    const SharedPtr<AnimationPreviewControl> control = weak.Lock();
    AnimationPreview* const preview = control ? control->Preview() : nullptr;
    // 메뉴가 열린 동안 LOD가 줄었으면 없는 LOD를 고르지 않는다.
    if (preview == nullptr || lod >= preview->LodCount()) {
        return;
    }

    if (auto chosen = preview->SetLod(lod); !chosen) {
        Log::Warning(LogEditorAnimation, "LOD {Lod} of the preview could not be chosen ({Error})",
                     lod, ErrorCodeName(chosen.Error()));
        return;
    }

    preview->Viewport()->View().RequestRedraw();
    preview->Viewport()->RefreshToolBar();
}

// 자동과 메시의 LOD마다 하나씩이다. LOD 수는 메뉴를 열 때 읽는다.
Result<void> FillLodMenu(ui::MenuBuilder& menu, const ControlRef& weak) noexcept {
    const SharedPtr<AnimationPreviewControl> control = weak.Lock();
    const AnimationPreview* const preview = control ? control->Preview() : nullptr;
    if (preview == nullptr) {
        // 창이 내용을 놓는 중이다.
        return Result<void>::Success();
    }

    menu.BeginSection(Text(LodHeading));
    const int32 count = preview->LodCount();
    for (int32 lod = AnimationPreview::AutoLod; lod < count; ++lod) {
        menu.AddEntry(LodLabel(lod),
                      {.execute = Delegate<void()>::CreateLambda(
                           [weak, lod]() noexcept { ChooseLod(weak, lod); }),
                       .isChecked = Delegate<bool()>::CreateLambda([weak, lod]() noexcept {
                           const SharedPtr<AnimationPreviewControl> now = weak.Lock();
                           const AnimationPreview* const shown = now ? now->Preview() : nullptr;
                           return shown != nullptr && shown->Lod() == lod;
                       }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = LodToolTip(lod)});
    }

    return Result<void>::Success();
}

Result<void> FillLodSection(ui::ToolBarBuilder& bar, const MenuFillContext& fill,
                            StringView section, const AnimationPreviewFinder& finder) noexcept {
    const auto* const context = fill.Find<EditorPreviewViewportContext>();
    const SharedPtr<AnimationPreviewControl> control =
        finder.FindPreview(context != nullptr ? context->viewport : nullptr);
    const AnimationPreview* const preview = control ? control->Preview() : nullptr;
    if (preview == nullptr) {
        // 다른 편집기의 미리 보기거나 내용을 놓은 창이다.
        return Result<void>::Success();
    }

    // UE처럼 View 묶음에 잇는다(구분선 없음).
    bar.BeginSection(section, false);
    bar.AddComboButton(
        LodLabel(preview->Lod()), LodIcon,
        ui::MenuFill::CreateLambda([weak = ControlRef(control)](ui::MenuBuilder& menu) noexcept {
            return FillLodMenu(menu, weak);
        }),
        Text(LodToolTipText));
    return Result<void>::Success();
}

} // namespace animation_preview_menus

Result<void> FillAnimationPlaybackMenu(ui::MenuBuilder& menu, const ui::CommandList& commands,
                                       uint64 domain,
                                       const WeakPtr<AnimationPreviewControl>& control,
                                       const SharedPtr<ui::TextShaper>& shaper,
                                       Allocator& allocator) noexcept {
    using namespace animation_preview_menus;
    menu.BeginSection(Text(SpeedHeading));
    for (uint8 index = 0; index < static_cast<uint8>(AnimationPreviewSpeedChoice::Count); ++index) {
        const auto choice = static_cast<AnimationPreviewSpeedChoice>(index);
        menu.AddCommand(AnimationPreviewCommandId(domain, AnimationPreviewSpeedCommand(choice)),
                        commands, ui::MenuCheckKind::Radio);
    }

    auto spin = MakeCustomSpeed(control, shaper, allocator);
    if (!spin) {
        return Result<void>::Failure(spin.Error());
    }

    menu.AddWidget(Text(CustomSpeedText), SharedPtr<ui::Element>(spin.Value()));
    return Result<void>::Success();
}

void AddAnimationShowMenu(ui::MenuBuilder& menu, const SharedPtr<ui::CommandList>& commands,
                          uint64 domain, AnimationPreviewKind kind) noexcept {
    using namespace animation_preview_menus;
    menu.BeginSection(Text(SceneHeading));
    menu.AddSubMenu(
        Text(AnimationMenuText),
        ui::MenuFill::CreateLambda([commands, domain, kind](ui::MenuBuilder& sub) noexcept {
            return FillAnimationMenu(sub, *commands, domain, kind);
        }),
        {.toolTip = Text(AnimationMenuToolTipText)});
}

Result<void> RegisterAnimationPreviewLod(MenuRegistry& menus, const MenuOwnerToken& owner,
                                         StringView section,
                                         const AnimationPreviewFinder& finder) noexcept {
    const AnimationPreviewFinder* const windows = &finder;
    return menus.AddDynamicSection(
        owner, EditorPreviewToolbarMenuName,
        {.name = section,
         .insert = {.position = MenuInsertPosition::After,
                    .target = EditorPreviewToolbarViewSection}},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [windows, section](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                 return animation_preview_menus::FillLodSection(bar, fill, section, *windows);
             })});
}

} // namespace rocks::editor
