#include "ControlRigEditScene.h"
#include "ControlRigFunctionGraph.h"

#include <ControlRigTools/ControlRigFunctionCommands.h>
#include <ControlRigTools/ControlRigFunctionEntry.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <TestSupport/NFailAllocator.h>

// 함수를 만들고 고치는 규칙과 명령의 시험이다(Docs/Design/ControlRig 16.8절).
namespace rocks::rig_tools_test {

namespace {

constexpr Guid OtherRig{0x5249474f54484552ull, 7};

const nodegraph::Graph& GraphOf(const GraphScene& scene, Guid id) noexcept {
    for (const nodegraph::Graph& graph : scene.document.graphs) {
        if (graph.id == id) {
            return graph;
        }
    }

    platform::Fatal("Control rig test graph is missing");
}

const nodegraph::GraphNode& NodeOf(const GraphScene& scene, Guid id) noexcept {
    for (const nodegraph::Graph& graph : scene.document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return node;
            }
        }
    }

    platform::Fatal("Control rig test node is missing");
}

nodegraph::GraphNode NewNode(ToolsEnv& env, StringView type, uint64 number) noexcept {
    GraphScene scene(env);
    scene.nextId = number;
    scene.Add(type);
    return Move(scene.Main().nodes[0]);
}

String Title(GraphScene& scene, Guid node) noexcept {
    ToolsEnv& env = scene.env;
    nodegraph::GraphNodeTitle title(env.allocator);
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    CHECK(
        env.Catalog().Schema().DescribeNodeTitle(view, NodeOf(scene, node), env.allocator, title));
    String copied(env.allocator);
    CHECK(copied.TryAssign(title.name.View()));
    return copied;
}

template <typename T>
nodegraph::NodePropertyReader Read(ToolsEnv& env, Span<const uint8> bytes) noexcept {
    auto reader = OpenRigNodeProperties(GeneratedType<T>::Schema(), bytes, env.allocator);
    if (!reader) {
        platform::Fatal("Control rig test properties are not readable");
    }

    return Move(reader.Value());
}

// 노드의 핀 목록 field에 적힌 id다.
Array<Guid> PinIds(ToolsEnv& env, nodegraph::NodePropertyReader reader, StringView field) noexcept {
    Array<Guid> ids(env.allocator);
    auto list = reader.OpenStructArray(field, GeneratedType<ControlRigFunctionPin>::Schema());
    CHECK(list);
    for (usize index = 0; list && index < list.Value().Count(); ++index) {
        auto pin = list.Value().Element(index);
        CHECK(pin);
        auto id = pin.Value().ReadGuid("id", Guid{});
        CHECK(id && ids.TryPushBack(id.Value()));
    }

    return ids;
}

bool HasPin(const EditScene& edit, Guid graph, Guid node, StringView key) noexcept {
    ToolsEnv& env = edit.scene.env;
    nodegraph::PinList pins(env.allocator);
    CHECK(edit.mutator.View().CollectPins(GraphOf(edit.scene, graph), NodeOf(edit.scene, node),
                                          pins));
    return pins.Find(env.N(key)) != nullptr;
}

bool HasValue(const EditScene& edit, Guid node, StringView key) noexcept {
    for (const nodegraph::PinValueEntry& entry : NodeOf(edit.scene, node).inputDefaults) {
        if (entry.pin == edit.scene.env.N(key)) {
            return true;
        }
    }

    return false;
}

// 다른 rig 하나를 찾는다.
class OneRig final : public ControlRigFunctionSource {
public:
    explicit OneRig(const nodegraph::GraphDocument& document) noexcept : document_(document) {
    }

    const nodegraph::GraphDocument* Find(Guid rig) const noexcept override {
        return rig == OtherRig ? &document_ : nullptr;
    }

private:
    const nodegraph::GraphDocument& document_;
};

