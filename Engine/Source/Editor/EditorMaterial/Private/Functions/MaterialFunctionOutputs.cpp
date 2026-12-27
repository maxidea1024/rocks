#include "MaterialFunctionOutputs.h"

#include <Core/Math/Vector2.h>
#include <MaterialSchema/MaterialGraphTypes.h>

namespace rocks::editor {

namespace {

bool IsNamed(const NamePool& names, Name type, StringView name) noexcept {
    const auto known = names.TryFind(name);
    return known && type == known.Value();
}

// 노드의 자리다. 접은 그래프 안이면 그 그래프를 가진 노드의 자리다(배치에 없으면 원점).
Vec2 PlaceOf(const nodegraph::GraphDocument& document, const nodegraph::GraphDocumentLayout& layout,
             const nodegraph::Graph& graph, Guid node) noexcept {
    const nodegraph::Graph* owner = &graph;
    Guid shown = node;
    // 그래프마다 한 번이면 주 그래프에 닿는다.
    for (usize step = 0; step < document.graphs.Size() && !(owner->id == document.mainGraph);
         ++step) {
        const nodegraph::Graph* parent = nullptr;
        for (const nodegraph::Graph& candidate : document.graphs) {
            for (const nodegraph::GraphNode& inner : candidate.nodes) {
                parent = inner.id == owner->ownerNode ? &candidate : parent;
            }
        }

        if (parent == nullptr) {
            break;
        }

        shown = owner->ownerNode;
        owner = parent;
    }

    for (const nodegraph::GraphLayout& places : layout.graphs) {
        for (const nodegraph::NodeLayout& place : places.nodes) {
            if (place.node == shown) {
                return place.position;
            }
        }
    }

    return {};
}

} // namespace

bool IsMaterialFunctionOutput(const NamePool& names, Name type) noexcept {
    return IsNamed(names, type, material::MaterialFunctionOutputNodeTypeName) ||
           IsNamed(names, type, material::MaterialLayerOutputNodeTypeName);
}

bool IsMaterialFunctionInput(const NamePool& names, Name type) noexcept {
    return IsNamed(names, type, material::MaterialFunctionInputNodeTypeName);
}

Result<void> ListMaterialFunctionOutputs(const nodegraph::GraphDocument& document,
                                         const nodegraph::GraphDocumentLayout& layout,
                                         const NamePool& names, Array<Guid>& out) noexcept {
    out.Clear();
    Array<Vec2> places(out.GetAllocator());
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!IsMaterialFunctionOutput(names, node.type)) {
                continue;
            }

            const Vec2 place = PlaceOf(document, layout, graph, node.id);
            usize at = 0;
            while (at < places.Size() && (places[at].y < place.y ||
                                          (places[at].y == place.y && places[at].x <= place.x))) {
                ++at;
            }

            if (auto added = places.TryInsert(Vec2(place), at); !added) {
                return added;
            }

            if (auto added = out.TryInsert(Guid(node.id), at); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
