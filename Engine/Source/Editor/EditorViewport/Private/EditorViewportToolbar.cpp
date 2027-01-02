#include <EditorViewport/EditorViewportToolbar.h>

#include "EditorViewportLog.h"
#include "ViewportToolbarParts.h"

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
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Numeric/NumericFormat.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 편집 viewport 툴바의 공용 콤보다(Docs/Design/RocksStrata 37.12절 6·48.4절 4).
namespace rocks::editor {

using detail::AddRaisedGap;
using detail::MakeViewportSpin;

namespace {

// 콤보 아이콘이다(Engine/Content/Editor/Icons/Viewport/*.svg).
constexpr ui::VectorImageKey EditorViewportCameraIcon =
    ui::VectorImageKey::FromPath("Viewport/Camera");
constexpr ui::VectorImageKey EditorViewportCameraSpeedIcon =
    ui::VectorImageKey::FromPath("Viewport/CameraSpeed");
constexpr ui::VectorImageKey EditorViewportCameraSpeedResetIcon =
    ui::VectorImageKey::FromPath("Viewport/CameraSpeedReset");
constexpr ui::VectorImageKey EditorViewportFrameSelectedIcon =
    ui::VectorImageKey::FromPath("Viewport/FrameSelected");
constexpr ui::VectorImageKey EditorViewportFieldOfViewIcon =
    ui::VectorImageKey::FromPath("Viewport/FieldOfView");
constexpr ui::VectorImageKey EditorViewportExposureIcon =
    ui::VectorImageKey::FromPath("Viewport/Exposure");
constexpr ui::VectorImageKey EditorViewportRealtimeIcon =
    ui::VectorImageKey::FromPath("Viewport/RealtimeReset");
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
// 좌표계 아이콘이다(UE GetIconFromCoordSystem). 순서는 EditorViewportGizmoSpace 값 순서다.
constexpr ui::VectorImageKey EditorViewportGizmoSpaceIcons[] = {
    ui::VectorImageKey::FromPath("Viewport/World"),
    ui::VectorImageKey::FromPath("Viewport/Local"),
    ui::VectorImageKey::FromPath("Viewport/Parent"),
};
static_assert(sizeof(EditorViewportGizmoSpaceIcons) / sizeof(EditorViewportGizmoSpaceIcons[0]) ==
              static_cast<size_t>(EditorViewportGizmoSpace::Parent) + 1);

// Transform 콤보의 글이다(UE CreateTransformsSubmenu).
constexpr TextLiteral EditorViewportTransformLabel =
    Loc("EditorViewport.Toolbar.Transform", "Transform");
constexpr TextLiteral EditorViewportTransformToolTip =
    Loc("EditorViewport.Toolbar.TransformToolTip", "Viewport-related transforms tools");
constexpr TextLiteral EditorViewportTransformHeading =
    Loc("EditorViewport.Toolbar.TransformHeading", "Transform Tools");
constexpr TextLiteral EditorViewportGizmoHeading =
    Loc("EditorViewport.Toolbar.GizmoHeading", "Gizmo");
constexpr TextLiteral EditorViewportSpaceLabel =
    Loc("EditorViewport.Toolbar.CoordinateSystem", "Coordinate System");
constexpr TextLiteral EditorViewportSpaceToolTip =
    Loc("EditorViewport.Toolbar.CoordinateSystemToolTip", "Select between coordinate systems");
constexpr TextLiteral EditorViewportSpaceChordToolTip =
    Loc("EditorViewport.Toolbar.CoordinateSystemChordToolTip",
        "{Space} Coordinates\n Click or press {Chord} to cycle between coordinate systems.");
constexpr TextLiteral EditorViewportSpaceNoChordToolTip =
    Loc("EditorViewport.Toolbar.CoordinateSystemNoChordToolTip",
        "{Space} Coordinates\n Click to cycle between coordinate systems.");
// 콤보 툴팁이다(UE UnrealEdViewportToolbar — Camera·View Modes는 글이 지금 값이다).
constexpr TextLiteral EditorViewportCameraToolTip =
    Loc("EditorViewport.Toolbar.CameraToolTip", "Camera options");
constexpr TextLiteral EditorViewportViewModesToolTip =
    Loc("EditorViewport.Toolbar.ViewModesToolTip", "View mode settings for the current viewport.");
constexpr TextLiteral EditorViewportShowMenuLabel = Loc("EditorViewport.Toolbar.Show", "Show");
constexpr TextLiteral EditorViewportShowToolTip =
    Loc("EditorViewport.Toolbar.ShowToolTip", "Show flags related to the current viewport");
constexpr TextLiteral EditorViewportPerformanceLabel =
    Loc("EditorViewport.Toolbar.Performance", "Performance & Scalability");
constexpr TextLiteral EditorViewportPerformanceToolTip =
    Loc("EditorViewport.Toolbar.PerformanceToolTip",
        "Performance and scalability tools tied to this viewport.");
constexpr TextLiteral EditorViewportSettingsLabel =
    Loc("EditorViewport.Toolbar.Settings", "Settings");
constexpr TextLiteral EditorViewportSettingsToolTip =
    Loc("EditorViewport.Toolbar.SettingsToolTip", "Viewport-related settings");

// 메뉴 묶음 제목이다(UE PopulateCameraMenu·PopulateViewModesMenu).
constexpr TextLiteral EditorViewportPerspectiveHeading =
    Loc("EditorViewport.Toolbar.PerspectiveHeading", "Perspective");
constexpr TextLiteral EditorViewportOrthographicHeading =
    Loc("EditorViewport.Toolbar.OrthographicHeading", "Orthographic");
constexpr TextLiteral EditorViewportMovementHeading =
    Loc("EditorViewport.Toolbar.MovementHeading", "Movement");
constexpr TextLiteral EditorViewportCameraMovementLabel =
    Loc("EditorViewport.Toolbar.CameraMovement", "Camera Movement");
constexpr TextLiteral EditorViewportCameraMovementToolTip =
    Loc("EditorViewport.Toolbar.CameraMovementToolTip", "Camera movement options");
constexpr TextLiteral EditorViewportViewHeading = Loc("EditorViewport.Toolbar.ViewHeading", "View");
constexpr TextLiteral EditorViewportExposureHeading =
    Loc("EditorViewport.Toolbar.ExposureHeading", "Exposure");
constexpr TextLiteral EditorViewportViewModeHeading =
    Loc("EditorViewport.Toolbar.ViewModeHeading", "View Mode");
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
constexpr TextLiteral EditorViewportControlsHeading =
    Loc("EditorViewport.Toolbar.ControlsHeading", "Controls");

// 숫자 칸 글이다(UE CreateCameraSpeedMenu·CreateFOVMenu·MouseScrollCameraSpeed).
constexpr TextLiteral EditorViewportCameraSpeedLabel =
    Loc("EditorViewport.Toolbar.CameraSpeed", "Camera Speed");
constexpr TextLiteral EditorViewportCameraSpeedToolTip =
    Loc("EditorViewport.Toolbar.CameraSpeedToolTip",
        "Set the camera speed.\nShortcut: Hold either mouse button and use the scroll wheel.");
constexpr TextLiteral EditorViewportCameraSpeedValueLabel =
    Loc("EditorViewport.Toolbar.CameraSpeedValue", "Speed");
constexpr TextLiteral EditorViewportCameraSpeedValueToolTip =
    Loc("EditorViewport.Toolbar.CameraSpeedValueToolTip",
        "The speed of the camera when moving around using the keyboard (WASD).");
constexpr TextLiteral EditorViewportCameraSpeedNote =
    Loc("EditorViewport.Toolbar.CameraSpeedNote",
        "Hold either mouse button and use the scroll wheel to adjust the speed on the fly.");
constexpr TextLiteral EditorViewportResetSpeedToolTip =
    Loc("EditorViewport.Toolbar.ResetCameraSpeedToolTip",
        "Camera speed is extremely low. This might cause imperceptible camera movements.\nClick to "
        "reset camera speed to its default.");
// 실시간이 꺼졌을 때의 경고다(UE CreateToggleRealtimeEntry).
constexpr TextLiteral EditorViewportRealtimeLabel =
    Loc("EditorViewport.Toolbar.RealtimeViewport", "Realtime Viewport");
constexpr TextLiteral EditorViewportRealtimeOffToolTip =
    Loc("EditorViewport.Toolbar.RealtimeOffToolTip",
        "Warning: This viewport is not updating in realtime. Click to turn on realtime mode.");
constexpr TextLiteral EditorViewportFovLabel =
    Loc("EditorViewport.Toolbar.FieldOfView", "Field of View");
constexpr TextLiteral EditorViewportFovToolTip =
    Loc("EditorViewport.Toolbar.FieldOfViewToolTip",
        "Sets the field of view of the viewport's camera.");
// 고정 노출 칸이다(UE AddExposureSection·BuildFixedEV100Menu).
constexpr TextLiteral EditorViewportEv100Label = Loc("EditorViewport.Toolbar.FixedEV100", "EV100");
constexpr TextLiteral EditorViewportEv100ToolTip =
    Loc("EditorViewport.Toolbar.FixedEV100ToolTip",
        "Sets the exposure value of the camera using the specified EV100. Exposure = 1 / (1.2 * "
        "2^EV100)");
constexpr TextLiteral EditorViewportScrollSpeedLabel =
    Loc("EditorViewport.Toolbar.MouseScrollCameraSpeed", "Mouse Scroll Zoom Speed");

// 이 속도 아래면 되돌리는 경고 단추를 낸다(UE LowSpeedWarningThreshold).
constexpr float EditorViewportLowCameraSpeed = 0.01f;
// 카메라 속도 메뉴의 여백이다(UE CreateCameraSpeedWidget — 속도 줄과 그 아래 설명).
constexpr Vec4 EditorViewportSpeedRowMargin{24.0f, 0.0f, 4.0f, 0.0f};
constexpr Vec4 EditorViewportSpeedLabelMargin{0.0f, 0.0f, 4.0f, 0.0f};
constexpr Vec4 EditorViewportSpeedValueMargin{4.0f, 0.0f, 4.0f, 0.0f};
constexpr Vec4 EditorViewportSpeedNoteMargin{24.0f, 4.0f, 8.0f, 4.0f};
constexpr float EditorViewportSpeedNoteWidth = 260.0f;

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
    menu.AddWidget(Text(EditorViewportEv100Label), ev100.Value(), EditorViewportExposureIcon);
    return Result<void>::Success();
}

using ViewportMenuFill = Result<void> (*)(ui::MenuBuilder&, Allocator&,
                                          const EditorViewportToolbarTarget&) noexcept;

// allocator·target을 쥐고 fill을 부르는 콤보 메뉴 채우기를 만든다.
ui::MenuFill MakeViewportMenu(Allocator& allocator, const EditorViewportToolbarTarget& target,
                              ViewportMenuFill fill) noexcept {
    Allocator* memory = &allocator;
    const EditorViewportToolbarTarget* shown = &target;
    return ui::MenuFill::CreateLambda([memory, shown, fill](ui::MenuBuilder& menu) noexcept {
        return fill(menu, *memory, *shown);
    });
}

// 속도 칸의 소수 자리다(UE CreateCameraSpeedWidget MaxFractionalDigits).
int32 CameraSpeedDigits(double speed) noexcept {
    if (speed > 10.0) {
        return 0;
    }

    if (speed > 1.0) {
        return 1;
    }

    return speed > 0.1 ? 2 : 3;
}

// 펼친 속도 콤보의 글이다(UE GetCameraSpeedLabel).
Text CameraSpeedText(const EditorViewportView& view, Allocator& allocator) noexcept {
    const float speed = view.Navigation().CameraSpeed();
    String text(allocator);
    const ui::NumericFormatOptions options{.minFractionalDigits = 0,
                                           .maxFractionalDigits = speed > 1.0f ? 1 : 3};
    return ui::FormatNumber(speed, options, text) ? Text::FromValue(text.View()) : Text();
}

void SetCameraSpeed(EditorViewportView& view, float speed) noexcept {
    // 범위는 숫자 칸이 지킨다 — 거부는 계약 위반이라 알린다.
    if (auto set = view.Navigation().SetCameraSpeed(speed); !set) {
        Log::Warning(LogEditorViewport, "The camera speed could not be changed ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

Result<SharedPtr<ui::SpinBox>>
MakeCameraSpeedSpin(Allocator& allocator, const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportView* view = target.view;
    const float speed = view->Navigation().CameraSpeed();
    auto made = MakeViewportSpin(allocator, target.shaper, ui::NumericKind::Float, speed,
                                 EditorViewportMinCameraSpeed, EditorViewportMaxCameraSpeed, {});
    if (!made) {
        return made;
    }

    ui::SpinBox& spin = *made.Value();
    Result<void> ready =
        spin.SetSliderRange(EditorViewportCameraSpeedSliderMin, EditorViewportCameraSpeedSliderMax);
    if (ready) {
        ready = spin.SetSliderExponent(EditorViewportCameraSpeedExponent);
    }

    if (ready) {
        ready = spin.SetFractionalDigits(0, CameraSpeedDigits(speed));
    }

    if (ready) {
        ready = ui::SetTextToolTip(spin, allocator, target.shaper,
                                   Text(EditorViewportCameraSpeedValueToolTip));
    }

    if (!ready) {
        return Result<SharedPtr<ui::SpinBox>>::Failure(ready.Error());
    }

    // 칸이 이 함수를 쥐므로 가리키는 칸은 함수보다 오래 산다.
    spin.SetOnChanged(
        Delegate<void(double)>::CreateLambda([view, box = &spin](double value) noexcept {
            SetCameraSpeed(*view, static_cast<float>(value));
            (void)box->SetFractionalDigits(0, CameraSpeedDigits(value));
        }));
    return made;
}

constexpr ui::StackSlot SpeedSlot(const Vec4& margin) noexcept {
    return {.before = margin.x,
            .after = margin.z,
            .crossBefore = margin.y,
            .crossAfter = margin.w,
            .alignment = ui::StackAlignment::Center};
}

// Camera > Camera Speed다(UE CreateCameraSpeedMenu — 속도 줄과 그 아래의 설명).
Result<void> FillCameraSpeed(ui::MenuBuilder& menu, Allocator& allocator,
                             const EditorViewportToolbarTarget& target) noexcept {
    auto spin = MakeCameraSpeedSpin(allocator, target);
    auto name = ui::MakePlainLabel(allocator, target.shaper,
                                   Text(EditorViewportCameraSpeedValueLabel), ui::NormalFontSize);
    auto note = ui::MakePlainLabel(allocator, target.shaper, Text(EditorViewportCameraSpeedNote),
                                   ui::NormalFontSize);
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto rows =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Vertical);
    if (!spin) {
        return Result<void>::Failure(spin.Error());
    }

    if (!name || !note) {
        return Result<void>::Failure(!name ? name.Error() : note.Error());
    }

    if (!row || !rows) {
        return Result<void>::Failure(!row ? row.Error() : rows.Error());
    }

    name.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    note.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    Result<void> built =
        note.Value()->SetWrapping(EditorViewportSpeedNoteWidth, text::TextAlignment::Left);
    if (built) {
        built = row.Value()->TryAddSlot(name.Value(), SpeedSlot(EditorViewportSpeedLabelMargin));
    }

    if (built) {
        ui::StackSlot value = SpeedSlot(EditorViewportSpeedValueMargin);
        value.rule = ui::StackSizeRule::Fill;
        built = row.Value()->TryAddSlot(spin.Value(), value);
    }

    // 세로 쌓기의 주축은 위아래다.
    const Vec4& above = EditorViewportSpeedRowMargin;
    const Vec4& below = EditorViewportSpeedNoteMargin;
    if (built) {
        built = rows.Value()->TryAddSlot(
            row.Value(),
            {.before = above.y, .after = above.w, .crossBefore = above.x, .crossAfter = above.z});
    }

    if (built) {
        built = rows.Value()->TryAddSlot(
            note.Value(),
            {.before = below.y, .after = below.w, .crossBefore = below.x, .crossAfter = below.z});
    }

    if (!built) {
        return built;
    }

    menu.BeginSection(Text(EditorViewportCameraSpeedLabel));
    menu.AddWidget(Text(), rows.Value());
    return Result<void>::Success();
}

// 카메라 속도와 Frame Selected다. 속도는 원근에서만 보인다(UE CreateCameraSpeedMenu의 Visibility).
Result<void> FillCameraMovement(ui::MenuBuilder& menu, Allocator& allocator,
                                const EditorViewportToolbarTarget& target) noexcept {
    if (target.view->Navigation().Camera().IsPerspective()) {
        menu.AddSubMenu(Text(EditorViewportCameraSpeedLabel),
                        MakeViewportMenu(allocator, target, &FillCameraSpeed),
                        {.icon = EditorViewportCameraSpeedIcon,
                         .toolTip = Text(EditorViewportCameraSpeedToolTip)});
    }

    if (target.commands != nullptr &&
        target.commands->IsMapped(EditorViewportFrameSelectedCommand)) {
        menu.AddCommand(EditorViewportFrameSelectedCommand, *target.commands,
                        ui::MenuCheckKind::None, EditorViewportFrameSelectedIcon);
    }

    return Result<void>::Success();
}

Result<void> FillCameraMovementMenu(ui::MenuBuilder& menu, Allocator& allocator,
                                    const EditorViewportToolbarTarget& target) noexcept {
    menu.BeginSection(Text(EditorViewportCameraMovementLabel));
    return FillCameraMovement(menu, allocator, target);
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
    const EditorViewportNavigation& navigation = view->Navigation();
    menu.BeginSection(Text(EditorViewportMovementHeading));
    if (target.cameraMovementMenu) {
        menu.AddSubMenu(Text(EditorViewportCameraMovementLabel),
                        MakeViewportMenu(allocator, target, &FillCameraMovementMenu),
                        {.icon = EditorViewportCameraIcon,
                         .toolTip = Text(EditorViewportCameraMovementToolTip)});
    } else if (auto filled = FillCameraMovement(menu, allocator, target); !filled) {
        return filled;
    }

    // 화각은 원근에서만 보인다(UE CameraFOV의 Visibility).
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

    if (auto tip = ui::SetTextToolTip(*fov.Value(), allocator, target.shaper,
                                      Text(EditorViewportFovToolTip));
        !tip) {
        return tip;
    }

    menu.BeginSection(Text(EditorViewportViewHeading));
    menu.AddWidget(Text(EditorViewportFovLabel), fov.Value(), EditorViewportFieldOfViewIcon);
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

    // 시각화도 View Mode 묶음에 이어진다(UE PopulateViewModesMenu).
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
    if (const ui::CommandList* commands = target.commands;
        commands != nullptr && commands->IsMapped(EditorViewportToggleRealtimeCommand)) {
        menu.AddCommand(EditorViewportToggleRealtimeCommand, *commands, ui::MenuCheckKind::Check,
                        EditorViewportRealtimeIcon, Text(EditorViewportRealtimeLabel));
    }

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

    menu.BeginSection(Text(EditorViewportControlsHeading));
    menu.AddWidget(Text(EditorViewportScrollSpeedLabel), scroll.Value());
    return Result<void>::Success();
}

// View Modes와 Show 콤보다. 콤보 글과 아이콘은 두 툴바가 같다.
void AddViewModesCombo(ui::ToolBarBuilder& bar, EditorViewportDisplay& display,
                       const ui::CommandList* commands,
                       const EditorViewportToolbarTarget* extension) noexcept {
    EditorViewportDisplay* target = &display;
    bar.SetBlockResize({.priority = EditorViewportMenuPriority});
    bar.AddComboButton(
        ViewModeLabelOf(display), EditorViewportViewModeIcon,
        ui::MenuFill::CreateLambda([target, commands, extension](ui::MenuBuilder& menu) noexcept {
            return FillViewModes(menu, *target, commands, extension);
        }),
        Text(EditorViewportViewModesToolTip));
}

void AddShowCombo(ui::ToolBarBuilder& bar, ui::MenuFill fill) noexcept {
    bar.SetBlockResize({.priority = EditorViewportMenuPriority});
    bar.AddIconComboButton(Text(EditorViewportShowMenuLabel), EditorViewportShowIcon, Move(fill),
                           Text(EditorViewportShowToolTip));
}

// Camera 메뉴에서 꺼낸 속도 콤보와 속도가 매우 낮다는 경고다(UE CreateCameraSpeedMenu).
void AddRaisedCameraSpeed(ui::ToolBarBuilder& bar, Allocator& allocator,
                          const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportView* view = target.view;
    Allocator* memory = &allocator;
    const auto isPerspective = [view]() noexcept {
        return view->Navigation().Camera().IsPerspective();
    };
    bar.SetBlockResize({.appearsInOverflow = false});
    bar.SetNextBlockStyle(ui::ViewportToolBarRaisedStyleName);
    bar.AddComboButton({.menuLabel = Text(EditorViewportCameraSpeedLabel),
                        .icon = EditorViewportCameraSpeedIcon,
                        .toolTip = Text(EditorViewportCameraSpeedToolTip),
                        .liveLabel = Delegate<Text()>::CreateLambda(
                            [view, memory]() noexcept { return CameraSpeedText(*view, *memory); }),
                        .isVisible = Delegate<bool()>::CreateLambda(isPerspective)},
                       MakeViewportMenu(allocator, target, &FillCameraSpeed));
    bar.SetNextBlockStyle(ui::ViewportWarningToolBarRaisedStyleName);
    bar.SetNextBlockVisibility(Delegate<bool()>::CreateLambda([view]() noexcept {
        return view->Navigation().Camera().IsPerspective() &&
               view->Navigation().CameraSpeed() <= EditorViewportLowCameraSpeed;
    }));
    bar.AddButton(Text(), EditorViewportCameraSpeedResetIcon,
                  {.execute = Delegate<void()>::CreateLambda([view]() noexcept {
                       SetCameraSpeed(*view, EditorViewportDefaultCameraSpeed);
                   })},
                  Text(EditorViewportResetSpeedToolTip));
    AddRaisedGap(bar, ui::ViewportToolBarStyleName, Delegate<bool()>::CreateLambda(isPerspective));
}

// 실시간이 꺼졌는가다(UE ShouldShowViewportRealtimeWarning — 고른 값과 덮어쓴 값이 모두
// 꺼짐이고 원근이다).
bool IsRealtimeOff(const EditorViewportView& view) noexcept {
    return !view.ChosenRealtime() && !view.IsRealtime() &&
           view.Navigation().Camera().IsPerspective();
}

// Performance 메뉴에서 꺼낸 경고다. 툴바가 좁아져도 잘리지 않는다.
void AddRealtimeWarning(ui::ToolBarBuilder& bar,
                        const EditorViewportToolbarTarget& target) noexcept {
    const ui::CommandList* commands = target.commands;
    if (commands == nullptr || !commands->IsMapped(EditorViewportToggleRealtimeCommand)) {
        return;
    }

    EditorViewportView* view = target.view;
    const auto isOff = [view]() noexcept { return IsRealtimeOff(*view); };
    bar.SetBlockResize({.allowClipping = false, .appearsInOverflow = false});
    bar.SetNextBlockStyle(ui::ViewportWarningToolBarRaisedStyleName);
    bar.SetNextBlockVisibility(Delegate<bool()>::CreateLambda(isOff));
    bar.AddIconCommand(EditorViewportToggleRealtimeCommand, *commands, ui::MenuCheckKind::Check,
                       EditorViewportRealtimeIcon, Text(EditorViewportRealtimeOffToolTip));
    AddRaisedGap(bar, ui::ViewportToolBarStyleName, Delegate<bool()>::CreateLambda(isOff));
}

// 지금 고른 좌표계의 칸 번호다(어느 것도 체크되지 않았으면 Local — UE).
usize CheckedSpace(const ui::CommandList& commands) noexcept {
    for (const EditorViewportGizmoSpaceCommand& command : EditorViewportGizmoSpaceCommands) {
        if (commands.IsChecked(command.id)) {
            return static_cast<usize>(command.space);
        }
    }

    return static_cast<usize>(EditorViewportGizmoSpace::Local);
}

// 지금 좌표계와 순환 단축키를 말하는 툴팁이다.
Text DescribeSpace(const ui::CommandList& commands) noexcept {
    const Text space(EditorViewportGizmoSpaceCommands[CheckedSpace(commands)].label);
    const ui::CommandInfo* info =
        commands.Definitions().Find(EditorViewportCycleCoordinateSystemCommand);
    const ui::KeyChord chord =
        info != nullptr ? ui::FirstValidChord(commands.Bindings().Chords(*info)) : ui::KeyChord{};
    if (auto key = ui::KeyChordText(chord); key && !key.Value().IsEmpty()) {
        return Text::Format(Text(EditorViewportSpaceChordToolTip),
                            {{"Space", space}, {"Chord", key.Value()}});
    }

    return Text::Format(Text(EditorViewportSpaceNoChordToolTip), {{"Space", space}});
}

ui::MenuFill MakeSpaceMenu(const ui::CommandList& commands) noexcept {
    const ui::CommandList* list = &commands;
    return ui::MenuFill::CreateLambda([list](ui::MenuBuilder& menu) noexcept {
        for (const EditorViewportGizmoSpaceCommand& command : EditorViewportGizmoSpaceCommands) {
            if (list->IsMapped(command.id)) {
                menu.AddCommand(command.id, *list, ui::MenuCheckKind::Radio,
                                EditorViewportGizmoSpaceIcons[static_cast<usize>(command.space)]);
            }
        }

        return Result<void>::Success();
    });
}

Result<void> FillTransform(ui::MenuBuilder& menu, Allocator& allocator,
                           const EditorViewportToolbarTarget& target) noexcept {
    const ui::CommandList& commands = *target.commands;
    menu.BeginSection(Text(EditorViewportTransformHeading));
    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        menu.AddCommand(command.id, commands, ui::MenuCheckKind::Radio,
                        EditorViewportGizmoModeIcons[static_cast<usize>(command.mode)]);
    }

    if (commands.IsMapped(EditorViewportCycleCoordinateSystemCommand)) {
        const ui::CommandList* list = &commands;
        menu.AddSeparator();
        menu.AddSubMenu(Text(EditorViewportSpaceLabel), MakeSpaceMenu(commands),
                        {.icon = EditorViewportGizmoSpaceIcons[CheckedSpace(commands)],
                         .toolTip = Text(EditorViewportSpaceToolTip),
                         .describe = Delegate<Text()>::CreateLambda(
                             [list]() noexcept { return DescribeSpace(*list); })});
    }

    if (target.snapping == nullptr) {
        return Result<void>::Success();
    }

    menu.BeginSection(Text(EditorViewportGizmoHeading));
    return detail::FillGizmoOptions(menu, allocator, target);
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
    bar.SetBlockResize({.priority = EditorViewportMenuPriority});
    bar.AddComboButton(Text(EditorViewportTypeCommandOf(viewport.ViewportType()).label),
                       EditorViewportCameraIcon, MakeViewportMenu(allocator, target, &FillCamera),
                       Text(EditorViewportCameraToolTip));
    AddRaisedCameraSpeed(bar, allocator, target);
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

    bar.SetBlockResize({.priority = EditorViewportMenuPriority});
    bar.AddIconComboButton(Text(EditorViewportPerformanceLabel), EditorViewportPerformanceIcon,
                           MakeViewportMenu(allocator, target, &FillPerformance),
                           Text(EditorViewportPerformanceToolTip));
    AddRealtimeWarning(bar, target);
    return Result<void>::Success();
}

Result<void> AppendEditorViewportSettingsCombo(ui::ToolBarBuilder& bar, Allocator& allocator,
                                               const EditorViewportToolbarTarget& target) noexcept {
    if (target.view == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bar.SetBlockResize({.priority = EditorViewportSettingsPriority});
    bar.AddIconComboButton(Text(EditorViewportSettingsLabel), EditorViewportSettingsIcon,
                           MakeViewportMenu(allocator, target, &FillSettings),
                           Text(EditorViewportSettingsToolTip));
    return Result<void>::Success();
}

void AppendEditorViewportTransform(ui::ToolBarBuilder& bar, Allocator& allocator,
                                   const EditorViewportToolbarTarget& target) noexcept {
    if (target.commands == nullptr) {
        return;
    }

    const ui::CommandList& commands = *target.commands;
    const ui::CommandList* list = &commands;
    Allocator* memory = &allocator;
    const EditorViewportToolbarTarget* shown = &target;
    bar.SetBlockResize({.priority = EditorViewportTransformPriority});
    bar.SetNextBlockStyle(ui::ViewportTransformToolBarStyleName);
    bar.AddIconComboButton(
        Text(EditorViewportTransformLabel), EditorViewportGizmoModeIcons[0],
        ui::MenuFill::CreateLambda([memory, shown](ui::MenuBuilder& menu) noexcept {
            return FillTransform(menu, *memory, *shown);
        }),
        Text(EditorViewportTransformToolTip));
    bar.SetBlockResize({.appearsInOverflow = false});
    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        bar.SetNextBlockStyle(ui::ViewportTransformToolBarRaisedStyleName);
        bar.AddIconCommand(command.id, commands, ui::MenuCheckKind::Radio,
                           EditorViewportGizmoModeIcons[static_cast<usize>(command.mode)]);
    }

    if (commands.IsMapped(EditorViewportCycleCoordinateSystemCommand)) {
        bar.AddSeparator();
        bar.SetNextBlockStyle(ui::ViewportTransformToolBarRaisedStyleName);
        bar.AddSplitComboButton(
            EditorViewportCycleCoordinateSystemCommand, commands, ui::MenuCheckKind::None,
            {.menuLabel = Text(EditorViewportSpaceLabel),
             .icon = EditorViewportGizmoSpaceIcons[CheckedSpace(commands)],
             .toolTip = Text(EditorViewportSpaceToolTip),
             .liveIcon = Delegate<ui::VectorImageKey()>::CreateLambda(
                 [list]() noexcept { return EditorViewportGizmoSpaceIcons[CheckedSpace(*list)]; }),
             .describe = Delegate<Text()>::CreateLambda(
                 [list]() noexcept { return DescribeSpace(*list); })},
            MakeSpaceMenu(commands));
    }

    AddRaisedGap(bar, ui::ViewportTransformToolBarStyleName);
}

} // namespace rocks::editor