// 입력 둘(1, 2)과 출력 하나(3)인 함수 하나와 그것을 부르는 노드 둘이 있는 문서다. 첫째 호출은 주
// 그래프에, 둘째는 다른 함수에 있다. 주 그래프의 호출의 입력에는 값이 적혀 있다.
struct SignatureScene {
    explicit SignatureScene(ToolsEnv& environment) noexcept : env(environment), scene(environment) {
        FunctionGraph reach(scene, 1);
        reach.Input(1);
        reach.Input(2, RigValueType::Vec3);
        reach.Output(3);
        reach.Local("held", RigValueType::Float);
        reach.Local("other", RigValueType::Float);
        read = reach.GetLocal("held");
        readRig = reach.Get("held");
        reach.Return(3, read, "Value");
        entry = reach.entry;
        exit = reach.exit;
        reach.Store();

        FunctionGraph wrap(scene, 2);
        wrap.name = "Wrap";
        inner = wrap.Join(wrap.Call(1));
        wrap.Return();
        wrap.Store();

        const Guid forward = scene.Add(ControlRigForwardNodeKey);
        call = scene.Add(ControlRigCallFunctionNodeKey, CallFunctionProperties(env, FunctionId(1)));
        // 자기 rig를 id로 적은 것도 이 문서의 함수를 부르는 것이다.
        named = scene.Add(ControlRigCallFunctionNodeKey,
                          CallFunctionProperties(env, FunctionId(1), TestAssetId));
        foreign = scene.Add(ControlRigCallFunctionNodeKey,
                            CallFunctionProperties(env, FunctionId(1), OtherRig));
        source = scene.Add("Test.Source");
        scene.Connect(forward, "Then", call, "Execute");
        scene.Connect(call, "Then", named, "Execute");
        scene.Connect(source, "Float", named, PinKey(1));
        const double number = 4.0;
        const double numbers[] = {1.0, 2.0, 3.0};
        scene.SetPin(call, PinKey(1), Span<const double>(&number, 1));
        scene.SetPin(call, PinKey(2), numbers);
        RecordCalls(scene, TestAssetId, nullptr);
    }

    // 시작 노드의 새 속성이다. 핀은 pins, 지역 변수의 이름은 locals다.
    Array<uint8> Input(StringView name, Span<const Array<uint8>> pins, bool isPure = false,
                       StringView firstLocal = "held") noexcept {
        Array<Array<uint8>> locals(env.allocator);
        for (const StringView local : {firstLocal, StringView("other")}) {
            CHECK(locals.TryPushBack(env.Properties<ControlRigVariable>(
                [&](auto& writer) noexcept { CHECK(writer.WriteText("name", local)); })));
        }

        return env.Properties<ControlRigFunctionInputProperties>([&](auto& writer) noexcept {
            CHECK(writer.WriteText("name", name));
            CHECK(writer.WriteBool("isPublic", true));
            CHECK(writer.WriteBool("isPure", isPure));
            CHECK(writer.WriteRecordArray("inputs", GeneratedType<ControlRigFunctionPin>::Schema(),
                                          pins));
            CHECK(writer.WriteRecordArray("locals", GeneratedType<ControlRigVariable>::Schema(),
                                          locals.View()));
        });
    }

    Array<uint8> Pin(Guid id, RigValueType type = RigValueType::Float) noexcept {
        return env.Properties<ControlRigFunctionPin>([&](auto& writer) noexcept {
            CHECK(writer.WriteGuid("id", id));
            CHECK(writer.WriteText("name", "Amount"));
            CHECK(writer.WriteEnum("type", type));
        });
    }

    ToolsEnv& env;
    GraphScene scene;
    Guid entry;
    Guid exit;
    Guid read;
    Guid readRig;
    Guid inner;
    Guid call;
    Guid named;
    Guid foreign;
    Guid source;
};

} // namespace

