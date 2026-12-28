#include "ControlRigConversion.h"
#include "ControlRigCallTarget.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigNodePinList.h>
#include <ControlRigTools/ControlRigPinPath.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigValueRecord.h>
#include <ControlRigTools/ControlRigVariableProperties.generated.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

Result<void> CollectControlRigGraphs(const nodegraph::GraphReadView& view,
                                     const nodegraph::Graph& scope,
                                     Array<const nodegraph::Graph*>& out) noexcept {
    const usize first = out.Size();
    if (auto added = out.TryPushBack(&scope); !added) {
        return added;
    }

    for (usize index = first; index < out.Size(); ++index) {
        for (const nodegraph::Graph& graph : view.Document().graphs) {
            // 주인은 문서에 하나이므로 같은 그래프를 두 번 더하지 않는다.
            if (graph.role != nodegraph::GraphRole::Collapsed ||
                view.FindNode(*out[index], graph.ownerNode) == nullptr) {
                continue;
            }

            if (auto added = out.TryPushBack(&graph); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Span<const uint8> FindControlRigPinValue(const nodegraph::GraphNode& node, Name pin) noexcept {
    for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
        if (entry.pin == pin) {
            return entry.value.bytes.View();
        }
    }

    return {};
}

Result<bool> ChangesControlRigVariable(const ControlRigCatalog& catalog,
                                       const ControlRigGraphPin& from,
                                       const ControlRigGraphPin& target,
                                       Allocator& allocator) noexcept {
    if (from.IsNone() || from.node->type != catalog.FindName(ControlRigGetVariableNodeKey)) {
        return Result<bool>::Success(false);
    }

    ControlRigNodePinList pins(allocator, catalog.PinTypes());
    auto key = catalog.Names().Acquire(target.pin);
    if (!key) {
        return Result<bool>::Failure(key.Error());
    }

    if (auto collected = catalog.CollectPins(*target.node, allocator, pins); !collected) {
        return collected.Error() == ErrorCode::OutOfMemory
                   ? Result<bool>::Failure(collected.Error())
                   : Result<bool>::Success(false);
    }

    // 성분만 이은 것은 사본을 고친다.
    ControlRigPinPath path;
    return Result<bool>::Success(FindControlRigPin(pins.View(), key.Value().View(), path) &&
                                 path.component == RigValueComponent::Whole &&
                                 pins.View()[path.pin].pin.direction == RigPinDirection::InOut);
}

ControlRigGraphPin FindControlRigOrphan(const nodegraph::GraphReadView& view,
                                        const nodegraph::Graph& graph,
                                        const nodegraph::GraphEdge& edge, Guid moved) noexcept {
    const bool isTo = edge.fromNode == moved;
    const ControlRigGraphPin other{&graph, view.FindNode(graph, isTo ? edge.toNode : edge.fromNode),
                                   isTo ? edge.toPin : edge.fromPin};
    if (other.IsNone()) {
        return other;
    }

    for (const nodegraph::RetainedPin& pin : other.node->retainedPins) {
        if (pin.key == other.pin) {
            return other;
        }
    }

    return {};
}

Result<Array<uint8>> ControlRigPinValueOf(const ControlRigCatalog& catalog,
                                          const nodegraph::GraphNode& node, Name pin,
                                          nodegraph::PinTypeId type,
                                          Allocator& allocator) noexcept {
    using Found = Result<Array<uint8>>;
    ControlRigNodePinList pins(allocator, catalog.PinTypes());
    ControlRigPinPath path;
    auto key = catalog.Names().Acquire(pin);
    if (!key) {
        return Found::Failure(key.Error());
    }

    if (auto collected = catalog.CollectPins(node, allocator, pins); !collected) {
        return collected.Error() == ErrorCode::OutOfMemory
                   ? Found::Failure(collected.Error())
                   : Found::Success(Array<uint8>(allocator));
    }

    if (!FindControlRigPin(pins.View(), key.Value().View(), path) ||
        path.component != RigValueComponent::Whole) {
        return Found::Success(Array<uint8>(allocator));
    }

    // 다시 써서 모양을 맞춘다. 같은 값은 같은 바이트가 된다.
    const Span<const uint8> written = FindControlRigPinValue(node, pin);
    Array<double> numbers(allocator);
    Array<StringView> names(allocator);
    if (!written.IsEmpty()) {
        if (auto read = ReadControlRigValueRecord(written, allocator, numbers, names); !read) {
            return Found::Failure(read.Error());
        }
    }

    const RigValueType valueType = RigPinValueType(type);
    // 빈 값을 적었으면 노드가 아니라 타입의 기본값이다. 컴파일도 그렇게 읽는다.
    const RigPinDefault preset = written.IsEmpty()
                                     ? RigPinDefaultAs(pins.View()[path.pin].pin, valueType)
                                     : RigPinDefault::Of(valueType);
    const uint32 nameCount =
        valueType == RigValueType::Name || valueType == RigValueType::Element ? 1 : 0;
    const uint32 numberCount = RigValueLayoutOf(valueType).numberCount - nameCount;
    if (numbers.IsEmpty() && names.IsEmpty() && !IsRigArrayPinType(type) &&
        numberCount <= RigPinDefault::MaxNumbers) {
        return WriteControlRigValueRecord(Span<const double>(preset.numbers, numberCount),
                                          Span<const StringView>(&preset.name, nameCount),
                                          allocator);
    }

    return WriteControlRigValueRecord(numbers.View(), names.View(), allocator);
}

Result<ControlRigVariableUse> ControlRigVariableUse::Read(const ControlRigCatalog& catalog,
                                                          const nodegraph::GraphNode& node,
                                                          Allocator& allocator) noexcept {
    using Found = Result<ControlRigVariableUse>;
    if (node.type != catalog.FindName(ControlRigGetVariableNodeKey) &&
        node.type != catalog.FindName(ControlRigSetVariableNodeKey)) {
        return Found::Success(ControlRigVariableUse());
    }

    auto properties = OpenRigNodeProperties(GeneratedType<ControlRigVariableProperties>::Schema(),
                                            node.properties.bytes.View(), allocator);
    auto name = properties ? properties.Value().ReadText("name")
                           : Result<StringView>::Failure(properties.Error());
    auto isLocal =
        name ? properties.Value().ReadBool("isLocal", false) : Result<bool>::Failure(name.Error());
    if (!isLocal) {
        return isLocal.Error() == ErrorCode::OutOfMemory ? Found::Failure(isLocal.Error())
                                                         : Found::Success(ControlRigVariableUse());
    }

    return Found::Success(ControlRigVariableUse{name.Value(), isLocal.Value()});
}

Result<ControlRigCalledFunction>
ControlRigCalledFunction::Find(const nodegraph::GraphReadView& view,
                               const ControlRigCatalog& catalog, Guid self,
                               const ControlRigFunctionSource* functions, Guid graph, Guid call,
                               Allocator& allocator) noexcept {
    using Found = Result<ControlRigCalledFunction>;
    ControlRigCalledFunction found;
    found.graph = view.FindGraph(graph);
    found.call = found.graph != nullptr ? view.FindNode(*found.graph, call) : nullptr;
    if (found.call == nullptr ||
        found.call->type != catalog.FindName(ControlRigCallFunctionNodeKey)) {
        return Found::Failure(ErrorCode::NotFound);
    }

    auto target = ControlRigCallTarget::Read(found.call->properties.bytes.View(), allocator);
    if (!target) {
        return Found::Failure(target.Error());
    }

    found.rig = target.Value().rig == self ? Guid{} : target.Value().rig;
    found.document = found.rig == Guid{}    ? &view.Document()
                     : functions != nullptr ? functions->Find(found.rig)
                                            : nullptr;
    if (found.document != nullptr && found.document->domain == catalog.Domain()) {
        found.nodes = FindControlRigFunction(*found.document, target.Value().function, catalog);
    }

    return Found::Success(found);
}

const nodegraph::GraphLayout*
FindControlRigGraphLayout(const nodegraph::GraphDocumentLayout* layout, Guid graph) noexcept {
    if (layout != nullptr) {
        for (const nodegraph::GraphLayout& each : layout->graphs) {
            if (each.graph == graph) {
                return &each;
            }
        }
    }

    return nullptr;
}

const nodegraph::NodeLayout* FindControlRigNodeLayout(const nodegraph::GraphLayout* layout,
                                                      Guid node) noexcept {
    if (layout != nullptr) {
        for (const nodegraph::NodeLayout& each : layout->nodes) {
            if (each.node == node) {
                return &each;
            }
        }
    }

    return nullptr;
}

Result<void> InsertControlRigNode(Guid graph, const nodegraph::GraphNode& node,
                                  const nodegraph::NodeLayout* placed,
                                  nodegraph::GraphCommandList& out) noexcept {
    if (placed != nullptr) {
        // 배치의 노드는 InsertNode가 맞춘다.
        return out.InsertNode(graph, node, *placed);
    }

    nodegraph::NodeLayout origin(out.GetAllocator());
    origin.node = node.id;
    return out.InsertNode(graph, node, origin);
}

} // namespace rocks
