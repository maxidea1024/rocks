#include "AnimationGraphSumNode.h"
#include "AnimationNamedNodeScene.h"

#include <AnimationGraphTools/AnimationConditionText.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextContext.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/NFailAllocator.h>

// 전이의 조건을 말로 쓰는 시험이다(Docs/Design/AnimationGraph 25.5절).
namespace animation_condition_text_tests {

using namespace animation_graph_tools_test;

// Idle에서 Run으로 가는 전이의 조건을 꾸민다.
struct ConditionScene : NamedNodeScene {
    explicit ConditionScene(ToolsEnv& environment) noexcept
        : NamedNodeScene(environment),
          transition(document.AddTransition(document.machine.graph, {}, TestCondition::None)),
          graph(transition.graph) {
    }

    Guid Make(StringView type) noexcept {
        return document.AddTo(graph, type, document.DefaultsOf(type));
    }

    Guid Parameter(StringView type, StringView name) noexcept {
        return document.AddTo(graph, type, env.ParameterName(name));
    }

    Guid Float(StringView name) noexcept {
        return Parameter("Animation.Parameter.Float", name);
    }

    Guid Bool(StringView name) noexcept {
        return Parameter("Animation.Parameter.Bool", name);
    }

    // 값 노드 type의 두 입력에 left와 right를 잇는다. 매개변수의 결과는 "Value", 계산의 결과는
    // "Result"다.
    Guid Join(StringView type, Guid left, Guid right) noexcept {
        const Guid node = Make(type);
        Link(left, node, "A");
        Link(right, node, "B");
        return node;
    }

    void Link(Guid from, Guid to, StringView pin) noexcept {
        const AnimationNodeType* type = env.documentNodes.Catalog().Find(document.Node(from).type);
        for (const AnimationNodePin& each : type->pins) {
            if (!each.input) {
                document.ConnectIn(graph, from, each.key, to, pin);
                return;
            }
        }
    }

    void Show(Guid node) noexcept {
        Link(node, transition.result, "Result");
    }

    // 전이의 결과에 이은 것을 떼고 node를 잇는다.
    void ShowOnly(Guid node) noexcept {
        Array<nodegraph::GraphEdge>& edges = document.Find(graph).edges;
        for (usize index = edges.Size(); index-- > 0;) {
            if (edges[index].toNode == transition.result) {
                CHECK(edges.TryRemoveAt(index));
            }
        }

        Show(node);
    }

    Result<void> Describe(Guid node, AnimationConditionText& out) noexcept {
        CHECK(nodegraph::CanonicalizeGraphDocument(document.document, nullptr, env.assets.names,
                                                   env.Memory()));
        const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());
        return DescribeAnimationCondition(view, env.documentNodes.Catalog(), node, env.Memory(),
                                          out);
    }

    bool Reads(StringView expected, bool isConnected = true) noexcept {
        return ReadsAt(transition.node, expected, isConnected, false);
    }

    bool ReadsAt(Guid node, StringView expected, bool isConnected, bool isAutomatic) noexcept {
        AnimationConditionText condition;
        if (!Describe(node, condition) || condition.isConnected != isConnected ||
            condition.isAutomatic != isAutomatic) {
            return false;
        }

        auto shown = ResolveText(condition.text, TextContextSnapshot::Source());
        return shown && shown.Value().value.View() == expected;
    }

    MachineDocument::Owner transition;
    Guid graph;
};

TEST(AnimationConditionText_Empty) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    CHECK(scene.Reads("Never (no condition)", false));
    AnimationGraphValue value;
    value.boolValue = true;
    scene.document.SetPin(scene.transition.result, "Result", env.Save(value));
    CHECK(scene.Reads("Always", false));

    // 비어 있는 재경유는 이은 것이 아니다. 재경유에 적은 값이 먼저다.
    const Guid reroute = scene.document.AddTo(scene.graph, nodegraph::RerouteNodeTypeName,
                                              scene.document.NoProperties());
    scene.document.ConnectIn(scene.graph, reroute, nodegraph::ReroutePinOut,
                             scene.transition.result, "Result");
    CHECK(scene.Reads("Always", false));
    value.boolValue = false;
    scene.document.SetPin(reroute, nodegraph::ReroutePinIn, env.Save(value));
    CHECK(scene.Reads("Never (no condition)", false));
}

