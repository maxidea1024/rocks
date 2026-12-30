#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialReroutes.h"

#include "MaterialEdgeMove.h"
#include "MaterialNodeDraft.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialReroute.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteDeclarationProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteDeclarationProperties.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

using material::MaterialRerouteDeclarationNodeTypeName;
using material::MaterialRerouteUsageNodeTypeName;
using nodegraph::PinDirection;

constexpr StringView RerouteNameField = "name";
// UE가 새 노드를 놓는 거리다.
constexpr float RerouteSplitOffset = 50.0f;
constexpr float RerouteUsageSpacing = 50.0f;
constexpr float RerouteNewUsageOffset = 150.0f;

bool IsNodeType(const nodegraph::GraphReadView& view, Name type, StringView name) noexcept {
    const auto known = view.Registry().Names().TryFind(name);
    return known && !known.Value().IsNone() && type == known.Value();
}

// 문서에서 id가 declaration인 선언의 자리다. 없으면 두 id가 모두 0이다.
MaterialNodePlace PlaceOfDeclaration(const nodegraph::GraphReadView& view,
                                     Guid declaration) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        const nodegraph::GraphNode* node = view.FindNode(graph, declaration);
        if (node != nullptr &&
            IsNodeType(view, node->type, MaterialRerouteDeclarationNodeTypeName)) {
            return {graph.id, node->id};
        }
    }

    return {};
}

// node의 direction 쪽 첫 핀이다. 재경유 노드들은 쪽마다 핀이 하나다.
Result<Name> RerouteFirstPin(const MaterialGraphEditContext& context, const nodegraph::Graph& graph,
                             const nodegraph::GraphNode& node, PinDirection direction) noexcept {
    nodegraph::PinList pins(context.allocator);
    if (auto collected = context.view.CollectPins(graph, node, pins); !collected) {
        return Result<Name>::Failure(collected.Error());
    }

    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (pin.direction == direction) {
            return Result<Name>::Success(Name(pin.key));
        }
    }

    return Result<Name>::Failure(ErrorCode::NotFound);
}

// 선언 Record의 이름만 바꾼다. properties는 성공했을 때만 바뀐다.
Result<void> WriteDeclarationName(Allocator& allocator, StringView name,
                                  Array<uint8>& properties) noexcept {
    const TypeSchema& schema = GeneratedType<material::NamedRerouteDeclarationProperties>::Schema();
    auto reader = nodegraph::NodePropertyReader::Open(allocator, properties.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    const StringView replaced[] = {RerouteNameField};
    Result<void> written = writer.WriteText(RerouteNameField, name);
    if (written) {
        written = writer.CopyFieldsExcept(reader.Value(), replaced);
    }

    if (!written) {
        return written;
    }

    auto record = writer.Finish();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    properties = Move(record.Value());
    return Result<void>::Success();
}

// declaration을 가리키는 사용 노드의 Record다.
Result<void> WriteUsage(Allocator& allocator, Guid declaration, Array<uint8>& properties) noexcept {
    nodegraph::NodePropertyWriter writer(
        allocator, GeneratedType<material::NamedRerouteUsageProperties>::Schema());
    if (auto written = writer.WriteGuid(material::MaterialRerouteDeclarationField, declaration);
        !written) {
        return written;
    }

    auto record = writer.Finish();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    properties = Move(record.Value());
    return Result<void>::Success();
}

// declaration을 가리키는 사용 노드를 position에 넣고 그 노드를 준다.
Result<void> InsertUsage(const MaterialGraphEditContext& context, Guid declaration, Vec2 position,
                         MaterialNodeDraft& out, nodegraph::GraphCommandList& commands) noexcept {
    if (auto made = MakeMaterialNodeDraft(context, MaterialRerouteUsageNodeTypeName, position, out);
        !made) {
        return made;
    }

    if (auto written = WriteUsage(context.allocator, declaration, out.node.properties.bytes);
        !written) {
        return written;
    }

    return commands.InsertNode(context.graph, out.node, out.layout);
}

} // namespace

