#pragma once

#include <ControlRigTools/Tests/ControlRigToolsTestEnv.h>

#include <ControlRig/ControlRigValue.generated.h>
#include <ControlRig/ControlRigVariable.generated.h>
#include <ControlRigTools/ControlRigCallFunctionProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionInputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigFunctionOutputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionPin.generated.h>
#include <ControlRigTools/ControlRigFunctionPinKey.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <ControlRigTools/ControlRigVariableLink.generated.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>

namespace rocks::rig_tools_test {

constexpr Guid FunctionId(uint64 number) noexcept {
    return Guid{0x5249474946554E43ull, number};
}

constexpr Guid FunctionPinId(uint64 number) noexcept {
    return Guid{0x5249475F50494E31ull, number};
}

// 번호가 number인 함수 핀의 이름이다. 함수 안에서 입력과 출력의 번호도 서로 다르다. component를
// 주면 그 성분이다. 글을 받는 곳에 바로 쓴다.
struct PinKey {
    explicit PinKey(uint64 number, char component = '\0') noexcept
        : size(ControlRigFunctionPinKey(FunctionPinId(number)).View().ByteCount()) {
        const ControlRigFunctionPinKey key(FunctionPinId(number));
        CHECK(size + 2 == sizeof(text));
        platform::MemoryCopy(text, key.View().Data(), size);
        if (component != '\0') {
            text[size++] = '.';
            text[size++] = component;
        }
    }

    operator StringView() const noexcept {
        return StringView(text, size);
    }

    char text[36];
    usize size;
};

// 다른 rig의 변수 하나를 이쪽 변수에 잇는다.
struct VariableLink {
    StringView inner;
    StringView outer;
};

// function을 부르는 노드의 속성이다. 핀은 RecordCalls가 적는다.
inline Array<uint8> CallFunctionProperties(ToolsEnv& env, Guid function, Guid rig = Guid{},
                                           Span<const VariableLink> links = {}) noexcept {
    Array<Array<uint8>> records(env.allocator);
    for (const VariableLink& link : links) {
        CHECK(
            records.TryPushBack(env.Properties<ControlRigVariableLink>([&](auto& writer) noexcept {
                CHECK(writer.WriteText("inner", link.inner));
                CHECK(writer.WriteText("outer", link.outer));
            })));
    }

    return env.Properties<ControlRigCallFunctionProperties>([&](auto& writer) noexcept {
        CHECK(writer.WriteGuid("rig", rig));
        CHECK(writer.WriteGuid("function", function));
        CHECK(writer.WriteRecordArray("variables", GeneratedType<ControlRigVariableLink>::Schema(),
                                      records.View()));
    });
}

// 부르는 노드에 함수의 지금 이름과 핀을 적는다. 편집기가 저장한 문서의 모양이다. 이미 적힌 노드와
// 함수가 없는 노드는 그대로 둔다. all이면 적힌 노드도 다시 적는다. own은 이 문서의 에셋이다.
inline void RecordCalls(GraphScene& scene, Guid own, const ControlRigFunctionSource* source,
                        bool all = false) noexcept {
    ToolsEnv& env = scene.env;
    for (nodegraph::Graph& graph : scene.document.graphs) {
        for (nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.type == env.N(ControlRigCallFunctionNodeKey))) {
                continue;
            }

            auto properties =
                OpenRigNodeProperties(GeneratedType<ControlRigCallFunctionProperties>::Schema(),
                                      node.properties.bytes.View(), env.allocator);
            CHECK(properties);
            auto rig = properties.Value().ReadGuid("rig", Guid{});
            auto function = properties.Value().ReadGuid("function", Guid{});
            auto name = properties.Value().ReadText("name");
            CHECK(rig && function && name);
            if (!name.Value().IsEmpty() && !all) {
                continue;
            }

            const bool isOwn = rig.Value() == Guid{} || rig.Value() == own;
            const nodegraph::GraphDocument* const document = isOwn ? &scene.document
                                                             : source != nullptr
                                                                 ? source->Find(rig.Value())
                                                                 : nullptr;
            if (document == nullptr) {
                continue;
            }

            const ControlRigFunctionNodes found =
                FindControlRigFunction(*document, function.Value(), env.Catalog());
            if (!found.isValid) {
                continue;
            }

            auto recorded =
                RefreshControlRigFunctionCall(node.properties.bytes.View(), found, env.allocator);
            CHECK(recorded);
            node.properties.bytes = Move(recorded.Value());
        }
    }
}

