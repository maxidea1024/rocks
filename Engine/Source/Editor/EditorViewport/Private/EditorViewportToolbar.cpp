#include <EditorViewport/EditorViewportToolbar.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportDisplay.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/EditorViewportVisualization.h>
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

// 편집 viewport 툴바의 공용 콤보다(Docs/Design/RocksStrata 37.12절 6·48.4절 4).
namespace rocks::editor {

namespace {

// 콤보 아이콘이다(Engine/Content/Editor/Icons/Viewport/*.svg).
constexpr ui::VectorImageKey EditorViewportCameraIcon =
    ui::VectorImageKey::FromPath("Viewport/Camera");
constexpr ui::VectorImageKey EditorViewportViewModeIcon =
    ui::VectorImageKey::FromPath("Viewport/ViewMode");
constexpr ui::VectorImageKey EditorViewportShowIcon = ui::VectorImageKey::FromPath("Viewport/Show");
constexpr ui::VectorImageKey EditorViewportPerformanceIcon =
    ui::VectorImageKey::FromPath("Viewport/Performance");
constexpr ui::VectorImageKey EditorViewportSettingsIcon =
    ui::VectorImageKey::FromPath("Viewport/Settings");
// gizmo 모드 단추의 아이콘이다(42.8절 5 — UE select·TransformMove·TransformRotate·TransformScale
// 자리). 순서는 EditorViewportGizmoMode 값 순서다.
constexpr ui::VectorImageKey EditorViewportGizmoModeIcons[] = {
    ui::VectorImageKey::FromPath("Viewport/Select"),
    ui::VectorImageKey::FromPath("Viewport/TransformMove"),
    ui::VectorImageKey::FromPath("Viewport/TransformRotate"),
    ui::VectorImageKey::FromPath("Viewport/TransformScale"),
};
static_assert(sizeof(EditorViewportGizmoModeIcons) / sizeof(EditorViewportGizmoModeIcons[0]) ==
              static_cast<size_t>(EditorViewportGizmoMode::Scale) + 1);
// 콤보 툴팁이다(UE UnrealEdViewportToolbar — Camera·View Modes는 글이 지금 값이다).
constexpr TextLiteral EditorViewportCameraToolTip =
    Loc("EditorViewport.Toolbar.CameraToolTip", "Camera type and movement options");
constexpr TextLiteral EditorViewportViewModesToolTip =
    Loc("EditorViewport.Toolbar.ViewModesToolTip", "View mode options");
constexpr TextLiteral EditorViewportShowMenuLabel = Loc("EditorViewport.Toolbar.Show", "Show");
constexpr TextLiteral EditorViewportShowToolTip =
    Loc("EditorViewport.Toolbar.ShowToolTip", "Show flags related to the current viewport");
constexpr TextLiteral EditorViewportPerformanceToolTip =
    Loc("EditorViewport.Toolbar.Performance", "Performance and Scalability");
constexpr TextLiteral EditorViewportSettingsToolTip =
    Loc("EditorViewport.Toolbar.Settings", "Settings");

// 메뉴 묶음 제목이다(UE PopulateCameraMenu·PopulateViewModesMenu).
constexpr TextLiteral EditorViewportPerspectiveHeading =
    Loc("EditorViewport.Toolbar.PerspectiveHeading", "Perspective");
constexpr TextLiteral EditorViewportOrthographicHeading =
    Loc("EditorViewport.Toolbar.OrthographicHeading", "Orthographic");
constexpr TextLiteral EditorViewportMovementHeading =
    Loc("EditorViewport.Toolbar.MovementHeading", "Movement");
constexpr TextLiteral EditorViewportViewHeading = Loc("EditorViewport.Toolbar.ViewHeading", "View");
constexpr TextLiteral EditorViewportExposureHeading =
    Loc("EditorViewport.Toolbar.ExposureHeading", "Exposure");
constexpr TextLiteral EditorViewportViewModeHeading =
    Loc("EditorViewport.Toolbar.ViewModeHeading", "View Mode");
constexpr TextLiteral EditorViewportVisualizationHeading =
    Loc("EditorViewport.Toolbar.VisualizationHeading", "Visualization");
// 구운 조명의 비용을 보는 모드의 하위 메뉴다(UE OptimizationSubMenu).
constexpr TextLiteral EditorViewportOptimizationLabel =
    Loc("EditorViewport.Toolbar.OptimizationViewmodes", "Optimization Viewmodes");
constexpr TextLiteral EditorViewportOptimizationToolTip =
    Loc("EditorViewport.Toolbar.OptimizationViewmodesToolTip", "Select optimization visualizer");
// Show 메뉴의 하위 메뉴다(UE SFG_Developer·SFG_Visualize).
constexpr TextLiteral EditorViewportDeveloperLabel =
    Loc("EditorViewport.Toolbar.Developer", "Developer");
constexpr TextLiteral EditorViewportVisualizeLabel =
    Loc("EditorViewport.Toolbar.Visualize", "Visualize");
constexpr TextLiteral EditorViewportCommonShowFlagsHeading =
    Loc("EditorViewport.Toolbar.CommonShowFlagsHeading", "Common Show Flags");
constexpr TextLiteral EditorViewportAllShowFlagsHeading =
    Loc("EditorViewport.Toolbar.AllShowFlagsHeading", "All Show Flags");
constexpr TextLiteral EditorViewportPostProcessingLabel =
    Loc("EditorViewport.Toolbar.PostProcessingShowFlags", "Post Processing");
constexpr TextLiteral EditorViewportPostProcessingToolTip =
    Loc("EditorViewport.Toolbar.PostProcessingShowFlagsToolTip", "Post process show flags");
constexpr TextLiteral EditorViewportViewportHeading =
    Loc("EditorViewport.Toolbar.ViewportHeading", "Viewport");

// 숫자 칸 글이다(UE CreateCameraSpeedMenu·CreateFOVMenu·MouseScrollCameraSpeed).
constexpr TextLiteral EditorViewportCameraSpeedLabel =
    Loc("EditorViewport.Toolbar.CameraSpeed", "Camera Speed");
constexpr TextLiteral EditorViewportFovLabel =
    Loc("EditorViewport.Toolbar.FieldOfView", "Field of View");
// 고정 노출 칸이다(UE AddExposureSection·BuildFixedEV100Menu).
constexpr TextLiteral EditorViewportEv100Label = Loc("EditorViewport.Toolbar.FixedEV100", "EV100");
constexpr TextLiteral EditorViewportEv100ToolTip =
    Loc("EditorViewport.Toolbar.FixedEV100ToolTip",
        "Sets the exposure value of the camera using the specified EV100. Exposure = 1 / (1.2 * "
        "2^EV100)");
constexpr TextLiteral EditorViewportScrollSpeedLabel =
    Loc("EditorViewport.Toolbar.MouseScrollCameraSpeed", "Mouse Scroll Camera Speed");

// 숫자 칸 폭이다(UE 메뉴 숫자 칸 MinDesiredWidth 100 — 슬레이트 단위).
constexpr float EditorViewportSpinWidth = 100.0f;

// 숫자 칸을 만든다(값·범위를 두고 바뀔 때마다 onChanged — 끌기 중에도 넣는다, 37.12절 6).
Result<SharedPtr<ui::SpinBox>> MakeViewportSpin(Allocator& allocator,
                                                const SharedPtr<ui::TextShaper>& shaper,
                                                ui::NumericKind kind, double value, double minimum,
                                                double maximum,
                                                Delegate<void(double)>&& onChanged) noexcept {
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto made = SharedPtr<ui::SpinBox>::TryMake(allocator, allocator, shaper, platform);
    if (!made) {
        return Result<SharedPtr<ui::SpinBox>>::Failure(made.Error());
    }

    ui::SpinBox& spin = *made.Value();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(kind);
    }