TEST(ControlRigFunctionEdit_BuiltNodesStayWithTheFunction) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    EditScene edit(scene);
    REQUIRE(edit.ready);
    nodegraph::GraphCommandList list(env.allocator);
    auto created =
        BuildCreateFunctionCommands(edit.mutator.View(), env.Catalog(), "Reach", edit.ids, list);
    REQUIRE(created && edit.Execute(list));
    const Guid function = created.Value();
    const ControlRigFunctionNodes nodes =
        FindControlRigFunction(scene.document, function, env.Catalog());
    REQUIRE(nodes.isValid && nodes.output != nullptr && nodes.graph->edges.Size() == 1);
    CHECK(Title(scene, nodes.input->id).View() == "Reach");
    CHECK(Title(scene, nodes.output->id).View() == "Function Output");
    const Guid input = nodes.input->id;
    const Guid output = nodes.output->id;

    // 메뉴에 나오지 않고 혼자 지울 수 없다.
    for (const StringView key : {ControlRigFunctionInputNodeKey, ControlRigFunctionOutputNodeKey,
                                 ControlRigCallFunctionNodeKey}) {
        const nodegraph::RegisteredNodeType* const type =
            env.documentNodes.Registry().FindNodeType(env.N(ControlRigDomainName), env.N(key));
        REQUIRE(type != nullptr);
        CHECK(type->descriptor.menu.displayName.IsEmpty());
    }

    for (const Guid node : {input, output}) {
        nodegraph::GraphCommandList remove(env.allocator);
        REQUIRE(remove.RemoveNodes(function, Span<const Guid>(&node, 1)));
        CHECK(edit.Rejects(remove, nodegraph::GraphCommandReason::CannotDelete));
    }

    // 함수째로는 지운다.
    const Array<uint8> before = edit.Bytes();
    nodegraph::GraphCommandList removeGraph(env.allocator);
    REQUIRE(removeGraph.RemoveGraph(function));
    REQUIRE(edit.Execute(removeGraph));
    CHECK(scene.document.graphs.Size() == 1);
    REQUIRE(edit.Undo());
    CHECK(EditScene::IsSame(edit.Bytes(), before));
}

TEST(ControlRigFunctionEdit_NodesHaveTheirPlaces) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    FunctionGraph reach(scene, 1);
    reach.Store();
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const Name collapsed = env.documentNodes.Registry().CollapsedType();
    const auto place = [&](Guid graph, StringView type, uint64 number,
                           nodegraph::GraphCommandList& list) noexcept {
        const nodegraph::GraphNode node = NewNode(env, type, number);
        CHECK(list.AddNode(graph, node, nodegraph::NodeLayout(env.allocator)));
    };
    struct Case {
        Guid graph;
        StringView type;
        bool isAllowed;
    };

    const Case cases[] = {
        {MainGraphId, ControlRigFunctionInputNodeKey, false},
        {MainGraphId, ControlRigFunctionOutputNodeKey, false},
        {MainGraphId, ControlRigBackwardNodeKey, true},
        {MainGraphId, ControlRigCallFunctionNodeKey, true},
        {FunctionId(1), ControlRigFunctionInputNodeKey, false},
        {FunctionId(1), ControlRigFunctionOutputNodeKey, false},
        {FunctionId(1), ControlRigForwardNodeKey, false},
        {FunctionId(1), ControlRigNamedEventNodeKey, false},
        {FunctionId(1), ControlRigCallEventNodeKey, true},
        {FunctionId(1), ControlRigCallFunctionNodeKey, true},
        {FunctionId(1), ControlRigBranchNodeKey, true},
        {FunctionId(1), "Test.Add", true},
    };
    uint64 number = 1000;
    for (const Case& each : cases) {
        nodegraph::GraphCommandList list(env.allocator);
        place(each.graph, each.type, ++number, list);
        CHECK(each.isAllowed ? edit.Execute(list)
                             : edit.Rejects(list, nodegraph::GraphCommandReason::NodeNotAllowed));
    }

    // 함수 안의 접힌 그래프에도 이벤트를 둘 수 없고, 끝의 노드를 옮길 수 없다.
    const Guid holder{NodeIdHigh, 2000};
    const Guid folded{NodeIdHigh, 2001};
    for (const StringView type : {ControlRigForwardNodeKey, ControlRigBranchNodeKey}) {
        nodegraph::GraphCommandList list(env.allocator);
        nodegraph::GraphNode node(env.allocator);
        node.id = holder;
        node.type = collapsed;
        node.typeSchemaVersion = 1;
        REQUIRE(list.AddGraph(folded, nodegraph::GraphRole::Collapsed, 0, "Fold", holder));
        REQUIRE(list.AddNode(FunctionId(1), node, nodegraph::NodeLayout(env.allocator)));
        for (const bool isInput : {true, false}) {
            nodegraph::GraphNode boundary(env.allocator);
            boundary.id = Guid{NodeIdHigh, isInput ? 2002u : 2003u};
            boundary.type = isInput ? env.documentNodes.Registry().GraphInputType()
                                    : env.documentNodes.Registry().GraphOutputType();
            boundary.typeSchemaVersion = 1;
            REQUIRE(list.AddNode(folded, boundary, nodegraph::NodeLayout(env.allocator)));
        }

        place(folded, type, 2004, list);
        CHECK(type == ControlRigBranchNodeKey
                  ? edit.Execute(list)
                  : edit.Rejects(list, nodegraph::GraphCommandReason::NodeNotAllowed));
    }

    nodegraph::GraphCommandList move(env.allocator);
    REQUIRE(move.MoveNodesToGraph(FunctionId(1), Span<const Guid>(&reach.exit, 1), folded));
    CHECK(edit.Rejects(move, nodegraph::GraphCommandReason::NodeNotAllowed));
}