// 함수 그래프 하나를 만드는 도우미다. 실행 노드는 Join과 Step이 앞의 것에 이어 붙인다. Store가
// 속성을 적고 문서에 넣는다. 그 뒤에는 쓰지 않는다.
struct FunctionGraph {
    FunctionGraph(GraphScene& target, uint64 number, bool isPureFunction = false) noexcept
        : scene(target), env(target.env), graph(target.env.allocator), inputs(env.allocator),
          outputs(env.allocator), locals(env.allocator), isPure(isPureFunction) {
        graph.id = FunctionId(number);
        graph.role = nodegraph::GraphRole::DomainDefined;
        graph.domainRole = ControlRigFunctionGraphRole;
        entry = Add(ControlRigFunctionInputNodeKey);
        exit = Add(ControlRigFunctionOutputNodeKey);
        From(entry, "Then");
    }

    Array<uint8> Value(Span<const double> numbers, Span<const StringView> texts) const noexcept {
        auto record = WriteControlRigValueRecord(numbers, texts, env.allocator);
        CHECK(record);
        return Move(record.Value());
    }

    Array<uint8> Pin(uint64 number, RigValueType type, bool isArray, Span<const double> numbers,
                     Span<const StringView> texts) const noexcept {
        const Array<uint8> value = Value(numbers, texts);
        return env.Properties<ControlRigFunctionPin>([&](auto& writer) noexcept {
            CHECK(writer.WriteGuid("id", FunctionPinId(number)));
            CHECK(writer.WriteText("name", pinName));
            CHECK(writer.WriteEnum("type", type));
            CHECK(writer.WriteBool("isArray", isArray));
            CHECK(writer.WriteRecord("defaultValue", GeneratedType<ControlRigValue>::Schema(),
                                     value.View()));
        });
    }

    void Input(uint64 number, RigValueType type = RigValueType::Float, bool isArray = false,
               Span<const double> numbers = {}, Span<const StringView> texts = {}) noexcept {
        CHECK(inputs.TryPushBack(Pin(number, type, isArray, numbers, texts)));
    }

    void Output(uint64 number, RigValueType type = RigValueType::Float, bool isArray = false,
                Span<const double> numbers = {}, Span<const StringView> texts = {}) noexcept {
        CHECK(outputs.TryPushBack(Pin(number, type, isArray, numbers, texts)));
    }

    void Local(StringView localName, RigValueType type, bool isArray = false,
               Span<const double> numbers = {}) noexcept {
        const Array<uint8> value = Value(numbers, {});
        CHECK(locals.TryPushBack(env.Properties<ControlRigVariable>([&](auto& writer) noexcept {
            CHECK(writer.WriteText("name", localName));
            CHECK(writer.WriteEnum("type", type));
            CHECK(writer.WriteBool("isArray", isArray));
            CHECK(writer.WriteRecord("defaultValue", GeneratedType<ControlRigValue>::Schema(),
                                     value.View()));
        })));
    }

    Guid Add(StringView type) noexcept {
        const ControlRigCatalogNode* const found = env.Catalog().Find(env.N(type));
        if (found == nullptr || found->Properties() == nullptr) {
            return Add(type, Array<uint8>(env.allocator));
        }

        nodegraph::NodePropertyWriter writer(env.allocator, found->Properties()());
        auto bytes = writer.Finish();
        CHECK(bytes);
        return Add(type, bytes.Value());
    }

    Guid Add(StringView type, const Array<uint8>& properties) noexcept {
        return scene.AddTo(graph, type, properties);
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        scene.ConnectIn(graph, from, fromPin, to, toPin);
    }

    void SetNumber(Guid node, StringView pin, double value) noexcept {
        scene.SetPinIn(graph, node, pin, Span<const double>(&value, 1));
    }

    void From(Guid node, StringView pin) noexcept {
        lineNode = node;
        linePin = pin;
    }

    Guid Join(Guid node, StringView next = "Then") noexcept {
        Connect(lineNode, linePin, node, "Execute");
        From(node, next);
        return node;
    }

    Guid Step(StringView type) noexcept {
        return Join(Add(type));
    }

