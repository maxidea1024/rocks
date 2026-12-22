#include "LevelViewportToolbar.h"

#include "../LevelEditorLog.h"
#include "LevelViewportGizmo.h"
#include "LevelViewportPanel.h"
#include "LevelViewportToolbarContext.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

// 콤보 아이콘이다(Engine/Content/Editor/Icons/Viewport/*.svg).
constexpr ui::VectorImageKey LevelViewportCameraIcon =
    ui::VectorImageKey::FromPath("Viewport/Camera");
constexpr ui::VectorImageKey LevelViewportViewModeIcon =
    ui::VectorImageKey::FromPath("Viewport/ViewMode");
constexpr ui::VectorImageKey LevelViewportShowIcon = ui::VectorImageKey::FromPath("Viewport/Show");
constexpr ui::VectorImageKey LevelViewportPerformanceIcon =
    ui::VectorImageKey::FromPath("Viewport/Performance");
constexpr ui::VectorImageKey LevelViewportSettingsIcon =
    ui::VectorImageKey::FromPath("Viewport/Settings");
// Transform 묶음 아이콘이다(42.8절 5 — UE
// select·TransformMove·TransformRotate·TransformScale·globe· transform-local 자리, 자체 SVG). 모드
// 순서는 EditorViewportGizmoMode 값 순서다.
constexpr ui::VectorImageKey LevelViewportGizmoModeIcons[] = {
    ui::VectorImageKey::FromPath("Viewport/Select"),
    ui::VectorImageKey::FromPath("Viewport/TransformMove"),
    ui::VectorImageKey::FromPath("Viewport/TransformRotate"),
    ui::VectorImageKey::FromPath("Viewport/TransformScale"),
};
static_assert(sizeof(LevelViewportGizmoModeIcons) / sizeof(LevelViewportGizmoModeIcons[0]) ==
              static_cast<size_t>(EditorViewportGizmoMode::Scale) + 1);

// 좌표계마다 순환 버튼의 아이콘과 툴팁이다(42.8절 9 — UE GetIconFromCoordSystem,
// CoordinateSystemTooltipSingleChord. 단축키는 툴바가 붙인다). 순서는 EditorViewportGizmoSpace 값
// 순서다.
struct LevelViewportGizmoSpaceLook {
    ui::VectorImageKey icon;
    TextLiteral toolTip;
};

constexpr LevelViewportGizmoSpaceLook LevelViewportGizmoSpaceLooks[] = {
    {ui::VectorImageKey::FromPath("Viewport/World"),
     Loc("LevelEditor.ViewportToolbar.WorldSpaceToolTip",
         "World Space. Click to cycle between coordinate systems.")},
    {ui::VectorImageKey::FromPath("Viewport/Local"),
     Loc("LevelEditor.ViewportToolbar.LocalSpaceToolTip",
         "Local Space. Click to cycle between coordinate systems.")},
    {ui::VectorImageKey::FromPath("Viewport/Parent"),
     Loc("LevelEditor.ViewportToolbar.ParentSpaceToolTip",
         "Parent Space. Click to cycle between coordinate systems.")},
};
static_assert(sizeof(LevelViewportGizmoSpaceLooks) / sizeof(LevelViewportGizmoSpaceLooks[0]) ==
              static_cast<size_t>(EditorViewportGizmoSpace::Parent) + 1);

constexpr TextLiteral LevelViewportGizmoSpaceLabel =
    Loc("LevelEditor.ViewportToolbar.CoordinateSystem", "Coordinate System");
constexpr TextLiteral LevelViewportGizmoSpaceToolTip =
    Loc("LevelEditor.ViewportToolbar.CoordinateSystemToolTip", "Select between coordinate systems");

// 콤보 툴팁이다(UE UnrealEdViewportToolbar — Camera·View Modes는 글이 지금 값이다).
constexpr TextLiteral LevelViewportCameraToolTip =
    Loc("LevelEditor.ViewportToolbar.CameraToolTip", "Camera type and movement options");
constexpr TextLiteral LevelViewportViewModesToolTip =
    Loc("LevelEditor.ViewportToolbar.ViewModesToolTip", "View mode options");
constexpr TextLiteral LevelViewportShowToolTip =
    Loc("LevelEditor.ViewportToolbar.ShowToolTip", "Show flags related to the current viewport");
constexpr TextLiteral LevelViewportPerformanceToolTip =
    Loc("LevelEditor.ViewportToolbar.Performance", "Performance and Scalability");