TEST(ControlRigFunctionEdit_NamesAreUnique) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    EditScene edit(scene);
    REQUIRE(edit.ready);
    for (const StringView name : {"Turn", "", "reach", "Reach", ""}) {
        nodegraph::GraphCommandList list(env.allocator);
        REQUIRE(
            BuildCreateFunctionCommands(edit.mutator.View(), env.Catalog(), name, edit.ids, list));
        REQUIRE(edit.Execute(list));
    }

    Array<ControlRigFunctionEntry> functions(env.allocator);
    REQUIRE(CollectControlRigFunctions(scene.document, env.Catalog(), functions));
    REQUIRE(functions.Size() == 5);
    CHECK(functions[0].name == "Function" && functions[4].name == "Turn");
    for (usize index = 1; index < functions.Size(); ++index) {
        CHECK(nodegraph::CompareNameText(functions[index - 1].name, functions[index].name) < 0);
        CHECK(!functions[index].isPublic && !functions[index].isPure);
    }
}

TEST(ControlRigFunctionEdit_CollectsWhatTheMenuShows) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    FunctionGraph turn(scene, 1, true);
    turn.name = "Turn";
    turn.hasExit = false;
    turn.Store();
    // 시작 노드가 없는 함수와 읽을 수 없는 함수는 건너뛴다.
    FunctionGraph empty(scene, 2);
    empty.Store();
    scene.document.graphs[2].nodes.Clear();
    scene.document.graphs[2].edges.Clear();
    FunctionGraph broken(scene, 3);
    broken.Store();
    scene.document.graphs[3].nodes[0].properties.bytes.Clear();
    CHECK(scene.document.graphs[3].nodes[0].properties.bytes.TryPushBack(uint8{0xFF}));
    FunctionGraph reach(scene, 4);
    reach.isPublic = true;
    reach.Store();
    nodegraph::GraphNode& input = scene.document.graphs[4].nodes[0];
    input.properties.bytes =
        env.Properties<ControlRigFunctionInputProperties>([&](auto& writer) noexcept {
            CHECK(writer.WriteText("name", "Reach"));
            CHECK(writer.WriteText("category", "Arms"));
            CHECK(writer.WriteText("keywords", "Hand"));
            CHECK(writer.WriteText("tooltip", "Moves the hand"));
            CHECK(writer.WriteBool("isPublic", true));
        });
    Array<ControlRigFunctionEntry> functions(env.allocator);
    REQUIRE(CollectControlRigFunctions(scene.document, env.Catalog(), functions));
    REQUIRE(functions.Size() == 2);
    const ControlRigFunctionEntry& first = functions[0];
    CHECK(first.name == "Reach" && first.category == "Arms" && first.keywords == "Hand" &&
          first.tooltip == "Moves the hand" && first.isPublic && !first.isPure);
    CHECK(first.nodes.graph->id == FunctionId(4) && first.nodes.isValid);
    CHECK(functions[1].name == "Turn" && functions[1].isPure &&
          functions[1].nodes.output == nullptr);
}

