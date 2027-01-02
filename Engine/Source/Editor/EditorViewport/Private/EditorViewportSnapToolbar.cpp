#include "ViewportToolbarParts.h"

#include <Core/Text/String.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <EditorViewport/EditorViewportToolbar.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Numeric/NumericFormat.h>
#include <UiFramework/Popups/TextToolTip.h>

// viewport 툴바의 Snapping 묶음이다(Docs/Design/RocksStrata 42.11절 2 — UE CreateSnappingSubmenu와
// 레벨 viewport의 CreateActorSnapCheckboxMenu).
namespace rocks::editor {

namespace {

constexpr ui::VectorImageKey SnapIcon = ui::VectorImageKey::FromPath("Viewport/Snap");
constexpr ui::VectorImageKey SurfaceIcon = ui::VectorImageKey::FromPath("Viewport/SurfaceSnap");
constexpr ui::VectorImageKey SurfaceRotateIcon =
    ui::VectorImageKey::FromPath("Viewport/SurfaceSnapRotateToNormal");
constexpr ui::VectorImageKey LocationIcon = ui::VectorImageKey::FromPath("Viewport/SnapLocation");
constexpr ui::VectorImageKey RotationIcon = ui::VectorImageKey::FromPath("Viewport/SnapRotation");
constexpr ui::VectorImageKey ScaleIcon = ui::VectorImageKey::FromPath("Viewport/SnapScale");
constexpr ui::VectorImageKey ActorIcon = ui::VectorImageKey::FromPath("Viewport/SnapActor");
constexpr ui::VectorImageKey SocketIcon = ui::VectorImageKey::FromPath("Viewport/SnapSocket");
constexpr ui::VectorImageKey VertexIcon = ui::VectorImageKey::FromPath("Viewport/SnapVertex");
constexpr ui::VectorImageKey GizmoScaleIcon = ui::VectorImageKey::FromPath("Viewport/GizmoScale");
constexpr ui::VectorImageKey PreserveScaleIcon =
    ui::VectorImageKey::FromPath("Viewport/PreserveScale");

constexpr TextLiteral SnappingLabel = Loc("EditorViewport.Toolbar.Snapping", "Snapping");
constexpr TextLiteral SnappingToolTip =
    Loc("EditorViewport.Toolbar.SnappingToolTip", "Viewport-related snapping settings");
constexpr TextLiteral SurfaceLabel = Loc("EditorViewport.Toolbar.SurfaceSnap", "Surface");
constexpr TextLiteral SurfaceHeading =
    Loc("EditorViewport.Toolbar.SurfaceSnapping", "Surface Snapping");
constexpr TextLiteral SurfaceOffsetLabel =
    Loc("EditorViewport.Toolbar.SurfaceOffset", "Surface Offset");
constexpr TextLiteral SurfaceOffsetToolTip =
    Loc("EditorViewport.Toolbar.SurfaceOffsetToolTip",
        "The amount of offset to apply when snapping to surfaces");
constexpr TextLiteral LocationLabel = Loc("EditorViewport.Toolbar.LocationSnap", "Location");
constexpr TextLiteral RotationLabel = Loc("EditorViewport.Toolbar.RotationSnap", "Rotation");
constexpr TextLiteral ScaleLabel = Loc("EditorViewport.Toolbar.ScaleSnap", "Scale");
constexpr TextLiteral SizesHeading = Loc("EditorViewport.Toolbar.SnapSizes", "Snap Sizes");
constexpr TextLiteral CommonAnglesHeading =
    Loc("EditorViewport.Toolbar.RotationIncrement", "Rotation Increment");
constexpr TextLiteral DivisionAnglesHeading =
    Loc("EditorViewport.Toolbar.RotationDivisions", "Divisions of 360°");
constexpr TextLiteral NumberText = Loc("EditorViewport.Toolbar.SnapSize", "{Size, number}");
constexpr TextLiteral AngleText = Loc("EditorViewport.Toolbar.SnapAngle", "{Angle, number}°");
constexpr TextLiteral LocationSizeToolTip =
    Loc("EditorViewport.Toolbar.LocationSizeToolTip", "Sets grid size to {Size}");
constexpr TextLiteral AngleToolTip =
    Loc("EditorViewport.Toolbar.RotationAngleToolTip", "Sets rotation grid angle to {Angle}");
constexpr TextLiteral ScaleSizeToolTip =
    Loc("EditorViewport.Toolbar.ScaleSizeToolTip", "Snaps scale values to increments of {Size}");
constexpr TextLiteral ActorLabel = Loc("EditorViewport.Toolbar.ActorSnap", "Actor");
constexpr TextLiteral ActorHeading = Loc("EditorViewport.Toolbar.ActorSnapping", "Actor Snapping");
constexpr TextLiteral ActorDistanceLabel =
    Loc("EditorViewport.Toolbar.ActorSnapDistance", "Snap Distance");
constexpr TextLiteral SocketLabel = Loc("EditorViewport.Toolbar.SocketSnap", "Socket");
constexpr TextLiteral VertexLabel = Loc("EditorViewport.Toolbar.VertexSnap", "Vertex");
constexpr TextLiteral GizmoScaleLabel = Loc("EditorViewport.Toolbar.GizmoScale", "Gizmo Scale");
constexpr TextLiteral PreserveScaleLabel =
    Loc("EditorViewport.Toolbar.PreserveNonUniformScale", "Preserve Non-Uniform Scale");
constexpr TextLiteral PreserveScaleToolTip =
    Loc("EditorViewport.Toolbar.PreserveNonUniformScaleToolTip",
        "When this option is checked, scaling objects that have a non-uniform scale will preserve "
        "the ratios between each axis, snapping the axis with the largest value.");

// 표면 띄움 칸의 범위다(UE HALF_WORLD_MAX와 MaxSliderValue).
constexpr double SurfaceOffsetMaximum = 4398046511104.0;
constexpr double SurfaceOffsetSliderMaximum = 1000.0;
constexpr int32 SurfaceOffsetDigits = 2;
constexpr int32 ActorDistanceDigits = 1;
// 크기 격자의 최대 소수 자리다(UE NumberFormattingOptions.MaximumFractionalDigits).
constexpr int32 ScaleDigits = 5;

Text SizeText(float size) noexcept {
    return Text::Format(Text(NumberText), {{"Size", size}});
}

Text AngleTextOf(float angle) noexcept {
    return Text::Format(Text(AngleText), {{"Angle", angle}});
}

Text ScaleText(float scale, Allocator& allocator) noexcept {
    String text(allocator);
    const ui::NumericFormatOptions options{.minFractionalDigits = 0,
                                           .maxFractionalDigits = ScaleDigits};
    return ui::FormatNumber(scale, options, text) ? Text::FromValue(text.View()) : Text();
}

// 끄는 동안은 메모리에만 두고, 확정하면 저장하는 칸을 만든다.
Result<SharedPtr<ui::SpinBox>> MakeSnapSpin(Allocator& allocator,
                                            const EditorViewportToolbarTarget& target, double value,
                                            double minimum, double maximum,
                                            Delegate<void(double)>&& onChanged) noexcept {
    auto made = detail::MakeViewportSpin(allocator, target.shaper, ui::NumericKind::Float, value,
                                         minimum, maximum, Move(onChanged));
    if (made) {
        EditorViewportSnapping* snapping = target.snapping;
        made.Value()->SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
            [snapping](double, ui::SpinCommitReason) noexcept { (void)snapping->SaveNow(); }));
    }