constexpr TextLiteral LevelViewportSettingsToolTip =
    Loc("LevelEditor.ViewportToolbar.Settings", "Settings");

// 메뉴 묶음 제목이다(UE PopulateCameraMenu·PopulateViewModesMenu).
constexpr TextLiteral LevelViewportPerspectiveHeading =
    Loc("LevelEditor.ViewportToolbar.PerspectiveHeading", "Perspective");
constexpr TextLiteral LevelViewportOrthographicHeading =
    Loc("LevelEditor.ViewportToolbar.OrthographicHeading", "Orthographic");
constexpr TextLiteral LevelViewportMovementHeading =
    Loc("LevelEditor.ViewportToolbar.MovementHeading", "Movement");
constexpr TextLiteral LevelViewportViewHeading =
    Loc("LevelEditor.ViewportToolbar.ViewHeading", "View");
constexpr TextLiteral LevelViewportExposureHeading =
    Loc("LevelEditor.ViewportToolbar.ExposureHeading", "Exposure");
constexpr TextLiteral LevelViewportViewModeHeading =
    Loc("LevelEditor.ViewportToolbar.ViewModeHeading", "View Mode");
constexpr TextLiteral LevelViewportCommonShowFlagsHeading =
    Loc("LevelEditor.ViewportToolbar.CommonShowFlagsHeading", "Common Show Flags");
constexpr TextLiteral LevelViewportViewportHeading =
    Loc("LevelEditor.ViewportToolbar.ViewportHeading", "Viewport");

// 숫자 칸 글이다(UE CreateCameraSpeedMenu·CreateFOVMenu·MouseScrollCameraSpeed).
constexpr TextLiteral LevelViewportCameraSpeedLabel =
    Loc("LevelEditor.ViewportToolbar.CameraSpeed", "Camera Speed");
constexpr TextLiteral LevelViewportFovLabel =
    Loc("LevelEditor.ViewportToolbar.FieldOfView", "Field of View");
// 고정 노출 칸이다(UE AddExposureSection·BuildFixedEV100Menu).
constexpr TextLiteral LevelViewportEv100Label =
    Loc("LevelEditor.ViewportToolbar.FixedEV100", "EV100");
constexpr TextLiteral LevelViewportEv100ToolTip =
    Loc("LevelEditor.ViewportToolbar.FixedEV100ToolTip",
        "Sets the exposure value of the camera using the specified EV100. Exposure = 1 / (1.2 * "
        "2^EV100)");
constexpr TextLiteral LevelViewportScrollSpeedLabel =
    Loc("LevelEditor.ViewportToolbar.MouseScrollCameraSpeed", "Mouse Scroll Camera Speed");

// 숫자 칸 폭이다(UE 메뉴 숫자 칸 MinDesiredWidth 100 — 슬레이트 단위).
constexpr float LevelViewportSpinWidth = 100.0f;

// 숫자 칸을 만든다(값·범위를 두고 바뀔 때마다 onChanged — 끌기 중에도 넣는다, 37.12절 6).
Result<SharedPtr<ui::SpinBox>> MakeLevelViewportSpin(Allocator& allocator,
                                                     const SharedPtr<ui::TextShaper>& shaper,
                                                     ui::NumericKind kind, double value,
                                                     double minimum, double maximum,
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
        ready = spin.SetMinDesiredWidth(LevelViewportSpinWidth);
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

// 패널 목록의 명령 항목이다(목록이 없으면 빠진다 — 패널이 이미 Warning을 남겼다).
void AddLevelViewportCommand(ui::MenuBuilder& menu, const LevelViewportPanel& panel, Guid id,
                             ui::MenuCheckKind check) noexcept {
    if (const ui::CommandList* commands = panel.Commands()) {
        menu.AddCommand(id, *commands, check);
    }
}

} // namespace

LevelViewportToolbar::LevelViewportToolbar(Allocator& allocator) noexcept : allocator_(allocator) {
}

Result<void> LevelViewportToolbar::Register(MenuRegistry& registry,
                                            const MenuOwnerToken& owner) noexcept {
    Result<void> added =
        registry.RegisterMenu(owner, LevelViewportToolbarMenuName, {.kind = MenuKind::ToolBar});
    LevelViewportToolbar* self = this;
    if (added) {
        added = registry.AddDynamicSection(
            owner, LevelViewportToolbarMenuName, {.name = LevelViewportToolbarLeftSection},
            {.toolBar = ToolBarDynamicFill::CreateLambda(
                 [self](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                     return self->FillLeft(bar, fill);
                 })});
    }

    if (added) {
        added = registry.AddDynamicSection(
            owner, LevelViewportToolbarMenuName, {.name = LevelViewportToolbarRightSection},
            {.toolBar = ToolBarDynamicFill::CreateLambda(
                 [self](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                     return self->FillRight(bar, fill);
                 })});
    }

    return added;
}