TEST(AnimationConditionText_Operators) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    const Guid left = scene.Float("Speed");
    const Guid right = scene.Float("Limit");
    const struct {
        StringView key;
        StringView text;
    } compares[] = {
        {"Animation.Less.Float", "Speed < Limit"},
        {"Animation.LessEqual.Float", "Speed <= Limit"},
        {"Animation.Greater.Float", "Speed > Limit"},
        {"Animation.GreaterEqual.Float", "Speed >= Limit"},
        {"Animation.Equal.Float", "Speed == Limit"},
        {"Animation.NotEqual.Float", "Speed != Limit"},
    };
    for (const auto& each : compares) {
        scene.ShowOnly(scene.Join(each.key, left, right));
        CHECK(scene.Reads(each.text));
    }

    const struct {
        StringView key;
        StringView text;
    } sums[] = {
        {"Animation.Add.Float", "(Speed + Limit) > 0"},
        {"Animation.Subtract.Float", "(Speed - Limit) > 0"},
        {"Animation.Multiply.Float", "(Speed * Limit) > 0"},
        {"Animation.Divide.Float", "(Speed / Limit) > 0"},
    };
    for (const auto& each : sums) {
        const Guid greater = scene.Make("Animation.Greater.Float");
        scene.Link(scene.Join(each.key, left, right), greater, "A");
        scene.ShowOnly(greater);
        CHECK(scene.Reads(each.text));
    }

    const Guid grounded = scene.Bool("Grounded");
    const Guid jumping = scene.Bool("Jumping");
    scene.ShowOnly(scene.Join("Animation.And", grounded, jumping));
    CHECK(scene.Reads("Grounded and Jumping"));
    scene.ShowOnly(scene.Join("Animation.Or", grounded, jumping));
    CHECK(scene.Reads("Grounded or Jumping"));
    const Guid notJumping = scene.Make("Animation.Not");
    scene.Link(jumping, notJumping, "Value");
    scene.ShowOnly(notJumping);
    CHECK(scene.Reads("not Jumping"));
    scene.ShowOnly(scene.Join("Animation.And", grounded, notJumping));
    CHECK(scene.Reads("Grounded and (not Jumping)"));
    scene.ShowOnly(jumping);
    CHECK(scene.Reads("Jumping"));
}

TEST(AnimationConditionText_StopsAfterTwoOperations) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    const Guid sum = scene.Join("Animation.Add.Float", scene.Float("X"), scene.Float("Y"));
    const Guid compare = scene.Join("Animation.Greater.Float", sum, scene.Float("Limit"));
    scene.Show(scene.Join("Animation.And", scene.Bool("Grounded"), compare));
    CHECK(scene.Reads("Grounded and (… > Limit)"));
}

TEST(AnimationConditionText_Values) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    AnimationGraphValue value;
    value.boolValue = true;
    const Guid constant =
        scene.document.AddTo(scene.graph, "Animation.Constant.Bool", env.Save(value));
    scene.ShowOnly(constant);
    CHECK(scene.Reads("true"));

    const Guid fraction = scene.Make("Animation.Greater.Float");
    scene.Link(scene.Float("Speed"), fraction, "A");
    scene.document.SetPin(fraction, "B", env.FloatValue(-0.25f));
    scene.ShowOnly(fraction);
    CHECK(scene.Reads("Speed > -0.25"));

    value = AnimationGraphValue();
    value.intValue = 1200;
    const Guid count = scene.Make("Animation.Less.Int");
    scene.Link(scene.Parameter("Animation.Parameter.Int", "Count"), count, "A");
    scene.document.SetPin(count, "B", env.Save(value));
    scene.ShowOnly(count);
    CHECK(scene.Reads("Count < 1200"));

    value = AnimationGraphValue();
    value.name = env.N("Rifle");
    const Guid name = scene.Make("Animation.Equal.Name");
    scene.Link(scene.Parameter("Animation.Parameter.Name", "Weapon"), name, "A");
    scene.document.SetPin(name, "B", env.Save(value));
    scene.ShowOnly(name);
    CHECK(scene.Reads("Weapon == \"Rifle\""));

    // 벡터 값은 함수의 입력으로만 온다.
    const Guid length = scene.Make("Animation.Length.Vec2");
    scene.document.SetPin(length, "Vector", env.FloatValue(3.0f, 4.5f));
    const Guid isLong = scene.Make("Animation.Greater.Float");
    scene.Link(length, isLong, "A");
    scene.ShowOnly(isLong);
    CHECK(scene.Reads("Length((3, 4.5)) > 0"));
}

