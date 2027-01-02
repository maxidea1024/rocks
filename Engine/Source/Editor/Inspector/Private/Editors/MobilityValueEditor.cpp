#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightComponentBase.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

namespace rocks::editor {

namespace {

// 글은 UE FMobilityCustomization과 같다.
constexpr TextLiteral StaticText = Loc("Inspector.Mobility.Static", "Static");
constexpr TextLiteral StationaryText = Loc("Inspector.Mobility.Stationary", "Stationary");
constexpr TextLiteral MovableText = Loc("Inspector.Mobility.Movable", "Movable");
constexpr TextLiteral StaticToolTip =
    Loc("Inspector.Mobility.Static.ToolTip",
        "A static object can't be changed in game.\n* Allows Baked Lighting\n* Fastest Rendering");
constexpr TextLiteral StationaryToolTip =
    Loc("Inspector.Mobility.Stationary.ToolTip",
        "A stationary object can be changed in game but not moved, and enables cached lighting "
        "methods.\n* Cached Dynamic Shadows");
constexpr TextLiteral MovableToolTip =
    Loc("Inspector.Mobility.Movable.ToolTip",
        "Movable objects can be moved and changed in game.\n* Totally Dynamic\n* Casts a Dynamic "
        "Shadow\n* Slowest Rendering");
constexpr TextLiteral StaticLightToolTip =
    Loc("Inspector.Mobility.StaticLight.ToolTip",
        "A static light can't be changed in game.\n* Fully Baked Lighting\n* Fastest Rendering");
constexpr TextLiteral StationaryLightToolTip =
    Loc("Inspector.Mobility.StationaryLight.ToolTip",
        "A stationary light only bakes its shadowing and bounced lighting from static geometry. "
        "All other lighting is dynamic. It can change color and intensity in game.\n* Can't "
        "Move\n* Allows Partially Baked Lighting\n* Dynamic Shadows from Movable objects");
constexpr TextLiteral MovableLightToolTip =
    Loc("Inspector.Mobility.MovableLight.ToolTip",
        "Movable lights can be moved and changed in game.\n* Totally Dynamic\n* Whole Scene "
        "Dynamic Shadows\n* Slowest Rendering");

// 행의 값이다(대상마다 다르거나 읽지 못하면 비어 있다).
Optional<uint64> ReadMobility(const InspectorValueArgs& args) noexcept {
    if (args.item.undetermined) {
        return {};
    }

    FieldValue value(args.allocator);
    if (auto read = args.handle.Read(value); !read || value.kind != ValueKind::Enum) {
        return {};
    }

    return static_cast<uint64>(value.signedInteger);
}

Result<void> ShowMobility(ui::SegmentedControl& control, const InspectorValueArgs& args) noexcept {
    const Optional<uint64> value = ReadMobility(args);
    return control.SetValues(value ? Span<const uint64>(&*value, 1) : Span<const uint64>());
}

} // namespace

Result<InspectorValueCell> MakeMobilityValue(const InspectorValueArgs& args) noexcept {
    using CellResult = Result<InspectorValueCell>;
    auto control =
        SharedPtr<ui::SegmentedControl>::TryMake(args.allocator, args.allocator, args.ui.shaper);
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(args.allocator, args.allocator);
    if (!control || !line) {
        return CellResult::Failure(!control ? control.Error() : line.Error());
    }

    const bool light = args.handle.HasTargetOfType(GeneratedType<LightComponentBase>::Id());
    const ui::SegmentOption options[] = {
        {.value = static_cast<uint64>(ComponentMobility::Static),
         .text = Text(StaticText),
         .toolTip = Text(light ? StaticLightToolTip : StaticToolTip)},
        {.value = static_cast<uint64>(ComponentMobility::Stationary),
         .text = Text(StationaryText),
         .toolTip = Text(light ? StationaryLightToolTip : StationaryToolTip)},
        {.value = static_cast<uint64>(ComponentMobility::Movable),
         .text = Text(MovableText),
         .toolTip = Text(light ? MovableLightToolTip : MovableToolTip)}};
    const Optional<uint64> value = ReadMobility(args);
    auto ready = control.Value()->Initialize(
        {.options = options,
         .allowEmpty = true,
         .initial = value ? Span<const uint64>(&*value, 1) : Span<const uint64>(),
         .fontSize = args.ui.fontSize});
    if (ready) {
        // 값 칸을 채우지 않고 왼쪽에 제 폭으로 선다.
        ready =
            line.Value()->TryAddSlot(control.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!ready) {
        return CellResult::Failure(ready.Error());
    }

    control.Value()->SetOnValueChanged(ui::SegmentedControl::ValueHandler::CreateLambda(
        [handle = args.handle, allocator = &args.allocator](uint64 picked) noexcept {
            FieldValue next(*allocator);
            next.kind = ValueKind::Enum;
            next.type = GeneratedType<ComponentMobility>::Id();
            next.signedInteger = static_cast<int64>(picked);
            SubmitValue(handle, next);
        }));

    const auto sync = [shown = control.Value()](ui::Element&,
                                                const InspectorValueArgs& next) noexcept {
        return ShowMobility(*shown, next);
    };
    return CellResult::Success(InspectorValueCell{.element = line.Value(),
                                                  .sync = InspectorValueSync::CreateLambda(sync),
                                                  .syncsWhileFocused = true});
}

} // namespace rocks::editor