Result<void> LevelViewportToolbar::FillLeft(ui::ToolBarBuilder& bar,
                                            const MenuFillContext& fill) noexcept {
    const LevelViewportToolbarContext* context = fill.Find<LevelViewportToolbarContext>();
    if (context == nullptr || context->panel == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The level viewport tool bar section has no viewport context; it stays empty");
        return Result<void>::Success();
    }

    // 명령 목록이 없으면 빠진다(패널이 이미 Warning을 남겼다).
    LevelViewportPanel& panel = *context->panel;
    const ui::CommandList* commands = panel.Commands();
    const LevelViewportGizmo* gizmo = panel.Gizmo();
    if (commands == nullptr || gizmo == nullptr) {
        return Result<void>::Success();
    }

    // Transform 묶음이다(UE 새 viewport 툴바 왼쪽 — 모드 버튼은 아이콘만, 고른 것이 눌린 모양,
    // 좌표계 버튼 아이콘은 지금 좌표계다 — 바뀌면 패널이 다시 짓기를 요청한다). 묶음마다 세로
    // 구분선이 선다: 모드 | 좌표계 | 카메라·보기 모드 | 표시·성능·설정(44장 STD298).
    bar.BeginSection(LevelViewportToolbarLeftSection);
    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        bar.AddIconCommand(command.id, *commands, ui::MenuCheckKind::Radio,
                           LevelViewportGizmoModeIcons[static_cast<usize>(command.mode)]);
    }

    auto spaces = MakeFill(panel, &LevelViewportToolbar::FillGizmoSpaces);
    if (!spaces) {
        return Result<void>::Failure(spaces.Error());
    }

    bar.AddSeparator();
    const LevelViewportGizmoSpaceLook& look =
        LevelViewportGizmoSpaceLooks[static_cast<usize>(gizmo->Space())];
    bar.AddIconCommand(EditorViewportCycleCoordinateSystemCommand, *commands,
                       ui::MenuCheckKind::None, look.icon, Text(look.toolTip));
    bar.AddSettingsComboButton(Text(LevelViewportGizmoSpaceLabel), Move(spaces.Value()),
                               Text(LevelViewportGizmoSpaceToolTip));
    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillGizmoSpaces(ui::MenuBuilder& menu,
                                                   LevelViewportPanel& panel) noexcept {
    for (const EditorViewportGizmoSpaceCommand& command : EditorViewportGizmoSpaceCommands) {
        AddLevelViewportCommand(menu, panel, command.id, ui::MenuCheckKind::Radio);
    }

    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillRight(ui::ToolBarBuilder& bar,
                                             const MenuFillContext& fill) noexcept {
    const LevelViewportToolbarContext* context = fill.Find<LevelViewportToolbarContext>();
    if (context == nullptr || context->panel == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The level viewport tool bar section has no viewport context; it stays empty");
        return Result<void>::Success();
    }

    LevelViewportPanel& panel = *context->panel;
    auto camera = MakeFill(panel, &LevelViewportToolbar::FillCamera);
    auto modes = MakeFill(panel, &LevelViewportToolbar::FillViewModes);
    auto show = MakeFill(panel, &LevelViewportToolbar::FillShow);
    auto performance = MakeFill(panel, &LevelViewportToolbar::FillPerformance);
    auto settings = MakeFill(panel, &LevelViewportToolbar::FillSettings);
    if (!camera || !modes || !show || !performance || !settings) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 콤보 글은 지금 값이다(UE GetCameraSubmenuLabelFromViewportType·GetViewModesSubmenuLabel —
    // 바뀌면 패널이 다시 짓기를 요청한다). Show·Performance and Scalability·Settings는 아이콘만이다
    // (UE CreateShowSubmenu LabelOverride 빈 글).
    const EditorViewportView& viewport = panel.Viewport();
    bar.BeginSection(LevelViewportToolbarRightSection);
    bar.AddComboButton(Text(EditorViewportTypeCommandOf(viewport.ViewportType()).label),
                       LevelViewportCameraIcon, Move(camera.Value()),
                       Text(LevelViewportCameraToolTip));
    bar.AddComboButton(Text(EditorViewportViewModeCommandOf(viewport.ViewMode()).name),
                       LevelViewportViewModeIcon, Move(modes.Value()),
                       Text(LevelViewportViewModesToolTip));
    bar.AddSeparator();
    bar.AddComboButton(Text(), LevelViewportShowIcon, Move(show.Value()),
                       Text(LevelViewportShowToolTip));
    bar.AddComboButton(Text(), LevelViewportPerformanceIcon, Move(performance.Value()),
                       Text(LevelViewportPerformanceToolTip));
    bar.AddComboButton(Text(), LevelViewportSettingsIcon, Move(settings.Value()),
                       Text(LevelViewportSettingsToolTip));
    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillCamera(ui::MenuBuilder& menu,
                                              LevelViewportPanel& panel) noexcept {
    menu.BeginSection(Text(LevelViewportPerspectiveHeading));
    AddLevelViewportCommand(menu, panel, EditorViewportPerspectiveCommand,
                            ui::MenuCheckKind::Radio);
    menu.BeginSection(Text(LevelViewportOrthographicHeading));
    // UE 순서: Top·Bottom·Left·Right·Front·Back.
    constexpr Guid orthographic[] = {EditorViewportTopCommand,   EditorViewportBottomCommand,
                                     EditorViewportLeftCommand,  EditorViewportRightCommand,
                                     EditorViewportFrontCommand, EditorViewportBackCommand};
    for (const Guid id : orthographic) {
        AddLevelViewportCommand(menu, panel, id, ui::MenuCheckKind::Radio);
    }

    LevelViewportPanel* target = &panel;
    EditorViewportNavigation& navigation = panel.Viewport().Navigation();
    auto speed = MakeLevelViewportSpin(
        allocator_, panel.Shaper(), ui::NumericKind::Float, navigation.CameraSpeed(),
        EditorViewportMinCameraSpeed, EditorViewportMaxCameraSpeed,
        Delegate<void(double)>::CreateLambda([target](double value) noexcept {
            // 범위는 숫자 칸이 지킨다 — 거부는 계약 위반이라 알린다.
            if (auto set =
                    target->Viewport().Navigation().SetCameraSpeed(static_cast<float>(value));
                !set) {
                Log::Warning(LogLevelEditor, "The camera speed could not be changed ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }));
    if (!speed) {
        return Result<void>::Failure(speed.Error());
    }

    Result<void> ready = speed.Value()->SetSliderRange(LevelViewportCameraSpeedSliderMin,
                                                       LevelViewportCameraSpeedSliderMax);
    if (ready) {
        ready = speed.Value()->SetSliderExponent(LevelViewportCameraSpeedExponent);
    }

    if (!ready) {
        return ready;
    }

    menu.BeginSection(Text(LevelViewportMovementHeading));
    menu.AddWidget(Text(LevelViewportCameraSpeedLabel), speed.Value());
    AddLevelViewportCommand(menu, panel, EditorViewportFrameSelectedCommand,
                            ui::MenuCheckKind::None);
    // 화각은 원근에서만 보인다(UE PopulateCameraMenu — CameraFOV Visibility = IsPerspective).
    // 메뉴는 열 때마다 다시 채우므로 보기 종류를 바꾸면 따라간다.
    if (!navigation.Camera().IsPerspective()) {
        return FillExposure(menu, panel);
    }

    auto fov = MakeLevelViewportSpin(
        allocator_, panel.Shaper(), ui::NumericKind::Double, navigation.Camera().fovDegrees,
        EditorViewportMinFov, EditorViewportMaxFov,
        Delegate<void(double)>::CreateLambda([target](double value) noexcept {
            if (auto set = target->Viewport().SetFieldOfView(value); !set) {
                Log::Warning(LogLevelEditor, "The field of view could not be changed ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }));
    if (!fov) {
        return Result<void>::Failure(fov.Error());
    }

    menu.BeginSection(Text(LevelViewportViewHeading));
    menu.AddWidget(Text(LevelViewportFovLabel), fov.Value());
    return FillExposure(menu, panel);
}

Result<void> LevelViewportToolbar::FillExposure(ui::MenuBuilder& menu,
                                                LevelViewportPanel& panel) noexcept {
    LevelViewportPanel* target = &panel;
    const EditorViewportExposure& exposure = panel.Viewport().Exposure();
    auto ev100 = MakeLevelViewportSpin(
        allocator_, panel.Shaper(), ui::NumericKind::Float, exposure.ev100,
        EditorViewportMinFixedEv100, EditorViewportMaxFixedEv100,
        Delegate<void(double)>::CreateLambda([target](double value) noexcept {
            // 값을 바꾸면 고정으로 간다(UE OnFixedEV100ValueChanged).
            target->SetExposure({.fixed = true, .ev100 = static_cast<float>(value)});
        }));
    if (!ev100) {
        return Result<void>::Failure(ev100.Error());
    }

    // 저장은 확정마다다(끌기 중 값마다 사용자 파일을 쓰지 않는다).
    ev100.Value()->SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [target](double, ui::SpinCommitReason) noexcept { target->SaveViewportSettings(); }));
    // 게임 설정이면 값을 고칠 수 없다(UE IsFixedEV100Enabled). 메뉴는 열 때마다 다시 채운다.
    ev100.Value()->SetEnabled(exposure.fixed);
    if (auto tip = ui::SetTextToolTip(*ev100.Value(), allocator_, panel.Shaper(),
                                      Text(LevelViewportEv100ToolTip));
        !tip) {
        return tip;
    }

    menu.BeginSection(Text(LevelViewportExposureHeading));
    AddLevelViewportCommand(menu, panel, EditorViewportToggleGameExposureCommand,
                            ui::MenuCheckKind::Check);
    menu.AddWidget(Text(LevelViewportEv100Label), ev100.Value());
    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillViewModes(ui::MenuBuilder& menu,
                                                 LevelViewportPanel& panel) noexcept {
    menu.BeginSection(Text(LevelViewportViewModeHeading));
    for (const EditorViewportViewModeCommand& command : EditorViewportViewModeCommands) {
        AddLevelViewportCommand(menu, panel, command.id, ui::MenuCheckKind::Radio);
    }

    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillShow(ui::MenuBuilder& menu,
                                            LevelViewportPanel& panel) noexcept {
    // 지금은 Grid 하나다(37.14절 5 — 다른 show flag는 렌더러에 생길 때 더한다).
    menu.BeginSection(Text(LevelViewportCommonShowFlagsHeading));
    AddLevelViewportCommand(menu, panel, EditorViewportToggleGridCommand, ui::MenuCheckKind::Check);
    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillPerformance(ui::MenuBuilder& menu,
                                                   LevelViewportPanel& panel) noexcept {
    menu.BeginSection(Text(LevelViewportViewportHeading));
    AddLevelViewportCommand(menu, panel, EditorViewportToggleRealtimeCommand,
                            ui::MenuCheckKind::Check);
    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillSettings(ui::MenuBuilder& menu,
                                                LevelViewportPanel& panel) noexcept {
    LevelViewportPanel* target = &panel;
    auto scroll = MakeLevelViewportSpin(
        allocator_, panel.Shaper(), ui::NumericKind::Int32,
        static_cast<double>(panel.Viewport().Navigation().MouseScrollCameraSpeed()),
        static_cast<double>(EditorViewportMinScrollSpeed),
        static_cast<double>(EditorViewportMaxScrollSpeed),
        Delegate<void(double)>::CreateLambda([target](double value) noexcept {
            if (auto set = target->Viewport().Navigation().SetMouseScrollCameraSpeed(
                    static_cast<uint32>(value));
                !set) {
                Log::Warning(LogLevelEditor,
                             "The mouse scroll camera speed could not be changed ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }));
    if (!scroll) {
        return Result<void>::Failure(scroll.Error());
    }

    menu.BeginSection(Text(LevelViewportViewportHeading));
    menu.AddWidget(Text(LevelViewportScrollSpeedLabel), scroll.Value());
    return Result<void>::Success();
}

Result<ui::MenuFill> LevelViewportToolbar::MakeFill(
    LevelViewportPanel& panel,
    Result<void> (LevelViewportToolbar::*fill)(ui::MenuBuilder&,
                                               LevelViewportPanel&) noexcept) noexcept {
    LevelViewportToolbar* self = this;
    LevelViewportPanel* target = &panel;
    // 객체·패널·멤버 함수 포인터(8 + 8 + 최대 16 byte)는 inline 한도(48) 안이다.
    return Result<ui::MenuFill>::Success(
        ui::MenuFill::CreateLambda([self, target, fill](ui::MenuBuilder& menu) noexcept {
            return (self->*fill)(menu, *target);
        }));
}

} // namespace rocks::editor
