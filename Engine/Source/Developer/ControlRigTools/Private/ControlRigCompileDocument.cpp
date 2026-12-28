#include "ControlRigCompileDocument.h"

#include "ControlRigCompileLibrary.h"
#include "ControlRigFunctionPinRecord.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCallFunctionProperties.generated.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigConstantProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigFunctionPin.generated.h>
#include <ControlRigTools/ControlRigFunctionPinKey.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Platform/Memory.h>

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

Result<void> ControlRigCompileDocument::BeginEdit() noexcept {
    if (isPrepared_) {
        return Result<void>::Success();
    }

    isPrepared_ = true;
    return nodegraph::CloneGraphDocument(source_, prepared_);
}

Result<void> ControlRigCompileDocument::Prepare(const ControlRigCompileLibrary& library) noexcept {
    NamePool& names = library.Input().registry.Names();
    const BoundaryTypes types(names);
    const Name callType = library.Input().catalog.FindName(ControlRigCallFunctionNodeKey);
    for (usize graph = 0; graph < source_.graphs.Size(); ++graph) {
        const Array<nodegraph::GraphNode>& nodes = source_.graphs[graph].nodes;
        for (usize node = 0; node < nodes.Size(); ++node) {
            auto edited = nodes[node].type == callType   ? RefreshCall(library, graph, node)
                          : types.HasValues(nodes[node]) ? MoveValues(library, graph, nodes[node])
                                                         : Result<void>::Success();
            if (!edited) {
                return edited;
            }
        }
    }

    if (values_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 노드를 더했다. 찾기는 정규 순서를 쓴다.
    if (auto sorted =
            nodegraph::CanonicalizeGraphDocument(prepared_, nullptr, names, values_.GetAllocator());
        !sorted) {
        return sorted;
    }

    algo::Sort(values_.View(), [](const WrittenValue& left, const WrittenValue& right) noexcept {
        return GuidLess(left.node, right.node);
    });
    return Result<void>::Success();
}

Result<void> ControlRigCompileDocument::RefreshCall(const ControlRigCompileLibrary& library,
                                                    usize graph, usize node) noexcept {
    Allocator& allocator = values_.GetAllocator();
    const nodegraph::GraphNode& call = source_.graphs[graph].nodes[node];
    const Span<const uint8> properties = call.properties.bytes.View();
    // 읽을 수 없는 노드와 없는 함수는 그대로 둔다. 이벤트에서 닿으면 컴파일이 진단한다.
    const auto isIgnored = [](ErrorCode error) noexcept { return error != ErrorCode::OutOfMemory; };
    auto reader = OpenRigNodeProperties(GeneratedType<ControlRigCallFunctionProperties>::Schema(),
                                        properties, allocator);
    auto rig =
        reader ? reader.Value().ReadGuid("rig", Guid{}) : Result<Guid>::Failure(reader.Error());
    auto function =
        rig ? reader.Value().ReadGuid("function", Guid{}) : Result<Guid>::Failure(rig.Error());
    if (!function) {
        return isIgnored(function.Error()) ? Result<void>::Success()
                                           : Result<void>::Failure(function.Error());
    }

    const nodegraph::GraphDocument* const document = library.Find(rig.Value(), *this);
    if (document == nullptr) {
        return Result<void>::Success();
    }

    const ControlRigFunctionNodes found =
        FindControlRigFunction(*document, function.Value(), library.Input().catalog);
    if (!found.isValid) {
        return Result<void>::Success();
    }

    auto refreshed = RefreshControlRigFunctionCall(properties, found, allocator);
    if (!refreshed) {
        return isIgnored(refreshed.Error()) ? Result<void>::Success()
                                            : Result<void>::Failure(refreshed.Error());
    }

    const Array<uint8>& bytes = refreshed.Value();
    if (bytes.Size() == properties.Size() &&
        platform::MemoryCompare(bytes.Data(), properties.Data(), bytes.Size()) == 0) {
        return Result<void>::Success();
    }

    if (auto begun = BeginEdit(); !begun) {
        return begun;
    }

    nodegraph::GraphNode& edited = prepared_.graphs[graph].nodes[node];
    edited.properties.bytes = Move(refreshed.Value());
    return DropValues(library, properties, edited);
}

Result<void> ControlRigCompileDocument::DropValues(const ControlRigCompileLibrary& library,
                                                   Span<const uint8> properties,
                                                   nodegraph::GraphNode& node) noexcept {
    if (node.inputDefaults.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = values_.GetAllocator();
    NamePool& names = library.Input().registry.Names();
    // 글이 가리키는 reader가 살아 있는 동안만 쓴다.
    const auto open = [&](Span<const uint8> bytes) noexcept {
        auto reader = OpenRigNodeProperties(
            GeneratedType<ControlRigCallFunctionProperties>::Schema(), bytes, allocator);
        return reader ? reader.Value().OpenStructArray(
                            "inputs", GeneratedType<ControlRigFunctionPin>::Schema())
                      : Result<nodegraph::NodePropertyList>::Failure(reader.Error());
    };
    const auto read = [](nodegraph::NodePropertyList& list, usize index) noexcept {
        auto pin = list.Element(index);
        return pin ? ControlRigFunctionPinRecord::Read(pin.Value())
                   : Result<ControlRigFunctionPinRecord>::Failure(pin.Error());
    };
    auto before = open(properties);
    auto after = open(node.properties.bytes.View());
    if (!before || !after) {
        const ErrorCode error = !before ? before.Error() : after.Error();
        return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error)
                                               : Result<void>::Success();
    }

    for (usize index = 0; index < before.Value().Count(); ++index) {
        auto old = read(before.Value(), index);
        bool isChanged = false;
        for (usize other = 0; old && other < after.Value().Count(); ++other) {
            auto now = read(after.Value(), other);
            if (!now && now.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(now.Error());
            }

            isChanged = isChanged || (now && now.Value().id == old.Value().id &&
                                      !now.Value().type.IsSame(old.Value().type));
        }

        if (!old && old.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(old.Error());
        }

        if (!isChanged) {
            continue;
        }

        auto key = names.TryIntern(ControlRigFunctionPinKey(old.Value().id).View());
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        for (usize entry = node.inputDefaults.Size(); entry-- > 0;) {
            if (!(node.inputDefaults[entry].pin == key.Value())) {
                continue;
            }

            if (auto removed = node.inputDefaults.TryRemoveAt(entry); !removed) {
                return removed;
            }

            if (auto added = dropped_.TryPushBack(DroppedValue{node.id, key.Value()}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompileDocument::MoveValues(const ControlRigCompileLibrary& library,
                                                   usize graph,
                                                   const nodegraph::GraphNode& node) noexcept {
    const nodegraph::GraphReadView view(source_, library.Input().registry);
    const nodegraph::Graph& source = source_.graphs[graph];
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

        if (auto begun = BeginEdit(); !begun) {
            return begun;
        }

        if (auto added = AddConstant(library, entry, pin->type, node, prepared_.graphs[graph]);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompileDocument::AddConstant(const ControlRigCompileLibrary& library,
                                                    const nodegraph::PinValueEntry& value,
                                                    nodegraph::PinTypeId type,
                                                    const nodegraph::GraphNode& node,
                                                    nodegraph::Graph& graph) noexcept {
    const ControlRigCatalog& catalog = library.Input().catalog;
    NamePool& names = library.Input().registry.Names();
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
