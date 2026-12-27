#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/AnimationSyncPoint.h>
#include <AnimationGraph/Nodes/AnimationSyncBetweenProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncBetweenProperties.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.h>
#include <Meta/GeneratedType.h>

// 동기 그룹의 지점을 값으로 읽는 노드다(Docs/Design/AnimationGraph 18.8절).
namespace rocks::animation_nodes {
namespace {

constexpr StringView SyncValueCategory = "Sync";

constexpr AnimationNodePin SyncResultPins[] = {
    AnimationOutputPin("Result", AnimationPinType::Bool),
};

constexpr AnimationNodePin SyncTimePins[] = {
    AnimationOutputPin("Seconds", AnimationPinType::Float),
    AnimationOutputPin("Found", AnimationPinType::Bool),
};

// 컴파일러가 빈 이름을 막으므로 여기서 비어 있으면 틀린 자료다.
Result<void> ReadSyncValueName(AnimationSettingsReader& reader, StringView field,
                               Name& out) noexcept {
    auto name = reader.ReadName(field);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out = name.Value();
    return out.IsNone() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                        : Result<void>::Success();
}

struct SyncBetweenSettings {
    Name group;
    Name previous;
    Name next;
    bool ordered = true;
};

Result<void> ReadSyncBetween(AnimationSettingsReader& reader, SyncBetweenSettings& out) noexcept {
    auto ordered = reader.Properties().ReadBool("ordered", out.ordered);
    if (!ordered) {
        return Result<void>::Failure(ordered.Error());
    }

    out.ordered = ordered.Value();
    if (auto read = ReadSyncValueName(reader, "syncGroup", out.group); !read) {
        return read;
    }

    if (auto read = ReadSyncValueName(reader, "previous", out.previous); !read) {
        return read;
    }

    return ReadSyncValueName(reader, "next", out.next);
}

void EvaluateSyncBetween(AnimationValueContext& context, const void* settings, ValueInputs,
                         ValueOutputs outputs) noexcept {
    const auto& between = *static_cast<const SyncBetweenSettings*>(settings);
    const Optional<AnimationSyncPoint> point = context.SyncGroup(between.group);
    outputs[0] = AnimationValueSlot::FromBool(
        point && point->IsBetween(between.previous, between.next, between.ordered));
}

struct SyncMarkerSettings {
    Name group;
    Name marker;
};

Result<void> ReadSyncMarker(AnimationSettingsReader& reader, SyncMarkerSettings& out) noexcept {
    if (auto read = ReadSyncValueName(reader, "syncGroup", out.group); !read) {
        return read;
    }

    return ReadSyncValueName(reader, "marker", out.marker);
}

void EvaluateSyncPassed(AnimationValueContext& context, const void* settings, ValueInputs,
                        ValueOutputs outputs) noexcept {
    const auto& asked = *static_cast<const SyncMarkerSettings*>(settings);
    const Optional<AnimationSyncPoint> point = context.SyncGroup(asked.group);
    outputs[0] = AnimationValueSlot::FromBool(point && point->HasPassed(asked.marker));
}

void EvaluateSyncTime(AnimationValueContext& context, const void* settings, ValueInputs,
                      ValueOutputs outputs) noexcept {
    const auto& asked = *static_cast<const SyncMarkerSettings*>(settings);
    const Optional<AnimationSyncPoint> point = context.SyncGroup(asked.group);
    const Optional<float> seconds = point ? point->SecondsTo(asked.marker) : Optional<float>();
    outputs[0] = AnimationValueSlot::FromFloat(seconds.ValueOr(0.0f));
    outputs[1] = AnimationValueSlot::FromBool(seconds.HasValue());
}

constexpr AnimationNodeType SyncBetweenNode() noexcept {
    AnimationNodeType type = ValueNode(AnimationSyncBetweenMarkersNodeKey, "Between Sync Markers",
                                       SyncValueCategory, SyncResultPins, &EvaluateSyncBetween,
                                       "True while the sync group is between the two markers.");
    type.properties = &GeneratedType<AnimationSyncBetweenProperties>::Schema;
    type.settingsSize = sizeof(SyncBetweenSettings);
    type.settingsAlign = alignof(SyncBetweenSettings);
    type.readSettings = &ReadAnimationSettings<SyncBetweenSettings, &ReadSyncBetween>;
    return type;
}

constexpr AnimationNodeType SyncMarkerNode(StringView key, StringView displayName,
                                           Span<const AnimationNodePin> pins,
                                           AnimationValueFn evaluate, StringView tooltip) noexcept {
    AnimationNodeType type =
        ValueNode(key, displayName, SyncValueCategory, pins, evaluate, tooltip);
    type.properties = &GeneratedType<AnimationSyncMarkerProperties>::Schema;
    type.settingsSize = sizeof(SyncMarkerSettings);
    type.settingsAlign = alignof(SyncMarkerSettings);
    type.readSettings = &ReadAnimationSettings<SyncMarkerSettings, &ReadSyncMarker>;
    return type;
}

constexpr AnimationNodeType SyncValueTable[] = {
    SyncBetweenNode(),
    SyncMarkerNode(AnimationSyncMarkerPassedNodeKey, "Sync Marker Passed", SyncResultPins,
                   &EvaluateSyncPassed,
                   "True when the sync group passed the marker in the last update."),
    SyncMarkerNode(AnimationSyncMarkerTimeNodeKey, "Time to Sync Marker", SyncTimePins,
                   &EvaluateSyncTime,
                   "Seconds to the marker just before or just after the sync group. Negative when "
                   "the marker is behind."),
};

} // namespace

Span<const AnimationNodeType> SyncValueNodes() noexcept {
    return SyncValueTable;
}

} // namespace rocks::animation_nodes