    // 변수 노드의 속성이다.
    Array<uint8> VariableNode(StringView variable, RigValueType type, bool isArray,
                              bool isLocal) const noexcept {
        return env.Properties<ControlRigVariableProperties>([&](auto& writer) noexcept {
            CHECK(writer.WriteText("name", variable));
            CHECK(writer.WriteEnum("type", type));
            CHECK(writer.WriteBool("isArray", isArray));
            CHECK(writer.WriteBool("isLocal", isLocal));
        });
    }

    Guid Get(StringView variable, RigValueType type = RigValueType::Float,
             bool isArray = false) noexcept {
        return Add(ControlRigGetVariableNodeKey, VariableNode(variable, type, isArray, false));
    }

    Guid GetLocal(StringView variable, RigValueType type = RigValueType::Float,
                  bool isArray = false) noexcept {
        return Add(ControlRigGetVariableNodeKey, VariableNode(variable, type, isArray, true));
    }

    Guid Set(StringView variable, bool isLocal = false,
             RigValueType type = RigValueType::Float) noexcept {
        return Join(
            Add(ControlRigSetVariableNodeKey, VariableNode(variable, type, false, isLocal)));
    }

    // rig의 변수 log에 값을 더하는 노드를 잇는다.
    Guid LogNode() noexcept {
        const Guid node = Step("Test.Append");
        Connect(Get("log", RigValueType::Float, true), "Value", node, "Values");
        return node;
    }

    Guid Log(Guid from, StringView pin) noexcept {
        const Guid node = LogNode();
        Connect(from, pin, node, "Value");
        return node;
    }

    // 실행 줄을 Function Output에 잇는다.
    void Return() noexcept {
        Connect(lineNode, linePin, exit, "Execute");
    }

    // from의 pin을 출력 number로 하고 실행 줄을 끝낸다.
    void Return(uint64 number, Guid from, StringView pin) noexcept {
        Connect(from, pin, exit, PinKey(number));
        Return();
    }

    // 다른 함수를 부르는 노드를 더한다.
    Guid Call(uint64 function, Guid rig = Guid{}, Span<const VariableLink> links = {}) noexcept {
        return Add(ControlRigCallFunctionNodeKey,
                   CallFunctionProperties(env, FunctionId(function), rig, links));
    }

    void Store() noexcept {
        nodegraph::GraphNode& first = GraphScene::NodeIn(graph, entry);
        first.properties.bytes =
            env.Properties<ControlRigFunctionInputProperties>([&](auto& writer) noexcept {
                CHECK(writer.WriteText("name", name));
                CHECK(writer.WriteBool("isPublic", isPublic));
                CHECK(writer.WriteBool("isPure", isPure));
                CHECK(writer.WriteRecordArray(
                    "inputs", GeneratedType<ControlRigFunctionPin>::Schema(), inputs.View()));
                CHECK(writer.WriteRecordArray("locals", GeneratedType<ControlRigVariable>::Schema(),
                                              locals.View()));
            });
        nodegraph::GraphNode& last = GraphScene::NodeIn(graph, exit);
        last.properties.bytes =
            env.Properties<ControlRigFunctionOutputProperties>([&](auto& writer) noexcept {
                CHECK(writer.WriteBool("isPure", isPure != isExitDifferent));
                CHECK(writer.WriteRecordArray(
                    "outputs", GeneratedType<ControlRigFunctionPin>::Schema(), outputs.View()));
            });
        if (!hasExit) {
            CHECK(graph.nodes[1].id == exit && graph.nodes.TryRemoveAt(1));
        }

        CHECK(scene.document.graphs.TryPushBack(Move(graph)));
    }

    GraphScene& scene;
    ToolsEnv& env;
    nodegraph::Graph graph;
    Array<Array<uint8>> inputs;
    Array<Array<uint8>> outputs;
    Array<Array<uint8>> locals;
    StringView name = "Reach";
    // 다음에 더하는 핀의 이름이다.
    StringView pinName = "Amount";
    bool isPublic = true;
    bool isPure = false;
    // 거짓이면 Function Output을 두지 않는다.
    bool hasExit = true;
    // Function Output의 Pure를 틀리게 적는다.
    bool isExitDifferent = false;
    Guid entry;
    Guid exit;
    Guid lineNode;
    StringView linePin;
};

} // namespace rocks::rig_tools_test
