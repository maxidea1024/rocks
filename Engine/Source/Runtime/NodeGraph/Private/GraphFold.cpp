#include <NodeGraph/GraphFold.h>

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 접기·펼치기 명령 목록 도우미다(Docs/Design/NodeGraph 10.1절 NG3c).

namespace rocks::nodegraph {

namespace {

// 경계 핀의 키다. text가 이미 쓰였으면 "_1"부터 붙인다.
Result<Name> FoldKey(NamePool& names, Allocator& allocator, StringView text,
                     Span<const Name> used) noexcept {
    const auto isUsed = [used](Name key) noexcept {
        for (const Name& other : used) {
            if (other == key) {
                return true;
            }
        }

        return false;
    };
    String candidate(allocator);
    for (usize number = 0;; ++number) {
        if (auto copied = candidate.TryAssign(text); !copied) {
            return Result<Name>::Failure(copied.Error());
        }

        if (number > 0) {
            constexpr usize MaxDigits = 20;
            char digits[MaxDigits];
            usize first = MaxDigits;
            for (usize rest = number; rest != 0; rest /= 10) {
                digits[--first] = static_cast<char>('0' + rest % 10);
            }

            auto added = candidate.TryAppend("_");
            if (added) {
                added = candidate.TryAppend(StringView(digits + first, MaxDigits - first));
            }

            if (!added) {
                return Result<Name>::Failure(added.Error());
            }
        }

        auto key = names.TryIntern(candidate.View());
        if (!key || !isUsed(key.Value())) {
            return key;
        }
    }
}

// pin의 이름이다. 화면 이름이 없으면 키의 글이다.
Result<void> FoldPinName(NamePool& names, const PinDescriptor& pin, String& out) noexcept {
    if (!pin.displayName.IsEmpty()) {
        return out.TryAssign(pin.displayName);
    }

    auto text = names.Acquire(pin.key);
    return text ? out.TryAssign(text.Value().View()) : Result<void>::Failure(text.Error());
}

float FoldSnap(float value, float grid) noexcept {
    return grid > 0.0f ? math::Round(value / grid) * grid : value;
}

Vec2 FoldSnap(Vec2 value, float grid) noexcept {
    return {FoldSnap(value.x, grid), FoldSnap(value.y, grid)};
}

// 놓인 것들의 위치 통계다(UE: 크기를 빼고 왼쪽 위의 점만 센다).
struct FoldPlaces {
    void Add(Vec2 position) noexcept {
        minX = count == 0 ? position.x : math::Min(minX, position.x);
        maxX = count == 0 ? position.x : math::Max(maxX, position.x);
        sum = sum + position;
        ++count;
    }

    Vec2 Average() const noexcept {
        return count == 0 ? Vec2{} : sum * (1.0f / static_cast<float>(count));
    }

    float minX = 0.0f;
    float maxX = 0.0f;
    Vec2 sum{};
    usize count = 0;
};

GraphEdge FoldEdge(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
    GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = fromPin;
    edge.toNode = to;
    edge.toPin = toPin;
    return edge;
}

bool FoldContains(Span<const Guid> nodes, Guid id) noexcept {
    for (const Guid& candidate : nodes) {
        if (candidate == id) {
            return true;
        }
    }

    return false;
}

// 안쪽 핀 하나(경계 핀 하나에 대응)와 그 핀을 건너는 간선들이다.
struct FoldGroup {
    explicit FoldGroup(Allocator& allocator) noexcept : edges(allocator) {
    }