TEST(ControlRigFunctionEdit_CallsShowTheFunctionName) {
    ToolsEnv env;
    REQUIRE(env.ready);
    SignatureScene s(env);
    GraphScene& scene = s.scene;
    CHECK(Title(scene, s.call).View() == "Reach");
    // 다른 rig의 것은 마지막으로 가져온 이름이다. 가져온 적이 없으면 종류의 이름이다.
    CHECK(Title(scene, s.foreign).View() == "Call Function");
    GraphScene other(env);
    FunctionGraph far(other, 1);
    far.name = "Far";
    far.Store();
    auto written = WriteControlRigFunctionCall(
        OtherRig, FindControlRigFunction(other.document, FunctionId(1), env.Catalog()),
        env.allocator);
    REQUIRE(written);
    scene.Node(s.foreign).properties.bytes = Move(written.Value());
    CHECK(Title(scene, s.foreign).View() == "Far");
    // 이름을 바꾸면 부르는 노드를 다시 적지 않아도 새 이름이다.
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const Array<Array<uint8>> none(env.allocator);
    nodegraph::GraphCommandList list(env.allocator);
    REQUIRE(list.SetNodeProperties(FunctionId(1), s.entry, s.Input("Grab", none.View()).View()));
    REQUIRE(edit.Execute(list));
    CHECK(Title(scene, s.call).View() == "Grab");
}

TEST(ControlRigFunctionEdit_PastedCallsKeepTheirRig) {
    ToolsEnv env;
    REQUIRE(env.ready);
    constexpr Guid ThirdRig{0x5249474f54484552ull, 8};
    GraphScene fragment(env);
    const Guid own =
        fragment.Add(ControlRigCallFunctionNodeKey, CallFunctionProperties(env, FunctionId(1)));
    const Guid home = fragment.Add(ControlRigCallFunctionNodeKey,
                                   CallFunctionProperties(env, FunctionId(2), TestAssetId));
    const Guid third = fragment.Add(ControlRigCallFunctionNodeKey,
                                    CallFunctionProperties(env, FunctionId(3), ThirdRig));
    const Guid branch = fragment.Add(ControlRigBranchNodeKey);
    const Array<uint8> none(env.allocator);
    const Guid broken = fragment.Add(ControlRigCallFunctionNodeKey, none);
    CHECK(fragment.Node(broken).properties.bytes.TryPushBack(uint8{0xFF}));
    // OtherRig에서 복사해 TestAssetId에 붙인다.
    REQUIRE(env.Catalog().Schema().AdjustForeignNodes(OtherRig, TestAssetId, env.allocator,
                                                      fragment.Main().nodes.View()));
    const auto rigOf = [&](Guid node) noexcept {
        auto rig =
            Read<ControlRigCallFunctionProperties>(env, fragment.Node(node).properties.bytes.View())
                .ReadGuid("rig", Guid{});
        CHECK(rig);
        return rig.Value();
    };
    CHECK(rigOf(own) == OtherRig && rigOf(home) == Guid{} && rigOf(third) == ThirdRig);
    CHECK(fragment.Node(branch).properties.bytes.IsEmpty());
    CHECK(fragment.Node(broken).properties.bytes.Size() == 1);
    auto function =
        Read<ControlRigCallFunctionProperties>(env, fragment.Node(own).properties.bytes.View())
            .ReadGuid("function", Guid{});
    CHECK(function && function.Value() == FunctionId(1));
}

