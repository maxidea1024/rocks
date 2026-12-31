#include "AnimationAimOffsetNodes.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks {

namespace animation_aim_offset_nodes {

constexpr StringView BlendPosePin = "Pose";
constexpr StringView AdditivePin = "Additive";
// Apply Additive에서 블렌드 재생까지의 거리다. 바탕의 선을 가리지 않게 아래로 내린다.
constexpr Vec2 BlendOffset{-304.0f, 64.0f};

Result<Array<uint8>> DefaultProperties(const AnimationNodeType& type,
                                       Allocator& allocator) noexcept {
    return type.properties != nullptr
               ? nodegraph::NodePropertyWriter(allocator, type.properties()).Finish()
               : Result<Array<uint8>>::Success(Array<uint8>(allocator));
}

} // namespace animation_aim_offset_nodes

Result<AnimationAimOffsetNodes>
BuildAnimationAimOffsetNodes(const nodegraph::GraphMenuQuery& query,
                             const AnimationGraphCatalog& catalog,
                             Span<const uint8> blendProperties, nodegraph::GraphIdSource& ids,
                             Allocator& allocator, nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_aim_offset_nodes;
    using Made = Result<AnimationAimOffsetNodes>;
    const Name applyName = catalog.FindName(AnimationApplyAdditiveNodeKey);
    const Name blendName = catalog.FindName(AnimationBlendNodeKey);
    const AnimationNodeType* const apply = catalog.Find(applyName);
    const AnimationNodeType* const blend = catalog.Find(blendName);
    if (query.view == nullptr || apply == nullptr || blend == nullptr) {
        return Made::Failure(query.view == nullptr ? ErrorCode::InvalidArgument
                                                   : ErrorCode::NotFound);
    }

    auto applyProperties = DefaultProperties(*apply, allocator);
    auto defaults = DefaultProperties(*blend, allocator);
    if (!applyProperties || !defaults) {
        return Made::Failure(!applyProperties ? applyProperties.Error() : defaults.Error());
    }

    const usize first = out.Size();
    auto placed = nodegraph::BuildPlaceNodeCommands(
        query, applyName, applyProperties.Value().View(), ids, allocator, out);
    if (!placed) {
        return Made::Failure(placed.Error());
    }

    // 자리는 끈 핀에 따라 옮겨지고 격자에 맞는다. 첫 명령이 노드를 더한 것이다.
    const Vec2 at = out.View()[first].layout.position;
    nodegraph::GraphMenuQuery beside = query;
    beside.position = Vec2(at.x + BlendOffset.x, at.y + BlendOffset.y);
    beside.fromPins = {};
    auto source = nodegraph::BuildPlaceNodeCommands(
        beside, blendName, blendProperties.IsEmpty() ? defaults.Value().View() : blendProperties,
        ids, allocator, out);
    if (!source) {
        return Made::Failure(source.Error());
    }

    NamePool& names = query.view->Registry().Names();
    auto pose = names.TryIntern(BlendPosePin);
    auto additive = names.TryIntern(AdditivePin);
    if (!pose || !additive) {
        return Made::Failure(!pose ? pose.Error() : additive.Error());
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = source.Value();
    edge.fromPin = pose.Value();
    edge.toNode = placed.Value();
    edge.toPin = additive.Value();
    if (auto connected = out.Connect(query.graph, edge); !connected) {
        return Made::Failure(connected.Error());
    }

    return Made::Success({placed.Value(), source.Value()});
}

} // namespace rocks