TEST(AnimationConditionText_Functions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    // 타입을 적은 뒷말은 빼고, 적지 않은 핀은 기본값을 보인다.
    const Guid clamp = scene.Make("Animation.Clamp.Float");
    scene.Link(scene.Float("Speed"), clamp, "Value");
    const Guid compare = scene.Make("Animation.Greater.Float");
    scene.Link(clamp, compare, "A");
    scene.ShowOnly(compare);
    CHECK(scene.Reads("Clamp(Speed, 0, 1) > 0"));

    const struct {
        StringView key;
        StringView machine;
        StringView state;
        StringView text;
    } states[] = {
        {AnimationStateSecondsNodeKey, "", "", "Time in State > 0"},
        {AnimationStateSecondsNodeKey, "Main", "", "Time in State(Main) > 0"},
        {AnimationStateWeightNodeKey, "", "Run", "State Weight(Run) > 0"},
        {AnimationStateRemainingSecondsNodeKey, "Main", "Run",
         "State Time Remaining(Main, Run) > 0"},
        {AnimationStateRemainingFractionNodeKey, "", "Idle", "State Fraction Remaining(Idle) > 0"},
    };
    for (const auto& each : states) {
        const TextField fields[] = {{"machine", each.machine}, {"state", each.state}};
        const Span<const TextField> used(fields, each.state.IsEmpty() ? 1 : 2);
        const Guid value =
            scene.document.AddTo(scene.graph, each.key, WithText(env, each.key, used));
        const Guid greater = scene.Make("Animation.Greater.Float");
        scene.Link(value, greater, "A");
        scene.ShowOnly(greater);
        CHECK(scene.Reads(each.text));
    }

    scene.ShowOnly(scene.Named(scene.graph, AnimationTransitionRequestedNodeKey, "Dodge"));
    CHECK(scene.Reads("Transition Requested(Dodge)"));

    // 결과가 여럿이면 핀을 적는다.
    const TextField marker[] = {{"syncGroup", "Walk"}, {"marker", "Left"}};
    const Guid time = scene.document.AddTo(scene.graph, AnimationSyncMarkerTimeNodeKey,
                                           WithText(env, AnimationSyncMarkerTimeNodeKey, marker));
    scene.ShowOnly(time);
    CHECK(scene.Reads("Time to Sync Marker(Walk, Left).Seconds"));
}

