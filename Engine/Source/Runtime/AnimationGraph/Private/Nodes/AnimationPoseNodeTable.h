#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationSettingsReader.h>

// 엔진 pose 노드의 서술을 줄이는 도우미다.
namespace rocks::animation_nodes {

inline constexpr StringView PoseCategory = "Poses";
inline constexpr StringView PoseBlendCategory = "Poses|Blend";
inline constexpr StringView PoseAdditiveCategory = "Poses|Additive";

// Node가 하는 일을 함께 적는다(AnimationPoseFunctionsOf).
template <typename Node>
constexpr AnimationNodeType PoseNode(StringView key, StringView displayName, StringView category,
                                     Span<const AnimationNodePin> pins, AnimationPoseRule rule,
                                     StringView tooltip = {}) noexcept {
    AnimationNodeType type;
    type.key = key;
    type.kind = AnimationNodeKind::Pose;
    type.pins = pins;
    type.poseRule = rule;
    type.pose = AnimationPoseFunctionsOf<Node>();
    type.displayName = displayName;
    type.category = category;
    type.tooltip = tooltip;
    return type;
}

// 속성과 설정을 더한다.
template <typename Settings, Result<void> (*Read)(AnimationSettingsReader&, Settings&) noexcept>
constexpr AnimationNodeType WithSettings(AnimationNodeType type,
                                         AnimationPropertiesSchemaFn properties) noexcept {
    type.properties = properties;
    type.settingsSize = sizeof(Settings);
    type.settingsAlign = alignof(Settings);
    type.readSettings = &ReadAnimationSettings<Settings, Read>;
    return type;
}

constexpr AnimationNodeType WithReferences(AnimationNodeType type,
                                           AnimationCollectReferencesFn collect) noexcept {
    type.collectReferences = collect;
    return type;
}

constexpr AnimationNodeType WithDescribedPins(AnimationNodeType type,
                                              AnimationDescribePinsFn describe) noexcept {
    type.describePins = describe;
    return type;
}

// clip이나 blend 속성의 에셋을 알린다. 재생과 표본 노드가 함께 쓴다.
Result<void> CollectClipReference(nodegraph::NodePropertyReader& properties,
                                  AnimationReferenceSink& references) noexcept;
Result<void> CollectBlendReference(nodegraph::NodePropertyReader& properties,
                                   AnimationReferenceSink& references) noexcept;

} // namespace rocks::animation_nodes
