#include "AnimationGraphToolsTestEnv.h"

#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphReadView.h>
#include <Platform/PlatformMath.h>

// 화면에서 핀을 잇고 노드를 만들고 핀 값을 고치는 규칙의
// 시험이다(Docs/Design/AnimationGraph 13.8절).
namespace animation_graph_schema_tests {

using namespace animation_graph_tools_test;
using nodegraph::ConnectAction;
using nodegraph::ConnectBlock;
using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueInfo;
using nodegraph::GraphPinValueKind;
using nodegraph::GraphPinValueReject;
using nodegraph::RerouteNodeTypeName;
using nodegraph::ReroutePinIn;
using nodegraph::ReroutePinOut;

constexpr uint64 TestIdSeed = 0x414e494d53434831ull;
constexpr uint64 TestSource = 1;

nodegraph::ConnectCheck Check(GraphScene& scene, Guid from, StringView fromPin, Guid to,
                              StringView toPin) noexcept {
    ToolsEnv& env = scene.env;
    CHECK(nodegraph::CanonicalizeGraphDocument(scene.document, nullptr, env.assets.names,
                                               env.Memory()));
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    auto checked = nodegraph::CheckConnection(
        view, MainGraphId, {{from, env.N(fromPin)}, nodegraph::PinDirection::Output},
        {{to, env.N(toPin)}, nodegraph::PinDirection::Input}, env.Memory());
    CHECK(checked);
    return checked ? checked.Value() : nodegraph::ConnectCheck{};
}

bool Allows(const nodegraph::ConnectCheck& check, ConnectAction action) noexcept {
    return check.Allowed() && check.verdict.action == action;
}

bool Denies(const nodegraph::ConnectCheck& check, Code reason) noexcept {
    return check.block == ConnectBlock::None && check.verdict.action == ConnectAction::Deny &&
           check.verdict.reasonCode == static_cast<uint32>(reason);
}

TEST(AnimationGraphSchema_ValuesConnectAndReplaceTheInput) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid first = scene.Add("Animation.Constant.Float");
    const Guid second = scene.Add("Animation.Constant.Float");
    const Guid sum = scene.Add("Animation.Add.Float");
    CHECK(Allows(Check(scene, first, "Value", sum, "A"), ConnectAction::Make));
    scene.Connect(first, "Value", sum, "A");
    // 값의 출력은 여러 곳에 잇는다.
    CHECK(Allows(Check(scene, first, "Value", sum, "B"), ConnectAction::Make));
    CHECK(Allows(Check(scene, second, "Value", sum, "A"), ConnectAction::MakeReplacingInput));
}

TEST(AnimationGraphSchema_PosesGoToOnePlace) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid first = scene.Add(AnimationReferencePoseNodeKey);
    const Guid second = scene.Add(AnimationReferencePoseNodeKey);
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    CHECK(Allows(Check(scene, first, "Pose", blend, "A"), ConnectAction::Make));
    scene.Connect(first, "Pose", blend, "A");
    CHECK(Allows(Check(scene, first, "Pose", blend, "B"), ConnectAction::MakeReplacingOutput));
    CHECK(Allows(Check(scene, second, "Pose", blend, "A"), ConnectAction::MakeReplacingInput));
    scene.Connect(second, "Pose", blend, "B");
    CHECK(Allows(Check(scene, first, "Pose", blend, "B"), ConnectAction::MakeReplacingBoth));
}

TEST(AnimationGraphSchema_ConvertsOnlyWithoutLoss) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid boolean = scene.Add("Animation.Constant.Bool");
    const Guid integer = scene.Add("Animation.Constant.Int");
    const Guid real = scene.Add("Animation.Constant.Float");
    const Guid name = scene.Add("Animation.Constant.Name");
    const Guid pose = scene.Add(AnimationReferencePoseNodeKey);
    const Guid intSum = scene.Add("Animation.Add.Int");
    const Guid floatSum = scene.Add("Animation.Add.Float");
    const Guid vectorSum = scene.Add("Animation.Add.Vec3");
    struct Case {
        Guid from;
        StringView pin;
        Guid to;
        // 비어 있으면 거부한다.
        StringView conversion;
    };

    const Case cases[] = {
        {boolean, "Value", intSum, "Animation.Convert.BoolToInt"},
        {boolean, "Value", floatSum, "Animation.Convert.BoolToFloat"},
        {integer, "Value", floatSum, "Animation.Convert.IntToFloat"},
        {real, "Value", intSum, ""},
        {real, "Value", vectorSum, ""},
        {name, "Value", floatSum, ""},
        {pose, "Pose", floatSum, ""},
    };
    for (const Case& each : cases) {
        const nodegraph::ConnectCheck check = Check(scene, each.from, each.pin, each.to, "A");
        if (each.conversion.IsEmpty()) {
            CHECK(Denies(check, Code::TypeMismatch));
            continue;
        }

        CHECK(Allows(check, ConnectAction::MakeWithConversion));
        CHECK(check.verdict.conversionNodeType == env.N(each.conversion));
    }
}