TEST(ControlRigFunctionEdit_SignatureReachesEveryCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    SignatureScene s(env);
    EditScene edit(s.scene);
    REQUIRE(edit.ready);
    const Array<uint8> before = edit.Bytes();

    // 1은 그대로, 2는 Vec3에서 Float로, 새 핀 둘(하나는 빈 id, 하나는 1을 복사한 것)을 더한다.
    Array<Array<uint8>> pins(env.allocator);
    REQUIRE(pins.TryPushBack(s.Pin(FunctionPinId(1))));
    REQUIRE(pins.TryPushBack(s.Pin(FunctionPinId(1), RigValueType::Name)));
    REQUIRE(pins.TryPushBack(s.Pin(FunctionPinId(2))));
    REQUIRE(pins.TryPushBack(s.Pin(Guid{})));
    const Array<uint8> input = s.Input("Reach", pins.View());
    nodegraph::GraphCommandList list(env.allocator);
    REQUIRE(BuildFunctionSignatureCommands(edit.mutator.View(), env.Catalog(), TestAssetId,
                                           FunctionId(1), {input.View(), {}}, edit.ids, list));
    REQUIRE(edit.Execute(list));
    const ControlRigFunctionNodes function =
        FindControlRigFunction(s.scene.document, FunctionId(1), env.Catalog());
    const Array<Guid> ids = PinIds(
        env, Read<ControlRigFunctionInputProperties>(env, function.input->properties.bytes.View()),
        "inputs");
    REQUIRE(ids.Size() == 4);
    CHECK(ids[0] == FunctionPinId(1) && ids[2] == FunctionPinId(2));
    CHECK(ids[1] != Guid{} && ids[3] != Guid{} && ids[1] != ids[3] && ids[1] != FunctionPinId(1));
    for (const Guid call : {s.call, s.named, s.inner}) {
        const Array<Guid> called = PinIds(env,
                                          Read<ControlRigCallFunctionProperties>(
                                              env, NodeOf(s.scene, call).properties.bytes.View()),
                                          "inputs");
        REQUIRE(called.Size() == 4);
        CHECK(called[1] == ids[1] && called[3] == ids[3]);
    }

    // 타입이 그대로인 핀의 값과 연결은 남고, 바뀐 핀의 값은 없어진다.
    CHECK(HasValue(edit, s.call, PinKey(1)) && !HasValue(edit, s.call, PinKey(2)));
    CHECK(NodeOf(s.scene, s.call).retainedPins.IsEmpty());
    CHECK(s.scene.Main().edges.Size() == 3);
    // 다른 rig의 함수를 부르는 노드는 그대로다.
    CHECK(!HasPin(edit, MainGraphId, s.foreign, PinKey(1)));
    REQUIRE(edit.Undo());
    CHECK(EditScene::IsSame(edit.Bytes(), before));

    // 핀을 빼면 값과 연결은 고아 핀으로 남는다.
    const Array<Array<uint8>> none(env.allocator);
    const Array<uint8> removed = s.Input("Reach", none.View());
    nodegraph::GraphCommandList removal(env.allocator);
    REQUIRE(BuildFunctionSignatureCommands(edit.mutator.View(), env.Catalog(), TestAssetId,
                                           FunctionId(1), {removed.View(), {}}, edit.ids, removal));
    REQUIRE(edit.Execute(removal));
    CHECK(NodeOf(s.scene, s.call).retainedPins.Size() == 2);
    CHECK(NodeOf(s.scene, s.named).retainedPins.Size() == 1);
    CHECK(s.scene.Main().edges.Size() == 3);
}

TEST(ControlRigFunctionEdit_PureReachesBothNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    SignatureScene s(env);
    EditScene edit(s.scene);
    REQUIRE(edit.ready);
    const auto isPure = [&](Guid node, bool expected) noexcept {
        const Span<const uint8> bytes = NodeOf(s.scene, node).properties.bytes.View();
        auto read =
            node == s.entry
                ? Read<ControlRigFunctionInputProperties>(env, bytes).ReadBool("isPure", false)
                : Read<ControlRigFunctionOutputProperties>(env, bytes).ReadBool("isPure", false);
        return read && read.Value() == expected;
    };
    // 끝의 노드에서 켜도 시작 노드가 따른다.
    const Array<uint8> output =
        env.Properties<ControlRigFunctionOutputProperties>([&](auto& writer) noexcept {
            Array<Array<uint8>> pins(env.allocator);
            CHECK(pins.TryPushBack(s.Pin(FunctionPinId(3))));
            CHECK(writer.WriteBool("isPure", true));
            CHECK(writer.WriteRecordArray("outputs", GeneratedType<ControlRigFunctionPin>::Schema(),
                                          pins.View()));
        });
    nodegraph::GraphCommandList turnOn(env.allocator);
    REQUIRE(BuildFunctionSignatureCommands(edit.mutator.View(), env.Catalog(), TestAssetId,
                                           FunctionId(1), {{}, output.View()}, edit.ids, turnOn));
    REQUIRE(edit.Execute(turnOn));
    CHECK(isPure(s.entry, true) && isPure(s.exit, true));
    CHECK(!HasPin(edit, FunctionId(1), s.entry, "Then") &&
          !HasPin(edit, FunctionId(1), s.exit, "Execute"));
    CHECK(!HasPin(edit, MainGraphId, s.call, "Execute") &&
          HasPin(edit, MainGraphId, s.call, PinKey(3)));

    Array<Array<uint8>> pins(env.allocator);
    REQUIRE(pins.TryPushBack(s.Pin(FunctionPinId(1))));
    const Array<uint8> input = s.Input("Reach", pins.View(), false);
    nodegraph::GraphCommandList turnOff(env.allocator);
    REQUIRE(BuildFunctionSignatureCommands(edit.mutator.View(), env.Catalog(), TestAssetId,
                                           FunctionId(1), {input.View(), {}}, edit.ids, turnOff));
    REQUIRE(edit.Execute(turnOff));
    CHECK(isPure(s.entry, false) && isPure(s.exit, false));
    CHECK(HasPin(edit, MainGraphId, s.call, "Execute"));
    // 끊기지 않고 남아 있던 연결이 다시 이어진다.
    CHECK(NodeOf(s.scene, s.call).retainedPins.Size() == 1);
}

