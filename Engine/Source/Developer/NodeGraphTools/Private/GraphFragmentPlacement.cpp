#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphFragmentPlacement.h>
#include <NodeGraphTools/GraphText.h>

namespace rocks::nodegraph {

namespace graph_fragment_placement {

// 자리를 모아 평균과 왼쪽 위를 낸다.
struct PlacementSum {
    void Add(Vec2 position) noexcept {
        topLeft = count == 0 ? position
                             : Vec2(position.x < topLeft.x ? position.x : topLeft.x,
                                    position.y < topLeft.y ? position.y : topLeft.y);
        sum = sum + position;
        ++count;
    }

    Vec2 Average() const noexcept {
        return sum * (1.0f / static_cast<float>(count));
    }

    Vec2 topLeft;
    Vec2 sum;
    usize count = 0;
};

} // namespace graph_fragment_placement

Optional<GraphFragmentPlacement> MeasureGraphFragment(const GraphFragment& fragment,
                                                      const NodeTypeRegistry& registry) noexcept {
    using graph_fragment_placement::PlacementSum;
    PlacementSum nodes;
    PlacementSum links;
    for (const GraphFragmentNode& entry : fragment.nodes) {
        const RegisteredNodeType* type = registry.FindNodeType(fragment.domain, entry.node.type);
        const bool isLink = type != nullptr && HasCapability(type->descriptor.capabilities,
                                                             NodeCapabilities::RequiresBothEnds);
        (isLink ? links : nodes).Add(entry.layout.position);
    }

    PlacementSum comments;
    for (const CommentBox& comment : fragment.comments) {
        comments.Add(comment.position);
    }

    const PlacementSum& centered =
        nodes.count != 0 ? nodes : (comments.count != 0 ? comments : links);
    if (centered.count == 0) {
        return {};
    }

    PlacementSum corner;
    corner.Add(centered.topLeft);
    if (comments.count != 0) {
        corner.Add(comments.topLeft);
    }

    return GraphFragmentPlacement{.topLeft = corner.topLeft, .center = centered.Average()};
}

} // namespace rocks::nodegraph
