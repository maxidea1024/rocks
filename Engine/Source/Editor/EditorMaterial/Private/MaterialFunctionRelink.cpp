#include "MaterialFunctionRelink.h"

#include "GraphTools/MaterialEdgeMove.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

namespace {

// 호출 노드의 핀 하나다. 이름은 UE처럼 대소문자를 가리지 않는다.
struct CallPin {
    Name key;
    Name name;
};

// 호출 노드 하나의 바꾸기 전과 뒤의 핀이다.
struct CallPins {
    explicit CallPins(Allocator& allocator) noexcept
        : oldInputs(allocator), oldOutputs(allocator), newInputs(allocator), newOutputs(allocator) {
    }

    Guid node;
    Array<CallPin> oldInputs;
    Array<CallPin> oldOutputs;
    Array<CallPin> newInputs;
    Array<CallPin> newOutputs;
};

Result<void> ReadCallPinList(NamePool& names, nodegraph::NodePropertyReader& reader,
                             StringView field, const TypeSchema& element, StringView nameField,
                             Array<CallPin>& out) noexcept {
    auto list = reader.OpenStructArray(field, element);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto item = list.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        auto id = item.Value().ReadGuid("id", Guid{});
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        auto text = item.Value().ReadText(nameField);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        auto name = names.TryIntern(text.Value());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto key = material::MaterialGuidPinKey(names, material::MaterialFunctionCallPinPrefix,
                                                id.Value());
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (auto added = out.TryPushBack(CallPin{key.Value(), name.Value()}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadCallPins(Allocator& allocator, NamePool& names, Span<const uint8> properties,
                          Array<CallPin>& inputs, Array<CallPin>& outputs) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator, properties, GeneratedType<material::FunctionCallProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (auto read = ReadCallPinList(names, reader.Value(), "inputs",
                                    GeneratedType<material::FunctionCallInput>::Schema(),
                                    "inputName", inputs);
        !read) {
        return read;
    }

    return ReadCallPinList(names, reader.Value(), "outputs",
                           GeneratedType<material::FunctionCallOutput>::Schema(), "outputName",
                           outputs);
}

// name과 같은 이름의 첫 핀이다(없으면 null).
const CallPin* FindCallPinByName(Span<const CallPin> pins, Name name) noexcept {
    for (const CallPin& pin : pins) {
        if (pin.name == name) {
            return &pin;
        }
    }

    return nullptr;
}

const CallPin* FindCallPinByKey(Span<const CallPin> pins, Name key) noexcept {
    for (const CallPin& pin : pins) {
        if (pin.key == key) {
            return &pin;
        }
    }

    return nullptr;
}

const CallPins* FindCall(Span<const CallPins> calls, Guid node) noexcept {
    for (const CallPins& call : calls) {
        if (call.node == node) {
            return &call;
        }
    }

    return nullptr;
}

// 바뀐 호출의 출력에서 나가는 간선의 새 핀이다. 없으면 None이다.
Name MovedOutput(const CallPins& call, Name pin) noexcept {
    const CallPin* old = FindCallPinByKey(call.oldOutputs.View(), pin);
    const CallPin* moved =
        old != nullptr ? FindCallPinByName(call.newOutputs.View(), old->name) : nullptr;
    return moved != nullptr ? moved->key : Name();
}

// 옛 입력 pin의 연결을 받을 새 입력들이다(UE처럼 새 입력마다 이름이 같은 첫 옛 입력을 본다).
Result<void> MovedInputs(const CallPins& call, Name pin, Array<Name>& out) noexcept {
    for (const CallPin& input : call.newInputs) {
        const CallPin* old = FindCallPinByName(call.oldInputs.View(), input.name);
        if (old == nullptr || !(old->key == pin)) {
            continue;
        }

        if (auto added = out.TryPushBack(input.key); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// graph에서 changed의 호출에 닿은 간선을 옮기거나 끊는다.
Result<void> RelinkGraphCalls(Allocator& allocator, GraphNodePropertyChange& change,
                              const nodegraph::Graph& graph,
                              Span<const CallPins> changed) noexcept {
    Array<Name> targets(allocator);
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        const CallPins* from = FindCall(changed, edge.fromNode);
        const CallPins* to = FindCall(changed, edge.toNode);
        if (from == nullptr && to == nullptr) {
            continue;
        }

        const Name source = from != nullptr ? MovedOutput(*from, edge.fromPin) : edge.fromPin;
        targets.Clear();
        auto listed =
            to != nullptr ? MovedInputs(*to, edge.toPin, targets) : targets.TryPushBack(edge.toPin);
        if (!listed) {
            return listed;
        }

        // 두 끝의 핀이 그대로면 간선도 그대로다(함수와 그 인스턴스 사이를 바꿀 때).
        if (source == edge.fromPin && targets.Size() == 1 && targets[0] == edge.toPin) {
            continue;
        }

        // 바뀌지 않는 쪽이 고아 핀이면 마지막 간선을 끊을 때 핀도 사라진다. 새 간선을 먼저 잇고
        // 끊는다. 그 밖에는 먼저 끊는다(입력 핀은 간선을 하나만 받는다).
        const bool keepsPin =
            (from == nullptr &&
             IsRetainedMaterialPin(change.view, graph, edge.fromNode, edge.fromPin)) ||
            (to == nullptr && IsRetainedMaterialPin(change.view, graph, edge.toNode, edge.toPin));
        if (!keepsPin) {
            if (auto cut = change.before.Disconnect(graph.id, edge); !cut) {
                return cut;
            }
        }

        for (const Name target : targets) {
            if (source.IsNone()) {
                break;
            }

            nodegraph::GraphEdge moved = edge;
            moved.fromPin = source;
            moved.toPin = target;
            if (auto joined = change.after.InsertEdge(graph.id, moved); !joined) {
                return joined;
            }
        }

        if (keepsPin) {
            if (auto cut = change.after.Disconnect(graph.id, edge); !cut) {
                return cut;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RelinkMaterialFunctionCalls(Allocator& allocator, NamePool& names,
                                         GraphNodePropertyChange& change,
                                         Span<const usize> calls) noexcept {
    Array<CallPins> changed(allocator);
    for (const usize index : calls) {
        const GraphNodePropertyEdit& edit = change.nodes[index];
        const nodegraph::Graph* graph = change.view.FindGraph(edit.place.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? change.view.FindNode(*graph, edit.place.node) : nullptr;
        if (node == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        CallPins pins(allocator);
        pins.node = edit.place.node;
        if (auto read = ReadCallPins(allocator, names, node->properties.bytes.View(),
                                     pins.oldInputs, pins.oldOutputs);
            !read) {
            return read;
        }

        if (auto read = ReadCallPins(allocator, names, edit.properties.View(), pins.newInputs,
                                     pins.newOutputs);
            !read) {
            return read;
        }

        if (auto added = changed.TryPushBack(Move(pins)); !added) {
            return added;
        }
    }

    for (const nodegraph::Graph& graph : change.view.Document().graphs) {
        if (auto linked = RelinkGraphCalls(allocator, change, graph, changed.View()); !linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