TEST(ControlRigFunctionEdit_RenamesTheGraphAndTheLocals) {
    ToolsEnv env;
    REQUIRE(env.ready);
    SignatureScene s(env);
    EditScene edit(s.scene);
    REQUIRE(edit.ready);
    const Array<Array<uint8>> none(env.allocator);
    // 다른 함수의 이름과 겹치면 번호가 붙는다.
    const Array<uint8> input = s.Input("wrap", none.View(), false, "kept");
    nodegraph::GraphCommandList list(env.allocator);
    REQUIRE(BuildFunctionSignatureCommands(edit.mutator.View(), env.Catalog(), TestAssetId,
                                           FunctionId(1), {input.View(), {}}, edit.ids, list));
    REQUIRE(edit.Execute(list));
    const String title = Title(s.scene, s.entry);
    CHECK(title.View() != "wrap" && title.View().StartsWith("wrap"));
    bool isRenamed = false;
    for (const nodegraph::GraphLayout& graph : edit.layout.graphs) {
        isRenamed =
            isRenamed || (graph.graph == FunctionId(1) && graph.title.View() == title.View());
    }

    CHECK(isRenamed);
    // 지역 변수를 쓰는 노드만 바뀐다. 이름이 같은 rig의 변수는 그대로다.
    CHECK(Title(s.scene, s.read).View() == "Get kept");
    CHECK(Title(s.scene, s.readRig).View() == "Get held");

    // 다른 지역 변수의 이름으로 바꾸면 노드를 옮기지 않는다.
    const Array<uint8> merged = s.Input("wrap", none.View(), false, "other");
    nodegraph::GraphCommandList second(env.allocator);
    REQUIRE(BuildFunctionSignatureCommands(edit.mutator.View(), env.Catalog(), TestAssetId,
                                           FunctionId(1), {merged.View(), {}}, edit.ids, second));
    REQUIRE(edit.Execute(second));
    CHECK(Title(s.scene, s.read).View() == "Get kept");
}

TEST(ControlRigFunctionEdit_AddsTheMissingOutput) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    FunctionGraph reach(scene, 1);
    reach.hasExit = false;
    reach.Store();
    const Guid call =
        scene.Add(ControlRigCallFunctionNodeKey, CallFunctionProperties(env, FunctionId(1)));
    RecordCalls(scene, TestAssetId, nullptr);
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const Array<uint8> output =
        env.Properties<ControlRigFunctionOutputProperties>([&](auto& writer) noexcept {
            Array<Array<uint8>> pins(env.allocator);
            CHECK(pins.TryPushBack(env.Properties<ControlRigFunctionPin>(
                [&](auto& pin) noexcept { CHECK(pin.WriteGuid("id", FunctionPinId(3))); })));
            CHECK(writer.WriteRecordArray("outputs", GeneratedType<ControlRigFunctionPin>::Schema(),
                                          pins.View()));
        });
    nodegraph::GraphCommandList list(env.allocator);
    REQUIRE(BuildFunctionSignatureCommands(edit.mutator.View(), env.Catalog(), TestAssetId,
                                           FunctionId(1), {{}, output.View()}, edit.ids, list));
    REQUIRE(edit.Execute(list));
    const ControlRigFunctionNodes function =
        FindControlRigFunction(scene.document, FunctionId(1), env.Catalog());
    REQUIRE(function.isValid && function.output != nullptr);
    CHECK(HasPin(edit, FunctionId(1), function.output->id, PinKey(3)));
    CHECK(HasPin(edit, MainGraphId, call, PinKey(3)));
}