TEST(AnimationGraphSchema_RejectsLoops) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid first = scene.Add("Animation.Add.Float");
    const Guid second = scene.Add("Animation.Add.Float");
    const Guid reroute = scene.Add(RerouteNodeTypeName);
    scene.Connect(first, "Result", reroute, ReroutePinIn);
    scene.Connect(reroute, ReroutePinOut, second, "A");
    CHECK(Denies(Check(scene, second, "Result", first, "A"), Code::Cycle));
    CHECK(Denies(Check(scene, first, "Result", first, "A"), Code::Cycle));
    CHECK(Allows(Check(scene, first, "Result", second, "B"), ConnectAction::Make));
}

// 재경유는 위에서 들어오는 타입을 나른다. 들어오는 것이 없으면 이미 이어진 곳이 정한다.
TEST(AnimationGraphSchema_ReroutesCarryTheType) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid integer = scene.Add("Animation.Constant.Int");
    const Guid name = scene.Add("Animation.Constant.Name");
    const Guid first = scene.Add(RerouteNodeTypeName);
    const Guid second = scene.Add(RerouteNodeTypeName);
    const Guid sum = scene.Add("Animation.Add.Float");
    // 아무것도 잇지 않은 재경유는 무엇이든 받는다.
    CHECK(Allows(Check(scene, first, ReroutePinOut, sum, "A"), ConnectAction::Make));
    CHECK(Allows(Check(scene, name, "Value", first, ReroutePinIn), ConnectAction::Make));
    scene.Connect(first, ReroutePinOut, second, ReroutePinIn);
    scene.Connect(second, ReroutePinOut, sum, "A");
    CHECK(Denies(Check(scene, name, "Value", first, ReroutePinIn), Code::TypeMismatch));
    const nodegraph::ConnectCheck converted = Check(scene, integer, "Value", first, ReroutePinIn);
    CHECK(Allows(converted, ConnectAction::MakeWithConversion));
    CHECK(converted.verdict.conversionNodeType == env.N("Animation.Convert.IntToFloat"));

    // 들어오는 것이 없을 때 나가는 쪽의 타입이다.
    const Guid equal = scene.Add("Animation.Equal.Name");
    CHECK(Denies(Check(scene, second, ReroutePinOut, equal, "A"), Code::TypeMismatch));
    scene.Connect(scene.Add("Animation.Constant.Float"), "Value", first, ReroutePinIn);
    CHECK(Denies(Check(scene, second, ReroutePinOut, equal, "A"), Code::TypeMismatch));
    CHECK(Allows(Check(scene, second, ReroutePinOut, sum, "B"), ConnectAction::Make));
}

TEST(AnimationGraphSchema_PosesDoNotForkThroughReroutes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid pose = scene.Add(AnimationReferencePoseNodeKey);
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    const Guid real = scene.Add("Animation.Constant.Float");
    const Guid root = scene.Add(RerouteNodeTypeName);
    const Guid left = scene.Add(RerouteNodeTypeName);
    const Guid right = scene.Add(RerouteNodeTypeName);
    scene.Connect(root, ReroutePinOut, left, ReroutePinIn);
    scene.Connect(root, ReroutePinOut, right, ReroutePinIn);
    // 갈라진 재경유에 자세를 넣지 못한다. 값은 된다.
    CHECK(Denies(Check(scene, pose, "Pose", root, ReroutePinIn), Code::PoseOutputShared));
    CHECK(Allows(Check(scene, real, "Value", root, ReroutePinIn), ConnectAction::Make));
    // 갈라진 재경유의 아래에서 자세의 자리로 가지 못한다.
    CHECK(Denies(Check(scene, left, ReroutePinOut, blend, "A"), Code::PoseOutputShared));
    // 갈라진 노드의 출력을 다시 이으면 자세의 자리로 바꿔 잇는다.
    CHECK(
        Allows(Check(scene, root, ReroutePinOut, blend, "A"), ConnectAction::MakeReplacingOutput));
}