    Guid node;
    Name pin;
    GraphBoundaryPin boundary;
    Array<GraphEdge> edges;
};

const GraphLayout* FoldFindGraph(const GraphDocumentLayout* layout, Guid graph) noexcept {
    for (usize index = 0; layout != nullptr && index < layout->graphs.Size(); ++index) {
        if (layout->graphs[index].graph == graph) {
            return &layout->graphs[index];
        }
    }

    return nullptr;
}

const NodeLayout* FoldFindLayout(const GraphLayout* layout, Guid node) noexcept {
    for (usize index = 0; layout != nullptr && index < layout->nodes.Size(); ++index) {
        if (layout->nodes[index].node == node) {
            return &layout->nodes[index];
        }
    }

    return nullptr;
}

const CommentBox* FoldFindComment(const GraphLayout* layout, Guid comment) noexcept {
    for (usize index = 0; layout != nullptr && index < layout->comments.Size(); ++index) {
        if (layout->comments[index].id == comment) {
            return &layout->comments[index];
        }
    }

    return nullptr;
}

// graph가 접힌 노드를 받는지다(상태 기계는 받지 않는다 — 10.2절).
bool FoldTakesCollapsed(const GraphReadView& view, const Graph& graph) noexcept {
    const NodeTypeRegistry& registry = view.Registry();
    const GraphSchema* schema = registry.FindSchema(view.Document().domain);
    const Graph* context = FindContextGraph(view.Document(), graph);
    const RegisteredNodeType* collapsed =
        registry.FindNodeType(view.Document().domain, registry.CollapsedType());
    return schema == nullptr || context == nullptr || collapsed == nullptr ||
           schema->CanPlaceNode(*context, collapsed->descriptor);
}

// 안쪽 핀의 서술로 경계 핀을 채운다(종류·타입 이름·상한). 구조 핀(상태 기계 전이 등)은 경계 핀
// 종류가 아니다(GI15).
Result<void> FoldDescribe(const GraphReadView& view, const PinDescriptor& pin, Name key,
                          GraphBoundaryPin& out) noexcept {
    if (pin.kind == PinKind::Structural) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    out.key = key;
    out.kind = pin.kind;
    out.maxEdges = pin.direction == PinDirection::Input && pin.maxEdges != 0 ? pin.maxEdges : 1;
    out.type = Name();
    const GraphSchema* schema = view.Registry().FindSchema(view.Document().domain);
    if (schema != nullptr) {
        // 저장 이름은 schema hook이 정한다(10장 — 세션마다 같은 이름).
        SystemAllocator scratch;
        String stored(scratch);
        if (auto named = schema->PinTypeStoredName(pin.type, stored); !named) {
            return named;
        }

        if (!stored.View().IsEmpty()) {
            auto type = view.Registry().Names().TryIntern(stored.View());
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            out.type = type.Value();
        }
    }

    return Result<void>::Success();
}

} // namespace

bool CanCollapseGraphNode(const GraphReadView& view, const Graph& graph,
                          const GraphNode& node) noexcept {
    const NodeTypeRegistry& registry = view.Registry();
    const Name domain = view.Document().domain;
    const RegisteredNodeType* type = registry.FindNodeType(domain, node.type);
    if (type == nullptr || registry.IsBoundary(node.type) ||
        !HasCapability(type->descriptor.capabilities, NodeCapabilities::CanDelete)) {
        return false;
    }

    const GraphSchema* schema = registry.FindSchema(domain);
    return (schema == nullptr || schema->CanCollapseNode(type->descriptor)) &&
           FoldTakesCollapsed(view, graph);
}

Result<void> BuildCollapseCommands(const GraphReadView& view, const GraphDocumentLayout* layout,
                                   Guid graphId, Span<const Guid> nodes, GraphIdSource& ids,
                                   GraphCommandList& out, const GraphCollapseOptions& options,
                                   GraphCollapseResult* result) noexcept {
    const NodeTypeRegistry& registry = view.Registry();
    NamePool& names = registry.Names();
    Allocator& allocator = registry.GetAllocator();
    const Graph* graph = view.FindGraph(graphId);
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (nodes.IsEmpty() && options.comments.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const GraphLayout* const places = FoldFindGraph(layout, graphId);
    for (usize index = 0; index < options.comments.Size(); ++index) {
        if (FoldFindComment(places, options.comments[index]) == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (FoldContains(options.comments.Slice(0, index), options.comments[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        const GraphNode* node = view.FindNode(*graph, nodes[index]);
        if (node == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (registry.IsBoundary(node->type) || FoldContains(nodes.Slice(0, index), nodes[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!FoldTakesCollapsed(view, *graph)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 건너는 간선이다(정규 순서).
    Array<GraphEdge> crossing(allocator);
    for (const GraphEdge& edge : graph->edges) {
        if (FoldContains(nodes, edge.fromNode) == FoldContains(nodes, edge.toNode)) {
            continue;
        }

        if (auto pushed = crossing.TryPushBack(edge); !pushed) {
            return pushed;
        }
    }

    // 안쪽 핀마다 모은다(입력: 바깥 → 안, 출력: 안 → 바깥). Graph.Collapsed는 입력과 출력을 모두
    // 가지므로 키는 둘에 걸쳐 다르다.
    Array<FoldGroup> inputs(allocator);
    Array<FoldGroup> outputs(allocator);
    Array<Name> keys(allocator);
    usize grouped = 0;
    for (const Guid& id : nodes) {
        bool crosses = false;
        for (const GraphEdge& edge : crossing) {
            crosses = crosses || edge.fromNode == id || edge.toNode == id;
        }

        if (!crosses) {
            continue;
        }

        PinList pins(allocator);
        if (auto collected = view.CollectPins(*graph, *view.FindNode(*graph, id), pins);
            !collected) {
            return Result<void>::Failure(collected.Error() == ErrorCode::NotFound
                                             ? ErrorCode::Unsupported
                                             : collected.Error());
        }

        for (const PinDescriptor& pin : pins.View()) {
            const bool input = pin.direction == PinDirection::Input;
            FoldGroup group(allocator);
            for (const GraphEdge& edge : crossing) {
                const bool touches = input ? edge.toNode == id && edge.toPin == pin.key
                                           : edge.fromNode == id && edge.fromPin == pin.key;
                if (!touches) {
                    continue;
                }

                if (auto pushed = group.edges.TryPushBack(edge); !pushed) {
                    return pushed;
                }
            }

            if (group.edges.IsEmpty()) {
                continue;
            }

            grouped += group.edges.Size();
            String name(allocator);
            if (auto read = FoldPinName(names, pin, name); !read) {
                return read;
            }

            auto key = FoldKey(names, allocator, name.View(), keys.View());
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            if (auto pushed = keys.TryPushBack(key.Value()); !pushed) {
                return pushed;
            }

            group.node = id;
            group.pin = pin.key;
            if (auto described = FoldDescribe(view, pin, key.Value(), group.boundary); !described) {
                return described;
            }

            if (auto pushed = (input ? inputs : outputs).TryPushBack(Move(group)); !pushed) {
                return pushed;
            }
        }
    }

    // 고아 핀에 닿은 간선은 접을 수 없다(경계 핀 서술이 없다).
    if (grouped != crossing.Size()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 새 id: 하위 그래프·Graph.Collapsed·경계 노드 둘.
    Guid fresh[4];
    for (Guid& id : fresh) {
        auto next = ids.Next();
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        id = next.Value();
    }

    const Guid subgraph = fresh[0];
    const Guid collapsed = fresh[1];
    const Guid inputNode = fresh[2];
    const Guid outputNode = fresh[3];

    FoldPlaces moved;
    for (const Guid& id : nodes) {
        if (const NodeLayout* position = FoldFindLayout(places, id); position != nullptr) {
            moved.Add(position->position);
        }
    }

    for (const Guid& id : options.comments) {
        moved.Add(FoldFindComment(places, id)->position);
    }

    const Vec2 center = moved.Average();
    const auto makeLayout = [&allocator, grid = options.gridSize](Guid node, Vec2 place) noexcept {
        NodeLayout position(allocator);
        position.node = node;
        position.position = FoldSnap(place, grid);
        return position;
    };

    const auto makeNode = [&allocator](Guid id, Name type) noexcept {
        GraphNode node(allocator);
        node.id = id;
        node.type = type;
        node.typeSchemaVersion = BoundarySchemaVersion;
        return node;
    };

    Array<GraphBoundaryPin> boundaryInputs(allocator);
    Array<GraphBoundaryPin> boundaryOutputs(allocator);
    for (const FoldGroup& group : inputs) {
        if (auto pushed = boundaryInputs.TryPushBack(group.boundary); !pushed) {
            return pushed;
        }
    }

    for (const FoldGroup& group : outputs) {
        if (auto pushed = boundaryOutputs.TryPushBack(group.boundary); !pushed) {
            return pushed;
        }
    }

    // 순서: 건너는 간선 끊기 → 하위 그래프·경계 → 경계 노드 → 옮기기 → Graph.Collapsed → 다시 잇기.
    for (const GraphEdge& edge : crossing) {
        if (auto added = out.Disconnect(graphId, edge); !added) {
            return added;
        }
    }

    if (auto added = out.AddGraph(subgraph, GraphRole::Collapsed, 0, FoldedGraphTitle, collapsed);
        !added) {
        return added;
    }

    if (auto added = out.SetGraphBoundary(subgraph, boundaryInputs.View(), boundaryOutputs.View());
        !added) {
        return added;
    }

    if (auto added = out.AddNode(subgraph, makeNode(inputNode, registry.GraphInputType()),
                                 makeLayout(inputNode, {moved.minX - FoldInputOffset, center.y}));
        !added) {
        return added;
    }

    if (auto added = out.AddNode(subgraph, makeNode(outputNode, registry.GraphOutputType()),
                                 makeLayout(outputNode, {moved.maxX + FoldOutputOffset, center.y}));
        !added) {
        return added;
    }

    if (!nodes.IsEmpty()) {
        if (auto added = out.MoveNodesToGraph(graphId, nodes, subgraph); !added) {
            return added;
        }
    }

    for (const Guid& id : options.comments) {
        auto added = out.RemoveComment(graphId, id);
        if (added) {
            added = out.AddComment(subgraph, *FoldFindComment(places, id));
        }

        if (!added) {
            return added;
        }
    }

    if (auto added = out.AddNode(graphId, makeNode(collapsed, registry.CollapsedType()),
                                 makeLayout(collapsed, center));
        !added) {
        return added;
    }

    for (const FoldGroup& group : inputs) {
        const GraphEdge inside = FoldEdge(inputNode, group.boundary.key, group.node, group.pin);
        if (auto added = out.Connect(subgraph, inside, true); !added) {
            return added;
        }

        for (const GraphEdge& edge : group.edges) {
            const GraphEdge outside =
                FoldEdge(edge.fromNode, edge.fromPin, collapsed, group.boundary.key);
            if (auto added = out.Connect(graphId, outside, true); !added) {
                return added;
            }
        }
    }

    for (const FoldGroup& group : outputs) {
        const GraphEdge inside = FoldEdge(group.node, group.pin, outputNode, group.boundary.key);
        if (auto added = out.Connect(subgraph, inside, true); !added) {
            return added;
        }

        for (const GraphEdge& edge : group.edges) {
            const GraphEdge outside =
                FoldEdge(collapsed, group.boundary.key, edge.toNode, edge.toPin);
            if (auto added = out.Connect(graphId, outside, true); !added) {
                return added;
            }
        }
    }

    if (result != nullptr) {
        *result = {.graph = subgraph, .node = collapsed};
    }

    return Result<void>::Success();
}

Result<void> BuildExpandCommands(const GraphReadView& view, Guid graphId, Guid collapsedNode,
                                 GraphCommandList& out, GraphFoldReport* report,
                                 const GraphExpandOptions& options) noexcept {
    const NodeTypeRegistry& registry = view.Registry();
    Allocator& allocator = registry.GetAllocator();
    const Graph* graph = view.FindGraph(graphId);
    const GraphNode* node = graph != nullptr ? view.FindNode(*graph, collapsedNode) : nullptr;
    if (node == nullptr || !registry.IsCollapsed(node->type)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Graph* subgraph = nullptr;
    for (const Graph& candidate : view.Document().graphs) {
        if (candidate.role == GraphRole::Collapsed && candidate.ownerNode == collapsedNode) {
            subgraph = &candidate;
            break;
        }
    }

    if (subgraph == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Guid inputNode;
    Guid outputNode;
    Array<Guid> inner(allocator);
    for (const GraphNode& child : subgraph->nodes) {
        if (registry.IsGraphInput(child.type)) {
            inputNode = child.id;
        } else if (registry.IsGraphOutput(child.type)) {
            outputNode = child.id;
        } else if (auto pushed = inner.TryPushBack(child.id); !pushed) {
            return pushed;
        }
    }

    // 고아 핀(경계에서 사라진 핀)의 간선·값은 이을 곳이 없으므로 펼치지 않는다(조용히 버리지
    // 않는다).
    if (!node->retainedPins.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const GraphNode& child : subgraph->nodes) {
        if (registry.IsBoundary(child.type) && !child.retainedPins.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    // 끊을 간선: 부모 쪽 Graph.Collapsed 간선과 하위 그래프 쪽 경계 노드 간선.
    Array<GraphEdge> outsideEdges(allocator);
    Array<GraphEdge> insideEdges(allocator);
    for (const GraphEdge& edge : graph->edges) {
        if (edge.fromNode == collapsedNode || edge.toNode == collapsedNode) {
            if (auto pushed = outsideEdges.TryPushBack(edge); !pushed) {
                return pushed;
            }
        }
    }

    for (const GraphEdge& edge : subgraph->edges) {
        if (edge.fromNode == inputNode || edge.toNode == outputNode) {
            if (auto pushed = insideEdges.TryPushBack(edge); !pushed) {
                return pushed;
            }
        }
    }

    for (const GraphEdge& edge : outsideEdges) {
        if (auto added = out.Disconnect(graphId, edge); !added) {
            return added;
        }
    }

    for (const GraphEdge& edge : insideEdges) {
        if (auto added = out.Disconnect(subgraph->id, edge); !added) {
            return added;
        }
    }

    if (!inner.IsEmpty()) {
        if (auto added = out.MoveNodesToGraph(subgraph->id, inner.View(), graphId); !added) {
            return added;
        }
    }

    // 안의 것들의 평균이 접힌 노드의 자리에 오게 옮긴다.
    const GraphLayout* const inside = FoldFindGraph(options.layout, subgraph->id);
    const NodeLayout* const origin =
        FoldFindLayout(FoldFindGraph(options.layout, graphId), collapsedNode);
    if (inside != nullptr) {
        FoldPlaces moved;
        for (const Guid& id : inner) {
            if (const NodeLayout* position = FoldFindLayout(inside, id); position != nullptr) {
                moved.Add(position->position);
            }
        }

        for (const CommentBox& comment : inside->comments) {
            moved.Add(comment.position);
        }

        const Vec2 shift = origin != nullptr ? origin->position - moved.Average() : Vec2{};
        for (const Guid& id : inner) {
            const NodeLayout* const position = FoldFindLayout(inside, id);
            if (position == nullptr) {
                continue;
            }

            NodeLayout next(allocator);
            if (auto cloned = CloneNodeLayout(*position, next); !cloned) {
                return cloned;
            }

            next.position = FoldSnap(position->position + shift, options.gridSize);
            if (auto added = out.SetLayout(graphId, id, next); !added) {
                return added;
            }
        }

        for (const CommentBox& comment : inside->comments) {
            CommentBox next(allocator);
            if (auto cloned = CloneCommentBox(comment, next); !cloned) {
                return cloned;
            }

            next.position = FoldSnap(comment.position + shift, options.gridSize);
            auto added = out.RemoveComment(subgraph->id, comment.id);
            if (added) {
                added = out.AddComment(graphId, next);
            }

            if (!added) {
                return added;
            }
        }
    }

    // 하위 그래프(이제 경계 노드만)는 Graph.Collapsed를 지울 때 연쇄로 지워진다.
    if (auto added = out.RemoveNodes(graphId, Span<const Guid>(&collapsedNode, 1)); !added) {
        return added;
    }

    // 경계 핀마다 바깥 끝 × 안쪽 끝을 다시 잇는다. Graph.Input에서 Graph.Output으로 바로 가는 간선
    // (그대로 지나는 경계)은 바깥 시작 × 그 출력 키의 바깥 끝으로 잇는다.
    const auto connectThrough = [&](Guid from, Name fromPin,
                                    Name outputKey) noexcept -> Result<void> {
        for (const GraphEdge& outside : outsideEdges) {
            if (outside.fromNode == collapsedNode && outside.fromPin == outputKey) {
                if (auto added = out.Connect(
                        graphId, FoldEdge(from, fromPin, outside.toNode, outside.toPin), true);
                    !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };

    for (const GraphBoundaryPin& boundary : subgraph->inputs) {
        bool linked = false;
        for (const GraphEdge& outside : outsideEdges) {
            if (!(outside.toNode == collapsedNode) || !(outside.toPin == boundary.key)) {
                continue;
            }

            linked = true;
            for (const GraphEdge& inside : insideEdges) {
                if (!(inside.fromNode == inputNode) || !(inside.fromPin == boundary.key)) {
                    continue;
                }

                const Result<void> added =
                    inside.toNode == outputNode
                        ? connectThrough(outside.fromNode, outside.fromPin, inside.toPin)
                        : out.Connect(graphId,
                                      FoldEdge(outside.fromNode, outside.fromPin, inside.toNode,
                                               inside.toPin),
                                      true);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }

        // 바깥 간선이 없던 입력의 기본값은 안쪽 받는 핀으로 옮긴다. 받는 핀이 없거나 Hidden이거나
        // 그대로 지나는 경계면 버리고 센다.
        const PinValueEntry* value = nullptr;
        for (const PinValueEntry& entry : node->inputDefaults) {
            if (entry.pin == boundary.key) {
                value = &entry;
            }
        }

        if (linked || value == nullptr) {
            continue;
        }

        bool moved = false;
        for (const GraphEdge& inside : insideEdges) {
            if (!(inside.fromNode == inputNode) || !(inside.fromPin == boundary.key) ||
                inside.toNode == outputNode) {
                continue;
            }

            const GraphNode* target = view.FindNode(*subgraph, inside.toNode);
            PinList pins(allocator);
            const PinDescriptor* pin = nullptr;
            if (target != nullptr && view.CollectPins(*subgraph, *target, pins)) {
                pin = pins.Find(inside.toPin);
            }

            if (pin == nullptr || pin->valuePolicy == PinValuePolicy::Hidden) {
                continue;
            }

            if (auto added = out.SetInputDefault(graphId, inside.toNode, inside.toPin,
                                                 value->value.bytes.View());
                !added) {
                return added;
            }

            moved = true;
        }

        if (!moved && report != nullptr) {
            ++report->droppedDefaults;
        }
    }

    for (const GraphBoundaryPin& boundary : subgraph->outputs) {
        for (const GraphEdge& inside : insideEdges) {
            // 그대로 지나는 간선은 입력 쪽에서 이었다.
            if (!(inside.toNode == outputNode) || !(inside.toPin == boundary.key) ||
                inside.fromNode == inputNode) {
                continue;
            }

            if (auto added = connectThrough(inside.fromNode, inside.fromPin, boundary.key);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::nodegraph