TEST(AnimationConditionText_GameNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    REQUIRE(env.nodes.Register(SumNode(), ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    ConditionScene scene(env);
    const Guid sum = scene.document.AddTo(scene.graph, SumNodeKey, SumInputCount(env, 3));
    scene.Link(scene.Float("Speed"), sum, "In1");
    const Guid compare = scene.Make("Animation.Greater.Float");
    scene.Link(sum, compare, "A");
    scene.Show(compare);
    CHECK(scene.Reads("Sum(0, Speed, 0) > 0"));

    // 핀을 알 수 없는 속성이면 이름만 보인다.
    scene.document.Node(sum).properties.bytes = SumInputCount(env, 99);
    CHECK(scene.Reads("Sum > 0"));
}

TEST(AnimationConditionText_PassesReroutesFoldsAndConversions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    const Array<uint8> none = scene.document.NoProperties();
    const Guid collapsed =
        scene.document.AddTo(scene.graph, nodegraph::CollapsedNodeTypeName, none);
    const GraphScene::Collapsed inner =
        scene.document.AddCollapsed(collapsed, InnerGraphId, "Amount", "Total");
    const Guid product = scene.document.AddTo(InnerGraphId, "Animation.Multiply.Float", none);
    scene.document.ConnectIn(InnerGraphId, inner.entry, "Amount", product, "A");
    scene.document.ConnectIn(InnerGraphId, product, "Result", inner.exit, "Total");
    scene.document.SetPin(product, "A", env.FloatValue(6.0f));
    scene.document.SetPin(product, "B", env.FloatValue(2.0f));
    scene.document.SetPin(collapsed, "Amount", env.FloatValue(5.0f));
    const Guid reroute = scene.document.AddTo(scene.graph, nodegraph::RerouteNodeTypeName, none);
    scene.document.ConnectIn(scene.graph, collapsed, "Total", reroute, nodegraph::ReroutePinIn);
    const Guid compare = scene.Make("Animation.Greater.Float");
    scene.document.ConnectIn(scene.graph, reroute, nodegraph::ReroutePinOut, compare, "A");
    scene.Show(compare);
    // 접힌 노드의 핀에 적은 값이 안쪽 핀에 적은 값보다 먼저다.
    CHECK(scene.Reads("(5 * 2) > 0"));

    // 간선에 저절로 들어간 변환은 보이지 않고 단계로도 세지 않는다.
    const Guid convert = scene.Make("Animation.Convert.IntToFloat");
    scene.Link(scene.Parameter("Animation.Parameter.Int", "Count"), convert, "Value");
    scene.document.ConnectIn(scene.graph, convert, "Result", collapsed, "Amount");
    CHECK(scene.Reads("(Count * 2) > 0"));
}

TEST(AnimationConditionText_Loops) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    // 고친 파일에만 있는 문서다. 재경유 셋이 돌고, 결과는 그 바깥의 재경유를 거친다.
    const Array<uint8> none = scene.document.NoProperties();
    Guid reroutes[4];
    for (Guid& each : reroutes) {
        each = scene.document.AddTo(scene.graph, nodegraph::RerouteNodeTypeName, none);
    }

    const auto chain = [&](Guid from, Guid to) noexcept {
        scene.document.ConnectIn(scene.graph, from, nodegraph::ReroutePinOut, to,
                                 nodegraph::ReroutePinIn);
    };
    chain(reroutes[1], reroutes[0]);
    chain(reroutes[2], reroutes[1]);
    chain(reroutes[3], reroutes[2]);
    chain(reroutes[1], reroutes[3]);
    scene.document.ConnectIn(scene.graph, reroutes[0], nodegraph::ReroutePinOut,
                             scene.transition.result, "Result");
    CHECK(scene.Reads("…"));

    // 연산이 자기 결과를 읽는다.
    const Guid both = scene.Make("Animation.And");
    scene.Link(both, both, "A");
    scene.Link(scene.Bool("Grounded"), both, "B");
    scene.ShowOnly(both);
    CHECK(scene.Reads("(… and Grounded) and Grounded"));
}

TEST(AnimationConditionText_UnreadableNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    Array<uint8> broken(env.Memory());
    REQUIRE(broken.TryPushBack(uint8{7}));
    scene.ShowOnly(scene.document.AddTo(scene.graph, "Animation.Parameter.Bool", broken));
    CHECK(scene.Reads("Parameter"));
    scene.ShowOnly(scene.document.AddTo(scene.graph, "Animation.Constant.Bool", broken));
    CHECK(scene.Reads("?"));
    scene.ShowOnly(scene.Named(scene.graph, "Animation.Parameter.Bool", ""));
    CHECK(scene.Reads("Parameter"));
    const Guid compare = scene.Make("Animation.Greater.Float");
    scene.document.SetPin(compare, "A", broken);
    scene.ShowOnly(compare);
    CHECK(scene.Reads("? > 0"));

    // 지금은 없는 게임의 노드다.
    const Guid missing =
        scene.document.AddTo(scene.graph, "Game.Missing", scene.document.NoProperties());
    scene.document.ConnectIn(scene.graph, missing, "Result", compare, "B");
    CHECK(scene.Reads("? > Game.Missing"));
}

TEST(AnimationConditionText_AutomaticAndJunctions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    AnimationStateTransitionProperties properties;
    properties.automatic = true;
    const Guid machine = scene.document.machine.graph;
    const Guid plain = scene.document.AddTransition(machine, properties, TestCondition::None).node;
    const Guid ignored =
        scene.document.AddTransition(machine, properties, TestCondition::AlwaysTrue).node;
    CHECK(scene.ReadsAt(plain, "Automatic", false, true));
    CHECK(scene.ReadsAt(ignored, "Automatic", true, true));

    const Guid junction = scene.document.AddJunction(machine, "Fork").node;
    CHECK(scene.ReadsAt(junction, "true", true, false));
    const Guid closed = scene.document.AddJunction(machine, "Shut", TestCondition::None).node;
    CHECK(scene.ReadsAt(closed, "Never (no condition)", false, false));

    AnimationConditionText condition;
    for (const Guid& wrong : {scene.document.idle.node, scene.transition.result, Guid{}}) {
        auto described = scene.Describe(wrong, condition);
        CHECK(!described && described.Error() == ErrorCode::NotFound);
    }
}

TEST(AnimationConditionText_EveryAllocationFailureIsReported) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ConditionScene scene(env);
    const TextField fields[] = {{"machine", "Main"}, {"state", "Run"}};
    const Guid weight = scene.document.AddTo(scene.graph, AnimationStateWeightNodeKey,
                                             WithText(env, AnimationStateWeightNodeKey, fields));
    const Guid compare = scene.Make("Animation.Greater.Float");
    scene.Link(weight, compare, "A");
    scene.document.SetPin(compare, "B", env.FloatValue(0.5f));
    scene.Show(scene.Join("Animation.And", scene.Bool("Grounded"), compare));
    REQUIRE(scene.Reads("Grounded and (State Weight(Main, Run) > 0.5)"));

    const nodegraph::GraphReadView view(scene.document.document, env.documentNodes.Registry());
    const auto describe = [&](Allocator& allocator, AnimationConditionText& out) noexcept {
        return DescribeAnimationCondition(view, env.documentNodes.Catalog(), scene.transition.node,
                                          allocator, out);
    };
    test::NFailAllocator failing(env.Memory());
    failing.DisableFailure();
    AnimationConditionText condition;
    REQUIRE(describe(failing, condition));
    const uint64 attempts = failing.Attempts();
    CHECK(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto described = describe(failing, condition);
        CHECK(!described && described.Error() == ErrorCode::OutOfMemory);
    }
}

} // namespace animation_condition_text_tests