Result<Guid> ReadRerouteDeclaration(const nodegraph::GraphNode& usage,
                                    Allocator& allocator) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator, usage.properties.bytes.View(),
        GeneratedType<material::NamedRerouteUsageProperties>::Schema());
    return reader ? reader.Value().ReadGuid(material::MaterialRerouteDeclarationField, Guid{})
                  : Result<Guid>::Failure(reader.Error());
}

Result<void> CollectRerouteUsages(const nodegraph::GraphReadView& view, Guid declaration,
                                  Allocator& allocator, Array<MaterialNodePlace>& out) noexcept {
    out.Clear();
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!IsNodeType(view, node.type, MaterialRerouteUsageNodeTypeName)) {
                continue;
            }

            const Result<Guid> target = ReadRerouteDeclaration(node, allocator);
            if (!target) {
                return Result<void>::Failure(target.Error());
            }

            if (!(target.Value() == declaration)) {
                continue;
            }

            if (auto pushed = out.TryPushBack({graph.id, node.id}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<MaterialNodePlace> FindRerouteDeclaration(const nodegraph::GraphReadView& view, Guid graph,
                                                 Guid node, Allocator& allocator) noexcept {
    using Out = Result<MaterialNodePlace>;
    const nodegraph::Graph* shown = view.FindGraph(graph);
    const nodegraph::GraphNode* found = shown != nullptr ? view.FindNode(*shown, node) : nullptr;
    if (found == nullptr) {
        return Out::Success({});
    }

    if (IsNodeType(view, found->type, MaterialRerouteDeclarationNodeTypeName)) {
        return Out::Success({graph, node});
    }

    if (!IsNodeType(view, found->type, MaterialRerouteUsageNodeTypeName)) {
        return Out::Success({});
    }

    const Result<Guid> target = ReadRerouteDeclaration(*found, allocator);
    if (!target) {
        return Out::Failure(target.Error());
    }

    return Out::Success(PlaceOfDeclaration(view, target.Value()));
}

Result<bool> FillNewRerouteUsage(const nodegraph::GraphReadView& view, Allocator& allocator,
                                 const material::MaterialNodeCatalog& catalog,
                                 const nodegraph::GraphNodePrepareArgs& args,
                                 Array<uint8>& properties) noexcept {
    const material::MaterialNodeDefinition* definition = catalog.Find(args.type.type);
    if (definition == nullptr || definition->type != MaterialRerouteUsageNodeTypeName ||
        args.hostItem == Guid{}) {
        return Result<bool>::Success(false);
    }

    if (PlaceOfDeclaration(view, args.hostItem).node == Guid{}) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    const Result<void> written = WriteUsage(allocator, args.hostItem, properties);
    return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
}

Result<void> KeepRerouteNamesUnique(Allocator& allocator,
                                    GraphNodePropertyChange& change) noexcept {
    const auto isDeclaration = [&change](const GraphNodePropertyEdit& edit) noexcept {
        const nodegraph::Graph* graph = change.view.FindGraph(edit.place.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? change.view.FindNode(*graph, edit.place.node) : nullptr;
        return node != nullptr &&
               IsNodeType(change.view, node->type, MaterialRerouteDeclarationNodeTypeName);
    };
    Array<material::MaterialRerouteDeclaration> declarations(allocator);
    bool isCollected = false;
    for (GraphNodePropertyEdit& edit : change.nodes) {
        if (!isDeclaration(edit)) {
            continue;
        }

        if (!isCollected) {
            if (auto read = material::CollectMaterialReroutes(change.view, allocator, declarations);
                !read) {
                return read;
            }

            isCollected = true;
        }

        auto reader = nodegraph::NodePropertyReader::Open(
            allocator, edit.properties.View(),
            GeneratedType<material::NamedRerouteDeclarationProperties>::Schema());
        auto name = reader ? reader.Value().ReadText(RerouteNameField)
                           : Result<StringView>::Failure(reader.Error());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        material::MaterialRerouteDeclaration* stored = nullptr;
        for (material::MaterialRerouteDeclaration& declaration : declarations) {
            if (declaration.node == edit.place.node) {
                stored = &declaration;
            }
        }

        // 이름을 바꾸지 않은 편집은 그대로 둔다(옛 문서의 겹친 이름도 고치지 않는다).
        if (stored == nullptr || stored->name.View() == name.Value()) {
            continue;
        }

        StringBuilder<> unique(allocator);
        Result<void> kept = material::MakeMaterialRerouteName(declarations.View(), edit.place.node,
                                                              name.Value(), allocator, unique);
        if (kept && unique.View() != name.Value()) {
            kept = WriteDeclarationName(allocator, unique.View(), edit.properties);
        }

        // 함께 고치는 다음 선언은 새 이름을 피한다.
        if (kept) {
            kept = stored->name.TryAssign(unique.View());
        }

        if (!kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<Guid> BuildNamedReroute(const MaterialGraphEditContext& context, Guid reroute,
                               nodegraph::GraphCommandList& commands) noexcept {
    using Out = Result<Guid>;
    Allocator& allocator = context.allocator;
    const nodegraph::Graph* graph = context.view.FindGraph(context.graph);
    const nodegraph::GraphNode* node =
        graph != nullptr ? context.view.FindNode(*graph, reroute) : nullptr;
    if (node == nullptr || !context.view.Registry().IsReroute(node->type)) {
        return Out::Failure(ErrorCode::NotFound);
    }

    const Vec2 place = MaterialNodePosition(context, reroute);
    MaterialNodeDraft declaration(allocator);
    Result<void> made = MakeMaterialNodeDraft(context, MaterialRerouteDeclarationNodeTypeName,
                                              {place.x - RerouteSplitOffset, place.y}, declaration);
    if (made) {
        made = commands.InsertNode(graph->id, declaration.node, declaration.layout);
    }

    // 사용 노드는 받는 노드의 세로 차례로 선다.
    Array<nodegraph::GraphEdge> outgoing(allocator);
    if (made) {
        made = context.view.CollectEdgesFrom(*graph, reroute, Name(), outgoing);
    }

    if (!made) {
        return Out::Failure(made.Error());
    }

    const Result<Name> input =
        RerouteFirstPin(context, *graph, declaration.node, PinDirection::Input);
    if (!input) {
        return Out::Failure(input.Error());
    }

    for (const nodegraph::GraphEdge& edge : context.view.EdgesInto(*graph, reroute)) {
        nodegraph::GraphEdge moved = edge;
        moved.toNode = declaration.node.id;
        moved.toPin = input.Value();
        if (auto done = MoveMaterialEdge(context.view, *graph, edge, moved, commands); !done) {
            return Out::Failure(done.Error());
        }
    }

    algo::Sort(outgoing.View(), [&context](const nodegraph::GraphEdge& left,
                                           const nodegraph::GraphEdge& right) noexcept {
        const float leftY = MaterialNodePosition(context, left.toNode).y;
        const float rightY = MaterialNodePosition(context, right.toNode).y;
        return leftY != rightY                         ? leftY < rightY
               : left.toNode.high != right.toNode.high ? left.toNode.high < right.toNode.high
                                                       : left.toNode.low < right.toNode.low;
    });
    const float middle = static_cast<float>(outgoing.Size()) * 0.5f - 0.5f;
    for (usize index = 0; index < outgoing.Size(); ++index) {
        const float offset = (static_cast<float>(index) - middle) * RerouteUsageSpacing;
        MaterialNodeDraft usage(allocator);
        if (auto inserted =
                InsertUsage(context, declaration.node.id,
                            {place.x + RerouteSplitOffset, place.y + offset}, usage, commands);
            !inserted) {
            return Out::Failure(inserted.Error());
        }

        const Result<Name> output =
            RerouteFirstPin(context, *graph, usage.node, PinDirection::Output);
        if (!output) {
            return Out::Failure(output.Error());
        }

        nodegraph::GraphEdge moved = outgoing[index];
        moved.fromNode = usage.node.id;
        moved.fromPin = output.Value();
        if (auto done = MoveMaterialEdge(context.view, *graph, outgoing[index], moved, commands);
            !done) {
            return Out::Failure(done.Error());
        }
    }

    const Result<void> removed = commands.RemoveNodes(graph->id, Span<const Guid>(&reroute, 1));
    return removed ? Out::Success(Guid(declaration.node.id)) : Out::Failure(removed.Error());
}

Result<Guid> BuildPlainReroute(const MaterialGraphEditContext& context, Guid node,
                               nodegraph::GraphCommandList& commands) noexcept {
    using Out = Result<Guid>;
    Allocator& allocator = context.allocator;
    const nodegraph::Graph* graph = context.view.FindGraph(context.graph);
    const auto declaration = FindRerouteDeclaration(context.view, context.graph, node, allocator);
    if (!declaration) {
        return Out::Failure(declaration.Error());
    }

    if (graph == nullptr || declaration.Value().node == Guid{}) {
        return Out::Failure(ErrorCode::NotFound);
    }

    Array<MaterialNodePlace> usages(allocator);
    if (auto collected =
            CollectRerouteUsages(context.view, declaration.Value().node, allocator, usages);
        !collected) {
        return Out::Failure(collected.Error());
    }

    // 재경유 하나는 다른 그래프의 노드에 이을 수 없다.
    bool isInside = declaration.Value().graph == context.graph;
    Array<Guid> old(allocator);
    Result<void> made = old.TryPushBack(declaration.Value().node);
    for (const MaterialNodePlace& usage : usages) {
        isInside = isInside && usage.graph == context.graph;
        if (made) {
            made = old.TryPushBack(usage.node);
        }
    }

    if (!made) {
        return Out::Failure(made.Error());
    }

    if (!isInside) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    const Vec2 place = MaterialNodePosition(context, declaration.Value().node);
    MaterialNodeDraft reroute(allocator);
    made = MakeMaterialNodeDraft(context, nodegraph::RerouteNodeTypeName,
                                 {place.x + RerouteSplitOffset, place.y}, reroute);
    if (made) {
        made = commands.InsertNode(graph->id, reroute.node, reroute.layout);
    }

    if (!made) {
        return Out::Failure(made.Error());
    }

    const Result<Name> input = RerouteFirstPin(context, *graph, reroute.node, PinDirection::Input);
    const Result<Name> output =
        RerouteFirstPin(context, *graph, reroute.node, PinDirection::Output);
    if (!input || !output) {
        return Out::Failure(input ? output.Error() : input.Error());
    }

    const auto isOld = [&old](Guid id) noexcept {
        for (const Guid& candidate : old) {
            if (candidate == id) {
                return true;
            }
        }

        return false;
    };
    for (const nodegraph::GraphEdge& edge : graph->edges) {
        const bool leaves = isOld(edge.fromNode);
        const bool enters = isOld(edge.toNode);
        // 옛 노드끼리의 연결(선언이 제 사용을 받음)은 순환이라 옛 노드와 함께 버린다.
        if (leaves == enters) {
            continue;
        }

        nodegraph::GraphEdge moved = edge;
        if (leaves) {
            moved.fromNode = reroute.node.id;
            moved.fromPin = output.Value();
        } else {
            moved.toNode = reroute.node.id;
            moved.toPin = input.Value();
        }

        if (auto done = MoveMaterialEdge(context.view, *graph, edge, moved, commands); !done) {
            return Out::Failure(done.Error());
        }
    }

    const Result<void> removed = commands.RemoveNodes(graph->id, old.View());
    return removed ? Out::Success(Guid(reroute.node.id)) : Out::Failure(removed.Error());
}

Result<Guid> BuildRerouteUsage(const MaterialGraphEditContext& context, Guid declaration,
                               nodegraph::GraphCommandList& commands) noexcept {
    const nodegraph::GraphNode* node = FindMaterialNode(context, declaration);
    if (node == nullptr ||
        !IsNodeType(context.view, node->type, MaterialRerouteDeclarationNodeTypeName)) {
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    const Vec2 place = MaterialNodePosition(context, declaration);
    MaterialNodeDraft usage(context.allocator);
    const Result<void> made = InsertUsage(
        context, declaration, {place.x + RerouteNewUsageOffset, place.y}, usage, commands);
    return made ? Result<Guid>::Success(Guid(usage.node.id)) : Result<Guid>::Failure(made.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