TEST(ControlRigFunctionEdit_NothingToChangeAddsNothing) {
    ToolsEnv env;
    REQUIRE(env.ready);
    SignatureScene s(env);
    const nodegraph::GraphReadView view(s.scene.document, env.documentNodes.Registry());
    nodegraph::SeededGraphIdSource ids(TestIdSeed, TestAssetId);
    nodegraph::GraphCommandList list(env.allocator);
    REQUIRE(BuildFunctionSignatureCommands(view, env.Catalog(), TestAssetId, FunctionId(1), {}, ids,
                                           list));
    REQUIRE(BuildFunctionSignatureCommands(view, env.Catalog(), TestAssetId, FunctionId(1),
                                           {NodeOf(s.scene, s.entry).properties.bytes.View(),
                                            NodeOf(s.scene, s.exit).properties.bytes.View()},
                                           ids, list));
    REQUIRE(
        BuildRefreshFunctionCallCommands(view, env.Catalog(), TestAssetId, nullptr, Guid{}, list));
    CHECK(list.Size() == 0);
    const auto missing = BuildFunctionSignatureCommands(view, env.Catalog(), TestAssetId,
                                                        FunctionId(9), {}, ids, list);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

TEST(ControlRigFunctionEdit_RefreshesCallsOfAnotherRig) {
    ToolsEnv env;
    REQUIRE(env.ready);
    SignatureScene s(env);
    const Guid second = s.scene.Add(ControlRigCallFunctionNodeKey,
                                    CallFunctionProperties(env, FunctionId(1), OtherRig));
    const Guid lost = s.scene.Add(ControlRigCallFunctionNodeKey,
                                  CallFunctionProperties(env, FunctionId(8), OtherRig));
    EditScene edit(s.scene);
    REQUIRE(edit.ready);
    GraphScene other(env);
    FunctionGraph far(other, 1);
    far.name = "Far";
    far.Input(5);
    far.Store();
    const OneRig rigs(other.document);
    nodegraph::GraphCommandList one(env.allocator);
    REQUIRE(BuildRefreshFunctionCallCommands(edit.mutator.View(), env.Catalog(), TestAssetId, &rigs,
                                             second, one));
    REQUIRE(one.Size() == 1 && edit.Execute(one));
    CHECK(HasPin(edit, MainGraphId, second, PinKey(5)));
    CHECK(!HasPin(edit, MainGraphId, s.foreign, PinKey(5)));
    nodegraph::GraphCommandList all(env.allocator);
    REQUIRE(BuildRefreshFunctionCallCommands(edit.mutator.View(), env.Catalog(), TestAssetId, &rigs,
                                             Guid{}, all));
    REQUIRE(all.Size() == 1 && edit.Execute(all));
    CHECK(HasPin(edit, MainGraphId, s.foreign, PinKey(5)));
    CHECK(Title(s.scene, s.foreign).View() == "Far");
    CHECK(!HasPin(edit, MainGraphId, lost, PinKey(5)));
}

TEST(ControlRigFunctionEdit_FailedAllocationsLeaveNothing) {
    ToolsEnv env;
    REQUIRE(env.ready);
    SignatureScene s(env);
    const nodegraph::GraphReadView view(s.scene.document, env.documentNodes.Registry());
    Array<Array<uint8>> pins(env.allocator);
    REQUIRE(pins.TryPushBack(s.Pin(FunctionPinId(2))));
    REQUIRE(pins.TryPushBack(s.Pin(Guid{})));
    const Array<uint8> input = s.Input("Wrap", pins.View(), true, "kept");
    test::NFailAllocator failing(env.allocator);
    const auto build = [&]() noexcept {
        nodegraph::SeededGraphIdSource ids(TestIdSeed, TestAssetId);
        nodegraph::GraphCommandList list(failing);
        auto created = BuildCreateFunctionCommands(view, env.Catalog(), "Reach", ids, list);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        return BuildFunctionSignatureCommands(view, env.Catalog(), TestAssetId, FunctionId(1),
                                              {input.View(), {}}, ids, list);
    };
    failing.DisableFailure();
    REQUIRE(build());
    const uint64 attempts = failing.Attempts();
    uint32 failed = 0;
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto built = build();
        REQUIRE(built || built.Error() == ErrorCode::OutOfMemory);
        failed += built ? 0 : 1;
    }

    CHECK(attempts > 0 && failed == attempts);
}

} // namespace rocks::rig_tools_test