TEST(AnimationGraphSchema_ReasonMessages) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const AnimationGraphSchema& schema = env.documentNodes.Catalog().Schema();
    for (const Code code : {Code::Cycle, Code::TypeMismatch, Code::PoseOutputShared}) {
        CHECK(!schema.ConnectReasonMessage(static_cast<uint32>(code)).IsEmpty());
    }

    CHECK(schema.ConnectReasonMessage(static_cast<uint32>(Code::None)).IsEmpty());
    CHECK(schema.PinTypes().types.Size() == AnimationPinTypeCount);
}

// --- 화면의 편집 ---

// 문서를 고치는 편집기다. 배치는 모두 원점이다.
struct EditScene {
    explicit EditScene(GraphScene& source) noexcept
        : scene(source), layout(source.env.Memory()), ids(TestIdSeed, GraphAssetId),
          mutator(source.document, layout, source.env.documentNodes.Registry(), ids) {
        ToolsEnv& env = source.env;
        ready = nodegraph::CanonicalizeGraphDocument(source.document, nullptr, env.assets.names,
                                                     env.Memory())
                    .IsOk();
        for (const nodegraph::Graph& graph : source.document.graphs) {
            nodegraph::GraphLayout placed(env.Memory());
            placed.graph = graph.id;
            for (const nodegraph::GraphNode& node : graph.nodes) {
                nodegraph::NodeLayout at(env.Memory());
                at.node = node.id;
                ready = ready && placed.nodes.TryPushBack(Move(at)).IsOk();
            }

            ready = ready && layout.graphs.TryPushBack(Move(placed)).IsOk();
        }

        ready = ready && mutator.Initialize().IsOk();
    }

    bool Execute(const nodegraph::GraphCommandList& list) noexcept {
        return mutator.Execute(TestSource, mutator.Revision(), list).IsOk();
    }

    GraphScene& scene;
    nodegraph::GraphDocumentLayout layout;
    nodegraph::SeededGraphIdSource ids;
    nodegraph::GraphMutator mutator;
    bool ready = false;
};

TEST(AnimationGraphSchema_NewGraphHasAnOutput) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const AnimationGraphSchema& schema = env.documentNodes.Catalog().Schema();
    nodegraph::GraphCommandList collapsed(env.Memory());
    REQUIRE(schema.CreateDefaultNodes(nodegraph::GraphRole::Collapsed, 0, MainGraphId, edit.ids,
                                      collapsed));
    CHECK(collapsed.Size() == 0);

    nodegraph::GraphCommandList list(env.Memory());
    REQUIRE(schema.CreateDefaultNodes(nodegraph::GraphRole::Main, 0, MainGraphId, edit.ids, list));
    REQUIRE(edit.Execute(list));
    REQUIRE(scene.Main().nodes.Size() == 1);
    CHECK(scene.Main().nodes[0].type == env.N(AnimationOutputNodeKey));
    // 자세를 이으면 바로 컴파일된다.
    const Guid output = scene.Main().nodes[0].id;
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", output, "Result");
    CHECK(scene.Compile());
}

// 핀 값 하나를 고치는 화면의 동작이다.
struct PinEditor {
    PinEditor(EditScene& editor, Guid node, StringView pin) noexcept
        : edit(editor), pins(editor.scene.env.Memory()), view(editor.mutator.View()) {
        ToolsEnv& env = edit.scene.env;
        query.view = &view;
        query.graph = MainGraphId;
        query.node = &edit.scene.Node(node);
        query.pin = env.N(pin);
        query.allocator = &env.Memory();
        const bool collected =
            env.documentNodes.Registry()
                .CollectPins(edit.scene.document, edit.scene.Main(), *query.node, pins)
                .IsOk();
        query.descriptor = collected ? pins.Find(query.pin) : nullptr;
        found = query.descriptor != nullptr;
        query.type = found ? query.descriptor->type : nodegraph::UnresolvedPinType;
        found = found && Schema().DescribePinValue(query, info).IsOk();
    }

    const AnimationGraphSchema& Schema() const noexcept {
        return edit.scene.env.documentNodes.Catalog().Schema();
    }

