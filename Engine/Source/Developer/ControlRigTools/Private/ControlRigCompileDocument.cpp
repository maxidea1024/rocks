#include "ControlRigCompileDocument.h"

#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigConstantProperties.generated.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

namespace {

// 경계의 값을 가진 노드인지다. 접은 노드와 접힌 그래프의 출력이다.
class BoundaryTypes {
public:
    explicit BoundaryTypes(NamePool& names) noexcept
        : collapsed_(Find(names, nodegraph::CollapsedNodeTypeName)),
          output_(Find(names, nodegraph::GraphOutputNodeTypeName)) {
    }

    bool HasValues(const nodegraph::GraphNode& node) const noexcept {
        return !node.inputDefaults.IsEmpty() && !node.type.IsNone() &&
               (node.type == collapsed_ || node.type == output_);
    }

private:
    static Name Find(NamePool& names, StringView text) noexcept {
        auto found = names.TryFind(text);
        return found ? found.Value() : Name();
    }

    Name collapsed_;
    Name output_;
};

bool IsConnected(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                 const nodegraph::GraphNode& node, Name pin) noexcept {
    for (const nodegraph::GraphEdge& edge : view.EdgesInto(graph, node.id)) {
        if (edge.toPin == pin) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void>
ControlRigCompileDocument::Prepare(const nodegraph::GraphDocument& document,
                                   const ControlRigCatalog& catalog,
                                   const nodegraph::NodeTypeRegistry& registry) noexcept {
    source_ = &document;
    const BoundaryTypes types(registry.Names());
    bool hasValues = false;
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            hasValues = hasValues || types.HasValues(node);
        }
    }

    if (!hasValues) {
        return Result<void>::Success();
    }

    if (auto cloned = nodegraph::CloneGraphDocument(document, prepared_); !cloned) {
        return cloned;
    }

    const nodegraph::GraphReadView view(document, registry);
    for (usize index = 0; index < document.graphs.Size(); ++index) {
        const nodegraph::Graph& graph = document.graphs[index];
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!types.HasValues(node)) {
                continue;
            }

            if (auto moved = MoveValues(view, graph, node, catalog, prepared_.graphs[index]);
                !moved) {
                return moved;
            }
        }
    }

    // 찾기는 정규 순서를 쓴다.
    if (auto sorted = nodegraph::CanonicalizeGraphDocument(prepared_, nullptr, registry.Names(),
                                                           values_.GetAllocator());
        !sorted) {
        return sorted;
    }

    algo::Sort(values_.View(), [](const WrittenValue& left, const WrittenValue& right) noexcept {
        return GuidLess(left.node, right.node);
    });
    isPrepared_ = true;
    return Result<void>::Success();
}

Result<void> ControlRigCompileDocument::MoveValues(const nodegraph::GraphReadView& view,
                                                   const nodegraph::Graph& source,
                                                   const nodegraph::GraphNode& node,
                                                   const ControlRigCatalog& catalog,
                                                   nodegraph::Graph& graph) noexcept {
    nodegraph::PinList pins(values_.GetAllocator());
    if (auto collected = view.CollectPins(source, node, pins); !collected) {
        return collected;
    }

    for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
        const nodegraph::PinDescriptor* const pin = pins.Find(entry.pin);
        // 타입을 모르는 핀의 값은 옮길 수 없다. 그래프를 펼 때 받는 핀에 바로 적는다.
        if (pin == nullptr || !IsRigValuePinType(pin->type) || IsRigUnknownEnumPinType(pin->type) ||
            IsConnected(view, source, node, entry.pin)) {
            continue;
        }

        if (auto added =
                AddConstant(entry, pin->type, node, catalog, view.Registry().Names(), graph);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompileDocument::AddConstant(const nodegraph::PinValueEntry& value,
                                                    nodegraph::PinTypeId type,
                                                    const nodegraph::GraphNode& node,
                                                    const ControlRigCatalog& catalog,
                                                    NamePool& names,
                                                    nodegraph::Graph& graph) noexcept {
    Allocator& allocator = values_.GetAllocator();
    nodegraph::NodePropertyWriter writer(allocator,
                                         GeneratedType<ControlRigConstantProperties>::Schema());
    const ControlRigEnum* const enumType = catalog.PinTypes().Enum(type);
    auto typed = writer.WriteEnum("type", RigPinValueType(type));
    auto sized = writer.WriteBool("isArray", IsRigArrayPinType(type));
    auto named =
        writer.WriteText("enumType", enumType != nullptr ? enumType->name.View() : StringView());
    if (!typed || !sized || !named) {
        return !typed ? Move(typed) : !sized ? Move(sized) : Move(named);
    }

    auto properties = writer.Finish();
    // 노드의 id에서 만들므로 같은 문서에서는 언제나 같다.
    nodegraph::SeededGraphIdSource ids(values_.Size(), node.id);
    auto id = ids.Next();
    auto input = names.TryIntern("Value");
    auto output = names.TryIntern("Result");
    if (!properties || !id || !input || !output) {
        return Result<void>::Failure(!properties ? properties.Error()
                                     : !id       ? id.Error()
                                     : !input    ? input.Error()
                                                 : output.Error());
    }

    nodegraph::GraphNode constant(allocator);
    constant.id = id.Value();
    constant.type = catalog.FindName(ControlRigConstantNodeKey);
    constant.typeSchemaVersion = catalog.Find(constant.type)->Version();
    constant.properties.bytes = Move(properties.Value());
    nodegraph::PinValueEntry written(allocator);
    written.pin = input.Value();
    if (auto copied = nodegraph::CloneBytes(value.value.bytes, written.value.bytes); !copied) {
        return copied;
    }

    if (auto added = constant.inputDefaults.TryPushBack(Move(written)); !added) {
        return added;
    }

    if (auto added = graph.nodes.TryPushBack(Move(constant)); !added) {
        return added;
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = id.Value();
    edge.fromPin = output.Value();
    edge.toNode = node.id;
    edge.toPin = value.pin;
    if (auto added = graph.edges.TryPushBack(edge); !added) {
        return added;
    }

    return values_.TryPushBack(WrittenValue{id.Value(), {graph.id, node.id}, value.pin});
}

const ControlRigCompileDocument::WrittenValue*
ControlRigCompileDocument::FindValue(Guid node) const noexcept {
    const usize at =
        algo::LowerBound(values_.View(), node, [](const WrittenValue& value, Guid key) noexcept {
            return GuidLess(value.node, key);
        });
    return at < values_.Size() && values_[at].node == node ? &values_[at] : nullptr;
}

} // namespace rocks