    return made;
}

Result<void> FillSurface(ui::MenuBuilder& menu, Allocator& allocator,
                         const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportSnapping* snapping = target.snapping;
    auto offset =
        MakeSnapSpin(allocator, target, snapping->Values().surfaceOffset, 0.0, SurfaceOffsetMaximum,
                     Delegate<void(double)>::CreateLambda([snapping](double value) noexcept {
                         (void)snapping->SetSurfaceOffset(static_cast<float>(value),
                                                          EditorViewportSnapSave::Keep);
                     }));
    if (!offset) {
        return Result<void>::Failure(offset.Error());
    }

    Result<void> ready = offset.Value()->SetSliderRange(0.0, SurfaceOffsetSliderMaximum);
    if (ready) {
        ready = offset.Value()->SetFractionalDigits(0, SurfaceOffsetDigits);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*offset.Value(), allocator, target.shaper,
                                   Text(SurfaceOffsetToolTip));
    }

    if (!ready) {
        return ready;
    }

    menu.BeginSection(Text(SurfaceHeading));
    menu.AddCommand(EditorViewportRotateToSurfaceNormalCommand, *target.commands,
                    ui::MenuCheckKind::Check, SurfaceRotateIcon);
    menu.AddWidget(Text(SurfaceOffsetLabel), offset.Value());
    return Result<void>::Success();
}

