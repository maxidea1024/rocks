#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphVisuals.h"

#include "AnimationGraphNodeIcons.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Move.h>
#include <GraphView/GraphVisualRegistry.h>

namespace rocks::editor {

namespace animation_graph_visuals {

// 핀의 색이다(UE GraphEditorSettings.cpp).
constexpr LinearColor BoolColor{0.3f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor IntColor{0.013575f, 0.77f, 0.429609f, 1.0f};
constexpr LinearColor FloatColor{0.357667f, 1.0f, 0.06f, 1.0f};
// UE에서 Vector2D는 보통 구조체의 색이다.
constexpr LinearColor Vec2Color{0.0f, 0.1f, 0.6f, 1.0f};
constexpr LinearColor Vec3Color{1.0f, 0.591255f, 0.016512f, 1.0f};
constexpr LinearColor NameColor{0.607717f, 0.224984f, 1.0f, 1.0f};
constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};

// 제목의 색이다.
constexpr LinearColor ValueTitle{0.4f, 0.85f, 0.35f, 1.0f};
constexpr LinearColor ResultTitle{1.0f, 0.65f, 0.4f, 1.0f};
constexpr LinearColor MachineTitle{0.8f, 0.8f, 0.8f, 1.0f};
constexpr LinearColor RandomTitle{0.1f, 0.6f, 0.12f, 1.0f};
constexpr LinearColor BlendTitle{0.2f, 0.8f, 0.2f, 1.0f};
// 자세를 바로 섞는 노드와 가산을 다루는 노드다.
constexpr LinearColor MixTitle{0.75f, 0.75f, 0.75f, 1.0f};
constexpr LinearColor SlotTitle{0.7f, 0.7f, 0.7f, 1.0f};
constexpr LinearColor InertializeTitle{0.0f, 0.1f, 0.2f, 1.0f};
constexpr LinearColor CallTitle{0.2f, 0.2f, 0.8f, 1.0f};
constexpr LinearColor LayerTitle{0.2f, 0.07f, 0.6f, 1.0f};
constexpr LinearColor PoseTitle{0.0f, 0.0f, 0.0f, 1.0f};
// 상태와 입구의 회색이다(UE SGraphNodeAnimState의 제목 바탕). 분기점과 별칭은 UE의 본문 색이다.
constexpr LinearColor StateTitle{0.6f, 0.6f, 0.6f, 1.0f};
constexpr LinearColor JunctionTitle{0.38f, 0.45f, 0.21f, 1.0f};
constexpr LinearColor AliasTitle{0.45f, 0.33f, 0.37f, 1.0f};
// 클립과 기준 자세의 색은 UE도 sRGB byte로 적는다.
constexpr Color ClipTitleBytes{200, 100, 100, 255};

struct TitleRow {
    StringView key;
    LinearColor color;
};

// 테두리 노드의 모서리다.
constexpr float StateCornerRadius = 7.0f;
constexpr float JunctionCornerRadius = 2.0f;

constexpr TitleRow TitleRows[] = {
    {AnimationOutputNodeKey, ResultTitle},
    {AnimationInputPoseNodeKey, ResultTitle},
    {AnimationConditionOutputNodeKey, ResultTitle},
    {AnimationStateMachineNodeKey, MachineTitle},
    {AnimationPlayRandomNodeKey, RandomTitle},
    {AnimationBlendNodeKey, BlendTitle},
    {AnimationTwoWayBlendNodeKey, MixTitle},
    {AnimationMultiBlendNodeKey, MixTitle},
    {AnimationSelectByBoolNodeKey, BlendTitle},
    {AnimationSelectByIntNodeKey, BlendTitle},
    {AnimationSelectByNameNodeKey, BlendTitle},
    {AnimationLayeredBlendNodeKey, BlendTitle},
    {AnimationMakeAdditiveNodeKey, MixTitle},
    {AnimationMakeMeshAdditiveNodeKey, MixTitle},
    {AnimationApplyAdditiveNodeKey, MixTitle},
    {AnimationSlotNodeKey, SlotTitle},
    {AnimationInertializeNodeKey, InertializeTitle},
    {AnimationCallGraphNodeKey, CallTitle},
    {AnimationLayerNodeKey, LayerTitle},
};

} // namespace animation_graph_visuals

LinearColor AnimationGraphPinColor(AnimationPinType type) noexcept {
    using namespace animation_graph_visuals;
    switch (type) {
    case AnimationPinType::Bool:
        return BoolColor;
    case AnimationPinType::Int:
        return IntColor;
    case AnimationPinType::Float:
        return FloatColor;
    case AnimationPinType::Vec2:
        return Vec2Color;
    case AnimationPinType::Vec3:
        return Vec3Color;
    case AnimationPinType::Name:
        return NameColor;
    case AnimationPinType::Pose:
    case AnimationPinType::State:
    case AnimationPinType::Transition:
        break;
    }

    return White;
}

LinearColor AnimationGraphTitleColor(const AnimationNodeType& type) noexcept {
    using namespace animation_graph_visuals;
    if (type.key == AnimationClipNodeKey || type.key == AnimationReferencePoseNodeKey) {
        return LinearColor::FromSRGB(ClipTitleBytes);
    }

    for (const TitleRow& row : TitleRows) {
        if (row.key == type.key) {
            return row.color;
        }
    }

    switch (type.kind) {
    case AnimationNodeKind::Parameter:
    case AnimationNodeKind::Constant:
    case AnimationNodeKind::Value:
        return ValueTitle;
    case AnimationNodeKind::State:
    case AnimationNodeKind::StateEntry:
    case AnimationNodeKind::StateTransition:
        return StateTitle;
    case AnimationNodeKind::StateJunction:
        return JunctionTitle;
    case AnimationNodeKind::StateAlias:
        return AliasTitle;
    default:
        return PoseTitle;
    }
}

GraphNodeShape AnimationGraphNodeShape(AnimationNodeKind kind) noexcept {
    using namespace animation_graph_visuals;
    switch (kind) {
    case AnimationNodeKind::State:
        return {GraphNodeForm::Border, StateCornerRadius, icons::AnimationState};
    case AnimationNodeKind::StateJunction:
        return {GraphNodeForm::Border, JunctionCornerRadius, icons::AnimationStateJunction};
    case AnimationNodeKind::StateAlias:
        return {GraphNodeForm::Border, GraphPillCornerRadius, icons::AnimationStateAlias};
    case AnimationNodeKind::StateEntry:
        return {GraphNodeForm::Border, JunctionCornerRadius, icons::AnimationStateEntry};
    case AnimationNodeKind::StateTransition:
        return {.form = GraphNodeForm::Link, .icon = icons::AnimationTransition};
    default:
        return {};
    }
}

Result<SharedPtr<const GraphVisualRegistry>>
MakeAnimationGraphVisuals(Allocator& allocator, const AnimationGraphCatalog& catalog) noexcept {
    using Made = Result<SharedPtr<const GraphVisualRegistry>>;
    auto visuals = SharedPtr<GraphVisualRegistry>::TryMake(allocator, allocator);
    if (!visuals) {
        return Made::Failure(visuals.Error());
    }

    // 문서의 핀 타입 번호는 AnimationPinType의 값이다.
    LinearColor pins[AnimationPinTypeCount];
    for (uint32 type = 0; type < AnimationPinTypeCount; ++type) {
        pins[type] = AnimationGraphPinColor(static_cast<AnimationPinType>(type));
    }

    GraphDomainVisuals colors;
    colors.domain = catalog.Domain();
    colors.pinTypeColors = pins;
    colors.wireColorMode = GraphWireColorMode::OutputPin;
    if (auto registered = visuals.Value()->RegisterDomain(colors); !registered) {
        return Made::Failure(registered.Error());
    }

    for (const RegisteredAnimationNode& node : catalog.Nodes().Nodes()) {
        const Name type = catalog.FindName(node.type.key);
        if (type.IsNone()) {
            continue;
        }

        if (auto set = visuals.Value()->SetNodeTitleColor(catalog.Domain(), type,
                                                          AnimationGraphTitleColor(node.type));
            !set) {
            return Made::Failure(set.Error());
        }

        const GraphNodeShape shape = AnimationGraphNodeShape(node.type.kind);
        if (shape.form == GraphNodeForm::Box) {
            continue;
        }

        if (auto set = visuals.Value()->SetNodeShape(catalog.Domain(), type, shape); !set) {
            return Made::Failure(set.Error());
        }
    }

    return Made::Success(SharedPtr<const GraphVisualRegistry>(Move(visuals.Value())));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
