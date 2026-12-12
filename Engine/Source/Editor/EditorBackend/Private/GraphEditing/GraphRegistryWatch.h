#pragma once

#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {
class GraphEditing;
} // namespace rocks::editor

namespace rocks::editor::detail {

// 등록표 하나의 노드 종류 변경 구독이다(Docs/Design/NodeGraph 8.7절 "등록표 변경"). 통지에 등록표가
// 실리지 않으므로 등록표마다 하나 두고 GraphEditing에 등록표와 함께 넘긴다. GraphEditing이 소유하고
// 세션이 그 등록표를 더 쓰지 않으면 뗀다.
class GraphRegistryWatch final : public nodegraph::NodeTypeRegistryListener {
public:
    GraphRegistryWatch(GraphEditing& owner, nodegraph::NodeTypeRegistry& registry) noexcept
        : owner_(owner), registry_(registry) {
    }

    nodegraph::NodeTypeRegistry& Registry() const noexcept {
        return registry_;
    }

    void OnNodeTypesChanged(Span<const nodegraph::NodeTypeKey> keys) noexcept override;

private:
    GraphEditing& owner_;
    nodegraph::NodeTypeRegistry& registry_;
};

} // namespace rocks::editor::detail