Result<void> FillLocation(ui::MenuBuilder& menu, Allocator&,
                          const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportSnapping* snapping = target.snapping;
    menu.BeginSection(Text(SizesHeading));
    const Span<const float> sizes = snapping->LocationGrids();
    for (usize index = 0; index < sizes.Size(); ++index) {
        const auto chosen = static_cast<int32>(index);
        Text label = SizeText(sizes[index]);
        menu.AddEntry(label,
                      {.execute = Delegate<void()>::CreateLambda([snapping, chosen]() noexcept {
                           (void)snapping->SetLocationGridIndex(chosen);
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([snapping, chosen]() noexcept {
                           return snapping->LocationGridIndex() == chosen;
                       }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = Text::Format(Text(LocationSizeToolTip), {{"Size", label}})});
    }

    return Result<void>::Success();
}

ui::MenuFill MakeAngles(EditorViewportSnapping* snapping, EditorViewportRotationGridMode mode,
                        const TextLiteral& heading) noexcept {
    const TextLiteral* title = &heading;
    return ui::MenuFill::CreateLambda([snapping, mode, title](ui::MenuBuilder& menu) noexcept {
        menu.BeginSection(Text(*title));
        const Span<const float> angles = snapping->RotationGrids(mode);
        for (usize index = 0; index < angles.Size(); ++index) {
            const auto chosen = static_cast<int32>(index);
            Text label = AngleTextOf(angles[index]);
            menu.AddEntry(
                label,
                {.execute = Delegate<void()>::CreateLambda([snapping, mode, chosen]() noexcept {
                     (void)snapping->SetRotationGridIndex(mode, chosen);
                 }),
                 .isChecked = Delegate<bool()>::CreateLambda([snapping, mode, chosen]() noexcept {
                     return snapping->Values().rotationGridMode == mode &&
                            snapping->RotationGridIndex() == chosen;
                 }),
                 .check = ui::MenuCheckKind::Radio,
                 .toolTip = Text::Format(Text(AngleToolTip), {{"Angle", label}})});
        }

        return Result<void>::Success();
    });
}

Result<void> FillRotation(ui::MenuBuilder& menu, Allocator&,
                          const EditorViewportToolbarTarget& target) noexcept {
    const ui::MenuFill columns[] = {
        MakeAngles(target.snapping, EditorViewportRotationGridMode::Common, CommonAnglesHeading),
        MakeAngles(target.snapping, EditorViewportRotationGridMode::DivisionsOf360,
                   DivisionAnglesHeading)};
    menu.AddColumns(columns);
    return Result<void>::Success();
}

Result<void> FillScale(ui::MenuBuilder& menu, Allocator& allocator,
                       const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportSnapping* snapping = target.snapping;
    menu.BeginSection(Text(SizesHeading));
    const Span<const float> sizes = snapping->ScaleGrids();
    for (usize index = 0; index < sizes.Size(); ++index) {
        const auto chosen = static_cast<int32>(index);
        Text label = ScaleText(sizes[index], allocator);
        menu.AddEntry(label,
                      {.execute = Delegate<void()>::CreateLambda([snapping, chosen]() noexcept {
                           (void)snapping->SetScaleGridIndex(chosen);
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([snapping, chosen]() noexcept {
                           return snapping->ScaleGridIndex() == chosen;
                       }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = Text::Format(Text(ScaleSizeToolTip), {{"Size", label}})});
    }

    return Result<void>::Success();
}

Result<void> FillActor(ui::MenuBuilder& menu, Allocator& allocator,
                       const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportSnapping* snapping = target.snapping;
    const bool isOn = snapping->IsOn(EditorViewportSnapKind::Actor);
    // 꺼져 있으면 0으로 보인다(UE GetActorSnapSetting).
    auto distance =
        MakeSnapSpin(allocator, target, isOn ? snapping->Values().actorSnapScale : 0.0, 0.0, 1.0,
                     Delegate<void(double)>::CreateLambda([snapping](double value) noexcept {
                         (void)snapping->SetActorSnapScale(static_cast<float>(value),
                                                           EditorViewportSnapSave::Keep);
                     }));
    if (!distance) {
        return Result<void>::Failure(distance.Error());
    }

    Result<void> ready = distance.Value()->SetFractionalDigits(0, ActorDistanceDigits);
    if (ready) {
        ready = ui::SetTextToolTip(*distance.Value(), allocator, target.shaper,
                                   Text(SurfaceOffsetToolTip));
    }

    if (!ready) {
        return ready;
    }

    distance.Value()->SetEnabled(isOn);
    menu.BeginSection(Text(ActorHeading));
    menu.AddWidget(Text(ActorDistanceLabel), distance.Value());
    return Result<void>::Success();
}

using SnapMenuFill = Result<void> (*)(ui::MenuBuilder&, Allocator&,
                                      const EditorViewportToolbarTarget&) noexcept;

ui::MenuFill MakeSnapMenu(Allocator& allocator, const EditorViewportToolbarTarget& target,
                          SnapMenuFill fill) noexcept {
    Allocator* memory = &allocator;
    const EditorViewportToolbarTarget* shown = &target;
    return ui::MenuFill::CreateLambda([memory, shown, fill](ui::MenuBuilder& menu) noexcept {
        return fill(menu, *memory, *shown);
    });
}

ui::VectorImageKey SurfaceIconOf(const EditorViewportSnapping& snapping) noexcept {
    return snapping.Values().rotateToSurface ? SurfaceRotateIcon : SurfaceIcon;
}

Result<void> FillSnapping(ui::MenuBuilder& menu, Allocator& allocator,
                          const EditorViewportToolbarTarget& target) noexcept {
    const ui::CommandList& commands = *target.commands;
    menu.BeginSection(Text(SnappingLabel));
    menu.AddCommandSubMenu(EditorViewportSurfaceSnappingCommand, commands,
                           MakeSnapMenu(allocator, target, &FillSurface), ui::MenuCheckKind::Check,
                           SurfaceIconOf(*target.snapping), Text(SurfaceLabel));
    menu.AddCommandSubMenu(EditorViewportLocationGridSnapCommand, commands,
                           MakeSnapMenu(allocator, target, &FillLocation), ui::MenuCheckKind::Check,
                           LocationIcon, Text(LocationLabel));
    menu.AddCommandSubMenu(EditorViewportRotationGridSnapCommand, commands,
                           MakeSnapMenu(allocator, target, &FillRotation), ui::MenuCheckKind::Check,
                           RotationIcon, Text(RotationLabel));
    menu.AddCommandSubMenu(EditorViewportScaleGridSnapCommand, commands,
                           MakeSnapMenu(allocator, target, &FillScale), ui::MenuCheckKind::Check,
                           ScaleIcon, Text(ScaleLabel));
    if (commands.IsMapped(EditorViewportActorSnappingCommand)) {
        menu.AddCommandSubMenu(EditorViewportActorSnappingCommand, commands,
                               MakeSnapMenu(allocator, target, &FillActor),
                               ui::MenuCheckKind::Check, ActorIcon, Text(ActorLabel));
    }

    if (commands.IsMapped(EditorViewportSocketSnappingCommand)) {
        menu.AddCommand(EditorViewportSocketSnappingCommand, commands, ui::MenuCheckKind::Check,
                        SocketIcon, Text(SocketLabel));
    }

    if (commands.IsMapped(EditorViewportVertexSnappingCommand)) {
        menu.AddCommand(EditorViewportVertexSnappingCommand, commands, ui::MenuCheckKind::Check,
                        VertexIcon, Text(VertexLabel));
    }

    return Result<void>::Success();
}

void AddSnapSplit(ui::ToolBarBuilder& bar, Allocator& allocator,
                  const EditorViewportToolbarTarget& target, Guid id, const TextLiteral& label,
                  ui::VectorImageKey icon, Delegate<Text()>&& liveLabel, SnapMenuFill fill,
                  Delegate<ui::VectorImageKey()>&& liveIcon = {}) noexcept {
    bar.SetNextBlockStyle(ui::ViewportToolBarRaisedStyleName);
    bar.AddSplitComboButton(id, *target.commands, ui::MenuCheckKind::Check,
                            {.menuLabel = Text(label),
                             .icon = icon,
                             .liveLabel = Move(liveLabel),
                             .liveIcon = Move(liveIcon)},
                            MakeSnapMenu(allocator, target, fill));
}

} // namespace

void AppendEditorViewportSnapping(ui::ToolBarBuilder& bar, Allocator& allocator,
                                  const EditorViewportToolbarTarget& target) noexcept {
    const EditorViewportSnapping* snapping = target.snapping;
    if (snapping == nullptr || target.commands == nullptr ||
        !target.commands->IsMapped(EditorViewportLocationGridSnapCommand)) {
        return;
    }

    bar.SetBlockResize({.priority = EditorViewportSnappingPriority});
    bar.SetNextBlockStyle(ui::ViewportToolBarStyleName);
    bar.AddIconComboButton(Text(SnappingLabel), SnapIcon,
                           MakeSnapMenu(allocator, target, &FillSnapping), Text(SnappingToolTip));
    bar.SetBlockResize({.appearsInOverflow = false});
    Allocator* memory = &allocator;
    AddSnapSplit(bar, allocator, target, EditorViewportSurfaceSnappingCommand, SurfaceLabel,
                 SurfaceIconOf(*snapping), Delegate<Text()>::CreateLambda([snapping]() noexcept {
                     return SizeText(snapping->Values().surfaceOffset);
                 }),
                 &FillSurface, Delegate<ui::VectorImageKey()>::CreateLambda([snapping]() noexcept {
                     return SurfaceIconOf(*snapping);
                 }));
    AddSnapSplit(bar, allocator, target, EditorViewportLocationGridSnapCommand, LocationLabel,
                 LocationIcon, Delegate<Text()>::CreateLambda([snapping]() noexcept {
                     return SizeText(snapping->LocationGrid());
                 }),
                 &FillLocation);
    AddSnapSplit(bar, allocator, target, EditorViewportRotationGridSnapCommand, RotationLabel,
                 RotationIcon, Delegate<Text()>::CreateLambda([snapping]() noexcept {
                     return AngleTextOf(snapping->RotationGrid());
                 }),
                 &FillRotation);
    AddSnapSplit(bar, allocator, target, EditorViewportScaleGridSnapCommand, ScaleLabel, ScaleIcon,
                 Delegate<Text()>::CreateLambda([snapping, memory]() noexcept {
                     return ScaleText(snapping->ScaleGrid(), *memory);
                 }),
                 &FillScale);
    detail::AddRaisedGap(bar, ui::ViewportToolBarStyleName);
}

Result<void> detail::FillGizmoOptions(ui::MenuBuilder& menu, Allocator& allocator,
                                      const EditorViewportToolbarTarget& target) noexcept {
    EditorViewportSnapping* snapping = target.snapping;
    auto scale = MakeSnapSpin(
        allocator, target, snapping->GizmoScale(), EditorViewportGizmoMinScale,
        EditorViewportGizmoMaxScale,
        Delegate<void(double)>::CreateLambda([snapping](double value) noexcept {
            (void)snapping->SetGizmoScale(static_cast<float>(value), EditorViewportSnapSave::Keep);
        }));
    if (!scale) {
        return Result<void>::Failure(scale.Error());
    }

    // 툴팁은 지금 값이다(UE MakeGizmoScaleWidget).
    Allocator* memory = &allocator;
    const SharedPtr<ui::TextShaper>* shaper = &target.shaper;
    if (auto tip = scale.Value()->SetToolTipFactory(
            ui::Element::ToolTipFactory::CreateLambda(
                [memory, shaper, snapping, owner = scale.Value().Get()]() noexcept {
                    return ui::MakeTextToolTip(*owner, *memory, *shaper,
                                               SizeText(snapping->GizmoScale()));
                }),
            Text(GizmoScaleLabel));
        !tip) {
        return tip;
    }

    menu.AddWidget(Text(GizmoScaleLabel), scale.Value(), GizmoScaleIcon);
    menu.AddEntry(Text(PreserveScaleLabel),
                  {.execute = Delegate<void()>::CreateLambda([snapping]() noexcept {
                       (void)snapping->SetPreserveNonUniformScale(
                           !snapping->Values().preserveNonUniformScale);
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda([snapping]() noexcept {
                       return snapping->Values().preserveNonUniformScale;
                   }),
                   .check = ui::MenuCheckKind::Check,
                   .icon = PreserveScaleIcon,
                   .toolTip = Text(PreserveScaleToolTip)});
    return Result<void>::Success();
}

} // namespace rocks::editor