    // 만든 명령의 수다. 거부하거나 실패하면 오류다.
    Result<usize> Set(const GraphPinValue& value) noexcept {
        nodegraph::GraphCommandList list(edit.scene.env.Memory());
        reject = GraphPinValueReject{};
        if (auto built =
                nodegraph::BuildPinValueCommands(Schema(), query, info, value, list, reject);
            !built) {
            return Result<usize>::Failure(built.Error());
        }

        if (list.Size() != 0 && !edit.Execute(list)) {
            return Result<usize>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<usize>::Success(list.Size());
    }

    bool Changes(const GraphPinValue& value) noexcept {
        auto set = Set(value);
        return set && set.Value() == 1;
    }

    // 문서에 저장한 값이다. 없으면 기본값이다. 글자는 다음 편집까지 유효하다.
    GraphPinValue Stored() noexcept {
        const nodegraph::PinValueEntry* entry = nodegraph::FindInputDefault(*query.node, query.pin);
        GraphPinValue value = info.defaultValue;
        if (entry != nullptr) {
            CHECK(Schema().DecodePinValue(query, entry->value.bytes.View(), value));
        }

        return value;
    }

    EditScene& edit;
    nodegraph::PinList pins;
    nodegraph::GraphReadView view;
    nodegraph::GraphPinValueQuery query;
    GraphPinValueInfo info;
    GraphPinValueReject reject;
    bool found = false;
};

GraphPinValue PinValue(GraphPinValueKind kind, double x = 0.0, double y = 0.0,
                       double z = 0.0) noexcept {
    GraphPinValue value;
    value.kind = kind;
    value.components[0] = x;
    value.components[1] = y;
    value.components[2] = z;
    return value;
}

TEST(AnimationGraphSchema_PinValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid product = scene.Add("Animation.Multiply.Float");
    const Guid intSum = scene.Add("Animation.Add.Int");
    const Guid vectorSum = scene.Add("Animation.Add.Vec3");
    const Guid planeSum = scene.Add("Animation.Add.Vec2");
    const Guid boolean = scene.Add("Animation.Equal.Bool");
    const Guid name = scene.Add("Animation.Equal.Name");
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    EditScene edit(scene);
    REQUIRE(edit.ready);
    {
        // 기본값은 노드의 서술에서 온다. 기본값으로 되돌리면 저장한 값을 지운다.
        PinEditor factor(edit, product, "B");
        REQUIRE(factor.found);
        CHECK(factor.info.kind == GraphPinValueKind::Float);
        CHECK(factor.info.defaultValue.components[0] == 1.0);
        CHECK(factor.Changes(PinValue(GraphPinValueKind::Float, 2.5)));
        CHECK(PinEditor(edit, product, "B").Stored().components[0] == 2.5);
        CHECK(PinEditor(edit, product, "B").Changes(PinValue(GraphPinValueKind::Float, 1.0)));
        CHECK(nodegraph::FindInputDefault(scene.Node(product), env.N("B")) == nullptr);
    }

    {
        PinEditor integer(edit, intSum, "A");
        REQUIRE(integer.found && integer.info.minValue && integer.info.maxValue);
        GraphPinValue value = PinValue(GraphPinValueKind::Integer);
        value.integer = -7;
        CHECK(integer.Changes(value));
        PinEditor again(edit, intSum, "A");
        CHECK(again.Stored().integer == -7);
        value.integer = int64{1} << 40;
        CHECK(!again.Set(value));
        CHECK(!again.Schema().PinValueRejectMessage(again.reject.reasonCode).IsEmpty());
    }

    {
        PinEditor vector(edit, vectorSum, "A");
        REQUIRE(vector.found && vector.info.kind == GraphPinValueKind::Vector3);
        CHECK(vector.Changes(PinValue(GraphPinValueKind::Vector3, 1.0, 2.0, 3.0)));
        const GraphPinValue stored = PinEditor(edit, vectorSum, "A").Stored();
        CHECK(stored.components[0] == 1.0 && stored.components[1] == 2.0 &&
              stored.components[2] == 3.0);
        PinEditor plane(edit, planeSum, "A");
        CHECK(plane.found && plane.info.kind == GraphPinValueKind::Vector2);
    }

    {
        PinEditor flag(edit, boolean, "A");
        REQUIRE(flag.found && flag.info.kind == GraphPinValueKind::Bool);
        GraphPinValue value = PinValue(GraphPinValueKind::Bool);
        value.boolean = true;
        CHECK(flag.Changes(value));
        CHECK(PinEditor(edit, boolean, "A").Stored().boolean);
    }

    {
        PinEditor text(edit, name, "A");
        REQUIRE(text.found && text.info.kind == GraphPinValueKind::Text);
        GraphPinValue value = PinValue(GraphPinValueKind::Text);
        value.text = "Crouch";
        CHECK(text.Changes(value));
        CHECK(PinEditor(edit, name, "A").Stored().text == StringView("Crouch"));
    }

    {
        // 자세에는 적을 값이 없다. 다른 종류의 값도 받지 않는다.
        PinEditor pose(edit, blend, "A");
        CHECK(pose.found && pose.info.kind == GraphPinValueKind::None);
        PinEditor weight(edit, blend, "Weight");
        REQUIRE(weight.found);
        CHECK(!weight.Set(PinValue(GraphPinValueKind::Bool)));
        CHECK(!weight.Set(PinValue(GraphPinValueKind::Float, 1.0e300)));
        CHECK(!weight.Schema().PinValueRejectMessage(weight.reject.reasonCode).IsEmpty());
        CHECK(
            !weight.Set(PinValue(GraphPinValueKind::Float, platform::BitCast<float>(0x7F800000u))));
        CHECK(weight.reject.nonFinite);
    }
}

// --- 새 노드와 제목 ---

Array<uint8> NewProperties(GraphScene& scene, StringView type, bool placed) noexcept {
    ToolsEnv& env = scene.env;
    Array<uint8> bytes(env.Memory());
    const nodegraph::RegisteredNodeType* registered =
        env.documentNodes.Registry().FindNodeType(env.N(AnimationGraphDomainName), env.N(type));
    if (registered == nullptr) {
        platform::Fatal("Animation graph test node type is not registered");
    }

    nodegraph::SeededGraphIdSource ids(TestIdSeed, GraphAssetId);
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    CHECK(env.documentNodes.Catalog().Schema().WriteNewNodeProperties(
        view, registered->descriptor, placed ? &ids : nullptr, env.Memory(), bytes));
    return bytes;
}

bool TitleIs(GraphScene& scene, Guid node, StringView expected) noexcept {
    ToolsEnv& env = scene.env;
    String title(env.Memory());
    return env.documentNodes.Catalog()
               .Schema()
               .DescribeNodeTitle(scene.Node(node), env.Memory(), title)
               .IsOk() &&
           title.View() == expected;
}

TEST(AnimationGraphSchema_NewSavedPosesGetTheirOwnName) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    // 저장한 자세가 없으면 읽을 이름도 없다.
    const Guid empty =
        scene.Add(AnimationUsePoseNodeKey, NewProperties(scene, AnimationUsePoseNodeKey, true));
    CHECK(TitleIs(scene, empty, ""));
    const Guid first =
        scene.Add(AnimationSavePoseNodeKey, NewProperties(scene, AnimationSavePoseNodeKey, true));
    const Guid second =
        scene.Add(AnimationSavePoseNodeKey, NewProperties(scene, AnimationSavePoseNodeKey, true));
    CHECK(TitleIs(scene, first, "Save Pose 'Pose'"));
    CHECK(!TitleIs(scene, second, "Save Pose 'Pose'") && !TitleIs(scene, second, ""));
    (void)scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Aim"));
    const Guid use =
        scene.Add(AnimationUsePoseNodeKey, NewProperties(scene, AnimationUsePoseNodeKey, true));
    CHECK(TitleIs(scene, use, "Use Pose 'Aim'"));
    // 문서에 넣지 않는 시험 노드에는 이름을 정하지 않는다.
    const Guid probe =
        scene.Add(AnimationSavePoseNodeKey, NewProperties(scene, AnimationSavePoseNodeKey, false));
    CHECK(TitleIs(scene, probe, ""));
}

TEST(AnimationGraphSchema_NewSlotsUseTheDefaultSlot) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid slot =
        scene.Add(AnimationSlotNodeKey, NewProperties(scene, AnimationSlotNodeKey, true));
    CHECK(TitleIs(scene, slot, "Slot 'DefaultSlot'"));
    CHECK(TitleIs(scene, scene.Add(AnimationSlotNodeKey, env.SlotName("Face")), "Slot 'Face'"));
}

TEST(AnimationGraphSchema_Titles) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    CHECK(TitleIs(scene, scene.Add("Animation.Parameter.Float", env.ParameterName("Speed")),
                  "Speed"));
    CHECK(TitleIs(scene, scene.Add("Animation.Parameter.Float"), ""));
    CHECK(TitleIs(scene, scene.Add("Animation.Add.Float"), ""));
    // 읽을 수 없는 속성과 모르는 노드는 등록한 이름을 보인다.
    Array<uint8> broken(env.Memory());
    REQUIRE(broken.TryPushBack(uint8{0xFF}));
    CHECK(TitleIs(scene, scene.Add("Animation.Parameter.Float", broken), ""));
    CHECK(TitleIs(scene, scene.Add("Test.Unknown"), ""));
}

} // namespace animation_graph_schema_tests