    if (ready) {
        ready = spin.SetValueRange(minimum, maximum);
    }

    if (ready) {
        ready = spin.SetMinDesiredWidth(EditorViewportSpinWidth);
    }

    if (ready) {
        ready = spin.SetValue(value);
    }

    if (!ready) {
        return Result<SharedPtr<ui::SpinBox>>::Failure(ready.Error());
    }

    spin.SetOnChanged(Move(onChanged));
    return Result<SharedPtr<ui::SpinBox>>::Success(made.Value());
}

// 쓰는 쪽 목록의 명령 항목이다(목록이 없거나 동작을 넣지 않은 명령은 빠진다).
void AddDisplayCommand(ui::MenuBuilder& menu, const ui::CommandList* commands, Guid id,
                       ui::MenuCheckKind check) noexcept {
    if (commands != nullptr && commands->IsMapped(id)) {
        menu.AddCommand(id, *commands, check);
    }
}

void AddViewportCommand(ui::MenuBuilder& menu, const EditorViewportToolbarTarget& target, Guid id,
                        ui::MenuCheckKind check) noexcept {
    AddDisplayCommand(menu, target.commands, id, check);
}

// Camera 메뉴의 Exposure 묶음이다(렌더러 51.4.6절 PP1f5 — UE PopulateCameraMenu Auto Exposure).
Result<void> FillExposure(ui::MenuBuilder& menu, Allocator& allocator,
                          const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportView* view = target.view;
    const EditorViewportExposure& exposure = view->Exposure();
    auto ev100 = MakeViewportSpin(
        allocator, target.shaper, ui::NumericKind::Float, exposure.ev100,
        EditorViewportMinFixedEv100, EditorViewportMaxFixedEv100,
        Delegate<void(double)>::CreateLambda([view](double value) noexcept {
            // 값을 바꾸면 고정으로 간다(UE OnFixedEV100ValueChanged).
            if (auto set = view->SetExposure({.fixed = true, .ev100 = static_cast<float>(value)});
                !set) {
                Log::Warning(LogEditorViewport,
                             "The viewport exposure could not be changed ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }));
    if (!ev100) {
        return Result<void>::Failure(ev100.Error());
    }

    // 확정마다 알린다(끌기 중 값마다 사용자 파일을 쓰지 않는다).
    ev100.Value()->SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [view](double, ui::SpinCommitReason) noexcept { view->CommitExposure(); }));
    // 게임 설정이면 값을 고칠 수 없다(UE IsFixedEV100Enabled). 메뉴는 열 때마다 다시 채운다.
    ev100.Value()->SetEnabled(exposure.fixed);
    if (auto tip = ui::SetTextToolTip(*ev100.Value(), allocator, target.shaper,
                                      Text(EditorViewportEv100ToolTip));
        !tip) {
        return tip;
    }

    menu.BeginSection(Text(EditorViewportExposureHeading));
    AddViewportCommand(menu, target, EditorViewportToggleGameExposureCommand,
                       ui::MenuCheckKind::Check);
    menu.AddWidget(Text(EditorViewportEv100Label), ev100.Value());
    return Result<void>::Success();
}

Result<void> FillCamera(ui::MenuBuilder& menu, Allocator& allocator,
                        const EditorViewportToolbarTarget& target) noexcept {
    menu.BeginSection(Text(EditorViewportPerspectiveHeading));
    AddViewportCommand(menu, target, EditorViewportPerspectiveCommand, ui::MenuCheckKind::Radio);
    menu.BeginSection(Text(EditorViewportOrthographicHeading));
    // UE 순서: Top·Bottom·Left·Right·Front·Back.
    constexpr Guid orthographic[] = {EditorViewportTopCommand,   EditorViewportBottomCommand,
                                     EditorViewportLeftCommand,  EditorViewportRightCommand,
                                     EditorViewportFrontCommand, EditorViewportBackCommand};
    for (const Guid id : orthographic) {
        AddViewportCommand(menu, target, id, ui::MenuCheckKind::Radio);
    }

    EditorViewportView* view = target.view;
    EditorViewportNavigation& navigation = view->Navigation();
    auto speed = MakeViewportSpin(
        allocator, target.shaper, ui::NumericKind::Float, navigation.CameraSpeed(),
        EditorViewportMinCameraSpeed, EditorViewportMaxCameraSpeed,
        Delegate<void(double)>::CreateLambda([view](double value) noexcept {
            // 범위는 숫자 칸이 지킨다 — 거부는 계약 위반이라 알린다.
            if (auto set = view->Navigation().SetCameraSpeed(static_cast<float>(value)); !set) {
                Log::Warning(LogEditorViewport, "The camera speed could not be changed ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }));
    if (!speed) {
        return Result<void>::Failure(speed.Error());
    }

    Result<void> ready = speed.Value()->SetSliderRange(EditorViewportCameraSpeedSliderMin,
                                                       EditorViewportCameraSpeedSliderMax);
    if (ready) {
        ready = speed.Value()->SetSliderExponent(EditorViewportCameraSpeedExponent);
    }

    if (!ready) {
        return ready;
    }

    menu.BeginSection(Text(EditorViewportMovementHeading));
    menu.AddWidget(Text(EditorViewportCameraSpeedLabel), speed.Value());
    AddViewportCommand(menu, target, EditorViewportFrameSelectedCommand, ui::MenuCheckKind::None);
    // 화각은 원근에서만 보인다(UE PopulateCameraMenu — CameraFOV Visibility = IsPerspective).
    // 메뉴는 열 때마다 다시 채우므로 보기 종류를 바꾸면 따라간다.
    if (!navigation.Camera().IsPerspective()) {
        return FillExposure(menu, allocator, target);
    }

    auto fov = MakeViewportSpin(
        allocator, target.shaper, ui::NumericKind::Double, navigation.Camera().fovDegrees,
        EditorViewportMinFov, EditorViewportMaxFov,
        Delegate<void(double)>::CreateLambda([view](double value) noexcept {
            if (auto set = view->SetFieldOfView(value); !set) {
                Log::Warning(LogEditorViewport, "The field of view could not be changed ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }));
    if (!fov) {
        return Result<void>::Failure(fov.Error());
    }

    menu.BeginSection(Text(EditorViewportViewHeading));
    menu.AddWidget(Text(EditorViewportFovLabel), fov.Value());
    return FillExposure(menu, allocator, target);
}

void AddViewModes(ui::MenuBuilder& menu, const ui::CommandList* commands,
                  EditorViewportViewModeGroup group) noexcept {
    for (const EditorViewportViewModeCommand& command : EditorViewportViewModeCommands) {
        if (command.group == group) {
            AddDisplayCommand(menu, commands, command.id, ui::MenuCheckKind::Radio);
        }
    }
}

bool HasOptimizationModes(const ui::CommandList* commands) noexcept {
    for (const EditorViewportViewModeCommand& command : EditorViewportViewModeCommands) {
        if (command.group == EditorViewportViewModeGroup::Optimization && commands != nullptr &&
            commands->IsMapped(command.id)) {
            return true;
        }
    }

    return false;
}

// 기능 하나의 시각화 하위 메뉴다(Docs/Design/Polyte 6.5.4절).
Result<void> FillVisualizations(ui::MenuBuilder& menu, EditorViewportDisplay& display,
                                const EditorViewportVisualizationMenu& shown) noexcept {
    EditorViewportDisplay* target = &display;
    for (const EditorViewportVisualizationItem& item : shown.items) {
        const EditorViewportVisualization visualization = item.visualization;
        ui::MenuAction action;
        action.execute = Delegate<void()>::CreateLambda([target, visualization]() noexcept {
            if (auto set = target->SetVisualization(visualization); !set) {
                Log::Warning(LogEditorViewport, "The visualization could not be shown ({Error})",
                             ErrorCodeName(set.Error()));
            }
        });
        action.isChecked = Delegate<bool()>::CreateLambda([target, visualization]() noexcept {
            return target->Visualization() == visualization;
        });
        action.check = ui::MenuCheckKind::Radio;
        action.toolTip = Text(item.description);
        menu.AddEntry(Text(item.name), Move(action));
    }

    return Result<void>::Success();
}

// extension이 있으면 그 viewModesMenu에 등록된 항목을 뒤에 붙인다.
Result<void> FillViewModes(ui::MenuBuilder& menu, EditorViewportDisplay& display,
                           const ui::CommandList* commands,
                           const EditorViewportToolbarTarget* extension) noexcept {
    menu.BeginSection(Text(EditorViewportViewModeHeading));
    AddViewModes(menu, commands, EditorViewportViewModeGroup::Common);
    if (HasOptimizationModes(commands)) {
        const EditorViewportDisplay* shown = &display;
        menu.AddSubMenu(Text(EditorViewportOptimizationLabel),
                        ui::MenuFill::CreateLambda([commands](ui::MenuBuilder& sub) noexcept {
                            sub.BeginSection(Text(EditorViewportOptimizationLabel));
                            AddViewModes(sub, commands, EditorViewportViewModeGroup::Optimization);
                            return Result<void>::Success();
                        }),
                        {.isChecked = Delegate<bool()>::CreateLambda([shown]() noexcept {
                             return EditorViewportViewModeCommandOf(shown->ViewMode()).group ==
                                    EditorViewportViewModeGroup::Optimization;
                         }),
                         .check = ui::MenuCheckKind::Radio,
                         .toolTip = Text(EditorViewportOptimizationToolTip)});
    }

    menu.BeginSection(Text(EditorViewportVisualizationHeading));
    EditorViewportDisplay* view = &display;
    for (const EditorViewportVisualizationMenu& shown : EditorViewportVisualizationMenus()) {
        const EditorViewportVisualizationMenu* kind = &shown;
        ui::MenuAction action;
        action.isChecked = Delegate<bool()>::CreateLambda(
            [view, kind]() noexcept { return view->Visualization().kind == kind->kind; });
        action.check = ui::MenuCheckKind::Radio;
        action.toolTip = Text(shown.description);
        menu.AddSubMenu(Text(shown.label),
                        ui::MenuFill::CreateLambda([view, kind](ui::MenuBuilder& sub) noexcept {
                            return FillVisualizations(sub, *view, *kind);
                        }),
                        Move(action));
    }

    if (extension == nullptr || extension->menus == nullptr || extension->viewModesMenu.IsEmpty()) {
        return Result<void>::Success();
    }

    return extension->menus->Fill(extension->viewModesMenu, menu, MenuFillContext{});
}

// View Modes 콤보의 글이다(UE GetViewModesSubmenuLabel — 시각화면 그 이름이다).
Text ViewModeLabelOf(const EditorViewportDisplay& view) noexcept {
    const EditorViewportVisualizationItem* const item =
        FindEditorViewportVisualization(view.Visualization());
    return Text(item != nullptr ? item->name
                                : EditorViewportViewModeCommandOf(view.ViewMode()).name);
}

// Show > Post Processing이다(37.20절 — UE FShowFlagMenuCommands의 PostProcess 묶음).
Result<void> FillPostProcessing(ui::MenuBuilder& menu, EditorViewportDisplay& display) noexcept {
    EditorViewportDisplay* target = &display;
    for (const EditorViewportShowFlagItem& item : EditorViewportPostProcessShowFlags()) {
        const EditorViewportShowFlag flag = item.flag;
        ui::MenuAction action;
        action.execute = Delegate<void()>::CreateLambda([target, flag]() noexcept {
            EditorViewportShowFlags flags = target->ShowFlags();
            flags.Set(flag, !flags.IsShown(flag));
            target->SetShowFlags(flags);
        });
        action.isChecked = Delegate<bool()>::CreateLambda(
            [target, flag]() noexcept { return target->ShowFlags().IsShown(flag); });
        action.check = ui::MenuCheckKind::Check;
        menu.AddEntry(Text(item.name), Move(action));
    }

    return Result<void>::Success();
}

void AddAllShowFlags(ui::MenuBuilder& menu, EditorViewportDisplay& display) noexcept {
    EditorViewportDisplay* target = &display;
    menu.BeginSection(Text(EditorViewportAllShowFlagsHeading));
    ui::MenuAction action;
    action.toolTip = Text(EditorViewportPostProcessingToolTip);
    menu.AddSubMenu(Text(EditorViewportPostProcessingLabel),
                    ui::MenuFill::CreateLambda([target](ui::MenuBuilder& sub) noexcept {
                        return FillPostProcessing(sub, *target);
                    }),
                    Move(action));
}

// 토글 하나가 든 하위 메뉴다. 묶지 않은 명령이면 놓지 않는다(에셋 창의 viewport). label은 이 파일의
// 상수라 메뉴보다 오래 산다.
void AddShowFlagMenu(ui::MenuBuilder& menu, const EditorViewportToolbarTarget& target,
                     const TextLiteral& label, const Guid& command) noexcept {
    if (target.commands == nullptr || !target.commands->IsMapped(command)) {
        return;
    }

    const EditorViewportToolbarTarget* shown = &target;
    const TextLiteral* name = &label;
    menu.AddSubMenu(Text(label), ui::MenuFill::CreateLambda([shown, name, command](
                                                                ui::MenuBuilder& sub) noexcept {
                        sub.BeginSection(Text(*name));
                        AddViewportCommand(sub, *shown, command, ui::MenuCheckKind::Check);
                        return Result<void>::Success();
                    }));
}

Result<void> FillShow(ui::MenuBuilder& menu, Allocator&,
                      const EditorViewportToolbarTarget& target) noexcept {
    AddViewportCommand(menu, target, EditorViewportUseDefaultShowFlagsCommand,
                       ui::MenuCheckKind::None);

    if (target.showMenu != nullptr && target.showMenu->IsBound()) {
        if (auto filled = target.showMenu->Execute(menu); !filled) {
            return filled;
        }
    }

    // 다른 show flag는 렌더러에 생길 때 더한다(37.14절 5).
    menu.BeginSection(Text(EditorViewportCommonShowFlagsHeading));
    AddViewportCommand(menu, target, EditorViewportToggleGridCommand, ui::MenuCheckKind::Check);
    for (const Guid id : target.showFlags) {
        if (target.showCommands != nullptr && target.showCommands->IsMapped(id)) {
            menu.AddCommand(id, *target.showCommands, ui::MenuCheckKind::Check);
        }
    }

    AddAllShowFlags(menu, *target.view);
    // Developer와 Visualize도 All Show Flags의 하위 메뉴다(UE FShowFlagMenuCommands의 순서).
    AddShowFlagMenu(menu, target, EditorViewportDeveloperLabel,
                    EditorViewportToggleVirtualTexturePrimitivesCommand);
    AddShowFlagMenu(menu, target, EditorViewportVisualizeLabel,
                    EditorViewportToggleVolumeLightmapSamplesCommand);
    return Result<void>::Success();
}

Result<void> FillPerformance(ui::MenuBuilder& menu, Allocator&,
                             const EditorViewportToolbarTarget& target) noexcept {
    menu.BeginSection(Text(EditorViewportViewportHeading));
    AddViewportCommand(menu, target, EditorViewportToggleRealtimeCommand, ui::MenuCheckKind::Check);
    return Result<void>::Success();
}

Result<void> FillSettings(ui::MenuBuilder& menu, Allocator& allocator,
                          const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportView* view = target.view;
    auto scroll = MakeViewportSpin(
        allocator, target.shaper, ui::NumericKind::Int32,
        static_cast<double>(view->Navigation().MouseScrollCameraSpeed()),
        static_cast<double>(EditorViewportMinScrollSpeed),
        static_cast<double>(EditorViewportMaxScrollSpeed),
        Delegate<void(double)>::CreateLambda([view](double value) noexcept {
            if (auto set = view->Navigation().SetMouseScrollCameraSpeed(static_cast<uint32>(value));
                !set) {
                Log::Warning(LogEditorViewport,
                             "The mouse scroll camera speed could not be changed ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }));
    if (!scroll) {
        return Result<void>::Failure(scroll.Error());
    }

    menu.BeginSection(Text(EditorViewportViewportHeading));
    menu.AddWidget(Text(EditorViewportScrollSpeedLabel), scroll.Value());
    return Result<void>::Success();
}

using ViewportMenuFill = Result<void> (*)(ui::MenuBuilder&, Allocator&,
                                          const EditorViewportToolbarTarget&) noexcept;

// View Modes와 Show 콤보다. 콤보 글과 아이콘은 두 툴바가 같다.
void AddViewModesCombo(ui::ToolBarBuilder& bar, EditorViewportDisplay& display,
                       const ui::CommandList* commands,
                       const EditorViewportToolbarTarget* extension) noexcept {
    EditorViewportDisplay* target = &display;
    bar.AddComboButton(
        ViewModeLabelOf(display), EditorViewportViewModeIcon,
        ui::MenuFill::CreateLambda([target, commands, extension](ui::MenuBuilder& menu) noexcept {
            return FillViewModes(menu, *target, commands, extension);
        }),
        Text(EditorViewportViewModesToolTip));
}

void AddShowCombo(ui::ToolBarBuilder& bar, ui::MenuFill fill) noexcept {
    bar.AddSeparator();
    bar.AddIconComboButton(Text(EditorViewportShowMenuLabel), EditorViewportShowIcon, Move(fill),
                           Text(EditorViewportShowToolTip));
}

// allocator·target을 쥐고 fill을 부르는 콤보 메뉴 채우기를 만든다.
ui::MenuFill MakeViewportMenu(Allocator& allocator, const EditorViewportToolbarTarget& target,
                              ViewportMenuFill fill) noexcept {
    Allocator* memory = &allocator;
    const EditorViewportToolbarTarget* shown = &target;
    return ui::MenuFill::CreateLambda([memory, shown, fill](ui::MenuBuilder& menu) noexcept {
        return fill(menu, *memory, *shown);
    });
}

} // namespace

Result<void> AppendEditorViewportToolbar(ui::ToolBarBuilder& bar, Allocator& allocator,
                                         const EditorViewportToolbarTarget& target) noexcept {
    if (auto added = AppendEditorViewportViewCombos(bar, allocator, target); !added) {
        return added;
    }

    if (auto added = AppendEditorViewportPerformanceCombo(bar, allocator, target); !added) {
        return added;
    }

    return AppendEditorViewportSettingsCombo(bar, allocator, target);
}

Result<void> AppendEditorViewportViewCombos(ui::ToolBarBuilder& bar, Allocator& allocator,
                                            const EditorViewportToolbarTarget& target) noexcept {
    if (target.view == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 콤보 글은 지금 값이다(UE GetCameraSubmenuLabelFromViewportType·GetViewModesSubmenuLabel —
    // 바뀌면 쓰는 쪽이 툴바를 다시 짓는다). Show·Performance and Scalability·Settings는
    // 아이콘만이고 넘침 메뉴에서 이름이 보인다(UE CreateShowSubmenu LabelOverride 빈 글).
    EditorViewportView& viewport = *target.view;
    bar.AddComboButton(Text(EditorViewportTypeCommandOf(viewport.ViewportType()).label),
                       EditorViewportCameraIcon, MakeViewportMenu(allocator, target, &FillCamera),
                       Text(EditorViewportCameraToolTip));
    AddViewModesCombo(bar, viewport, target.commands, &target);
    AddShowCombo(bar, MakeViewportMenu(allocator, target, &FillShow));
    return Result<void>::Success();
}

void AppendEditorViewportDisplayCombos(ui::ToolBarBuilder& bar, EditorViewportDisplay& display,
                                       const ui::CommandList& commands) noexcept {
    AddViewModesCombo(bar, display, &commands, nullptr);
    EditorViewportDisplay* target = &display;
    const ui::CommandList* list = &commands;
    AddShowCombo(bar, ui::MenuFill::CreateLambda([target, list](ui::MenuBuilder& menu) noexcept {
                     AddDisplayCommand(menu, list, EditorViewportUseDefaultShowFlagsCommand,
                                       ui::MenuCheckKind::None);
                     AddAllShowFlags(menu, *target);
                     return Result<void>::Success();
                 }));
}

Result<void>
AppendEditorViewportPerformanceCombo(ui::ToolBarBuilder& bar, Allocator& allocator,
                                     const EditorViewportToolbarTarget& target) noexcept {
    if (target.view == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bar.AddIconComboButton(Text(EditorViewportPerformanceToolTip), EditorViewportPerformanceIcon,
                           MakeViewportMenu(allocator, target, &FillPerformance),
                           Text(EditorViewportPerformanceToolTip));
    return Result<void>::Success();
}

Result<void> AppendEditorViewportSettingsCombo(ui::ToolBarBuilder& bar, Allocator& allocator,
                                               const EditorViewportToolbarTarget& target) noexcept {
    if (target.view == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bar.AddIconComboButton(Text(EditorViewportSettingsToolTip), EditorViewportSettingsIcon,
                           MakeViewportMenu(allocator, target, &FillSettings),
                           Text(EditorViewportSettingsToolTip));
    return Result<void>::Success();
}

void AppendEditorViewportGizmoModes(ui::ToolBarBuilder& bar,
                                    const ui::CommandList& commands) noexcept {
    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        bar.AddIconCommand(command.id, commands, ui::MenuCheckKind::Radio,
                           EditorViewportGizmoModeIcons[static_cast<usize>(command.mode)]);
    }
}

} // namespace rocks::editor
