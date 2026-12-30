#include "ControlRigConversionScene.h"
#include "ControlRigRandomGraph.h"

#include <Base/InitializerList.h>

// 접은 그래프와 함수를 서로 바꿀 때, 값을 주고받는 연결이 뜻을 지키는지 본다
// (Docs/Design/ControlRig 16.8절).
namespace rocks::rig_tools_test {

namespace {

using Problem = ControlRigConversionProblem;

nodegraph::PinTypeId TypeOfPin(Conversion& conversion, Guid node, StringView pin) noexcept {
    CompileScene& scene = conversion.scene;
    const nodegraph::GraphReadView view = conversion.edit.mutator.View();
    nodegraph::PinList pins(scene.env.allocator);
    CHECK(view.CollectPins(scene.Main(), scene.Node(node), pins));
    for (const nodegraph::PinDescriptor& each : pins.View()) {
        if (each.key == scene.env.N(pin)) {
            return each.type;
        }
    }

    return nodegraph::UnresolvedPinType;
}

// node에 없어진 핀을 더한다. 값이 없어 연결이 끊기면 핀도 없어진다.
void AddOrphan(GraphScene& scene, nodegraph::Graph& graph, Guid node, StringView pin,
               nodegraph::PinDirection direction) noexcept {
    nodegraph::RetainedPin orphan(scene.env.allocator);
    orphan.key = scene.env.N(pin);
    orphan.direction = direction;
    CHECK(GraphScene::NodeIn(graph, node).retainedPins.TryPushBack(Move(orphan)));
}

} // namespace

// 그대로 지나는 값은 안의 다른 핀에 맞춰 바뀌지 않는다. 바깥의 타입 그대로 나온다.
TEST(ControlRigConversion_PassedValuesKeepTheirType) {
    ToolsEnv env;
    REQUIRE(env.ready);
    struct Case {
        StringView source;
        StringView inside;
    };

    for (const Case& each : {Case{"Int", "Float"}, Case{"Rotator", "Quaternion"}}) {
        CompileScene scene(env);
        Inner inner(scene, 1);
        inner.Input("Value", each.source);
        inner.Output("Same", each.source);
        inner.Output("Sum", "Float");
        const Guid target = inner.Add("Test.Target");
        inner.Connect(inner.entry, "Value", target, each.inside);
        inner.Connect(inner.entry, "Value", inner.exit, "Same");
        inner.Connect(target, "Result", inner.exit, "Sum");
        const Guid owner = inner.Close(scene.Main());
        Store(scene, inner);
        const Guid source = scene.Add("Test.Source");
        scene.Connect(source, each.source, owner, "Value");
        const Guid reader = scene.Add("Test.Target");
        scene.Connect(owner, "Same", reader, each.source);
        scene.Log(reader, "Result");
        scene.Log(owner, "Sum");
        REQUIRE(scene.Start());
        Conversion conversion(scene);
        REQUIRE(conversion.ToFunction(MainGraphId, owner));
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
        for (const nodegraph::GraphEdge& edge : scene.Main().edges) {
            if (edge.toNode == reader) {
                CHECK(edge.fromNode == conversion.result.node);
                auto pin = env.names.Acquire(edge.fromPin);
                REQUIRE(pin);
                type = TypeOfPin(conversion, edge.fromNode, pin.Value().View());
            }
        }

        CHECK(type != nodegraph::UnresolvedPinType);
        CHECK(type == TypeOfPin(conversion, source, each.source));
        CHECK(scene.Start());
    }
}

// 접은 그래프의 값은 어디에서나 읽을 수 있지만 함수의 출력은 부른 뒤에만 있다. 그 밖에서 읽으면
// 읽는 노드를 알리고 바꾸지 않는다.
TEST(ControlRigConversion_OutputsAreReadAfterTheCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Shape : uint8 {
        // 거절하는 것이다.
        NotConnected,
        OtherEvent,
        OutsideBranch,
        OutsideLoop,
        Earlier,
        EarlierInSequence,
        ThroughValue,
        // 바꿀 수 있는 것이다.
        After,
        InsideBranch,
        LaterInSequence,
        NotExecuted,
        ExecutedValue
    };

    for (const Shape shape :
         {Shape::NotConnected, Shape::OtherEvent, Shape::OutsideBranch, Shape::OutsideLoop,
          Shape::Earlier, Shape::EarlierInSequence, Shape::ThroughValue, Shape::After,
          Shape::InsideBranch, Shape::LaterInSequence, Shape::NotExecuted, Shape::ExecutedValue}) {
        CompileScene scene(env);
        Inner inner(scene, 1);
        inner.Input("Run", "Execution");
        inner.Output("Done", "Execution");
        inner.Output("Sum", "Float");
        inner.Output("Echoed", "Float");
        const Guid echo = inner.Add("Test.Echo");
        const Guid add = inner.Add("Test.Add");
        inner.Connect(inner.entry, "Run", echo, "Execute");
        inner.Connect(echo, "Then", inner.exit, "Done");
        inner.SetNumber(echo, "Value", 5.0);
        inner.SetNumber(add, "A", 3.0);
        inner.Connect(add, "Result", inner.exit, "Sum");
        inner.Connect(echo, "Result", inner.exit, "Echoed");
        const Guid owner = inner.Close(scene.Main());
        Store(scene, inner);
        const auto run = [&]() noexcept {
            scene.Connect(scene.lineNode, scene.linePin, owner, "Run");
            scene.From(owner, "Done");
        };
        Guid reader;
        usize warnings = 0;
        switch (shape) {
        case Shape::NotConnected:
            // 안의 실행 노드는 돌지 않지만 값은 나온다.
            reader = scene.Log(owner, "Sum");
            warnings = 1;
            break;
        case Shape::OtherEvent:
            run();
            scene.From(scene.Add(ControlRigBackwardNodeKey), "Then");
            reader = scene.Log(owner, "Sum");
            break;
        case Shape::OutsideBranch:
        case Shape::ThroughValue:
        case Shape::ExecutedValue: {
            const Guid branch = scene.Step(ControlRigBranchNodeKey);
            scene.From(branch, "True");
            run();
            scene.From(branch, "Completed");
            if (shape == Shape::ThroughValue) {
                const Guid other = scene.Add("Test.Add");
                scene.Connect(owner, "Echoed", other, "A");
                scene.Connect(owner, "Sum", other, "B");
                reader = scene.Log(other, "Result");
                warnings = 1;
            } else {
                // 도는 노드의 값은 전에도 기본값이었다.
                const bool isExecuted = shape == Shape::ExecutedValue;
                reader = scene.Log(owner, isExecuted ? StringView("Echoed") : StringView("Sum"));
                warnings = isExecuted ? 1 : 0;
            }
            break;
        }
        case Shape::OutsideLoop: {
            const Guid loop = scene.Step(ControlRigForLoopNodeKey);
            scene.From(loop, "Body");
            run();
            scene.From(loop, "Completed");
            reader = scene.Log(owner, "Sum");
            break;
        }
        case Shape::Earlier:
            reader = scene.Log(owner, "Sum");
            run();
            break;
        case Shape::EarlierInSequence:
        case Shape::LaterInSequence: {
            const bool isLater = shape == Shape::LaterInSequence;
            const Guid sequence = scene.Step(ControlRigSequenceNodeKey);
            scene.From(sequence, isLater ? StringView("Then0") : StringView("Then1"));
            run();
            scene.From(sequence, isLater ? StringView("Then1") : StringView("Then0"));
            reader = scene.Log(owner, "Sum");
            break;
        }
        case Shape::InsideBranch: {
            run();
            const Guid branch = scene.Step(ControlRigBranchNodeKey);
            scene.SetNumber(branch, "Condition", 1.0);
            scene.From(branch, "True");
            reader = scene.Log(owner, "Sum");
            break;
        }
        case Shape::NotExecuted:
            // 돌지 않는 노드가 읽는 것은 상관없다.
            run();
            scene.From(scene.Add("Test.Echo"), "Then");
            reader = scene.Log(owner, "Sum");
            warnings = 2;
            break;
        case Shape::After:
            run();
            reader = scene.Log(owner, "Sum");
            break;
        }

        const bool isStarted = scene.Start(warnings);
        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        const bool isAllowed = shape >= Shape::After;
        const bool isRight =
            isStarted &&
            (isAllowed ? conversion.ToFunction(MainGraphId, owner) && scene.Start(warnings)
                       : conversion.Refuses(MainGraphId, owner, Problem::OutputReadBeforeCall,
                                            reader, "Value"));
        if (!isRight) {
            printf("  shape %u\n", static_cast<uint32>(shape));
        }

        CHECK(isRight);
    }
}

// 접은 그래프에서 나온 값이 바깥을 돌아 다시 들어가면 함수로는 부를 차례가 없다.
TEST(ControlRigConversion_OutputsDoNotFeedTheCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isPure : {true, false}) {
        CompileScene scene(env);
        Inner inner(scene, 1);
        inner.Input("Second", "Float");
        inner.Output("First", "Float");
        inner.Output("Sum", "Float");
        const Guid first = inner.Add(isPure ? StringView("Test.Add") : StringView("Test.Echo"));
        const Guid second = inner.Add(isPure ? StringView("Test.Add") : StringView("Test.Echo"));
        const StringView value = isPure ? "A" : "Value";
        inner.SetNumber(first, value, 2.0);
        inner.Connect(first, "Result", inner.exit, "First");
        inner.Connect(inner.entry, "Second", second, value);
        inner.Connect(second, "Result", inner.exit, "Sum");
        if (!isPure) {
            inner.Input("Run", "Execution");
            inner.Output("Done", "Execution");
            inner.Connect(inner.entry, "Run", first, "Execute");
            inner.Connect(first, "Then", second, "Execute");
            inner.Connect(second, "Then", inner.exit, "Done");
        }

        const Guid owner = inner.Close(scene.Main());
        Store(scene, inner);
        if (!isPure) {
            scene.Connect(scene.lineNode, scene.linePin, owner, "Run");
            scene.From(owner, "Done");
        }

        const Guid add = scene.Add("Test.Add");
        scene.Connect(owner, "First", add, "A");
        scene.SetNumber(add, "B", 1.0);
        scene.Connect(add, "Result", owner, "Second");
        scene.Log(owner, "Sum");
        REQUIRE(scene.Start() && scene.Logs(3.0));
        Conversion conversion(scene);
        CHECK(conversion.Refuses(MainGraphId, owner, Problem::OutputFeedsInput, owner, "Second"));
    }
}

// 부르는 노드도 같다. 늘 도는 자리가 아닌 곳에서 읽던 출력은 펴면 값이 달라진다.
TEST(ControlRigConversion_CallsAreReadAfterTheyRun) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isExecuted : {true, false}) {
        CompileScene scene(env);
        FunctionGraph reach(scene, 1);
        reach.Output(11);
        const Guid source = isExecuted ? reach.Step("Test.Echo") : reach.Add("Test.Add");
        reach.SetNumber(source, isExecuted ? StringView("Value") : StringView("A"), 4.0);
        reach.Return(11, source, "Result");
        reach.Store();
        const Guid branch = scene.Step(ControlRigBranchNodeKey);
        scene.From(branch, "True");
        const Guid call = scene.Call(1);
        scene.From(branch, "Completed");
        const Guid reader = scene.Log(call, PinKey(11));
        REQUIRE(scene.Start(1) && scene.Logs(0.0));
        Conversion conversion(scene);
        if (isExecuted) {
            REQUIRE(conversion.ToCollapsed(MainGraphId, call));
            CHECK(scene.Start(1) && scene.Logs(0.0));
        } else {
            CHECK(conversion.RefusesCall(MainGraphId, call, Problem::OutputReadBeforeCall, reader,
                                         "Value"));
        }
    }
}

// 이어져 있어도 값을 주는 것이 없는 핀은 자기 값을 쓴다. 바꾼 뒤에도 그렇다.
TEST(ControlRigConversion_LinksWithoutASourceKeepTheValue) {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 부르는 노드가 재경유를 읽거나, 아무것도 주지 않는 접힌 그래프의 경계를 읽는다.
    for (const bool isBoundary : {true, false}) {
        CompileScene scene(env);
        FunctionGraph reach(scene, 1, true);
        reach.Input(1);
        reach.Input(2, RigValueType::Vec3);
        reach.Output(11);
        reach.Output(12);
        const double preset = 6.0;
        reach.Output(13, RigValueType::Float, false, Span<const double>(&preset, 1));
        reach.Connect(reach.entry, PinKey(1), reach.exit, PinKey(11));
        reach.Connect(reach.entry, PinKey(2, 'Y'), reach.exit, PinKey(12));
        reach.Connect(reach.Add(nodegraph::RerouteNodeTypeName), "Out", reach.exit, PinKey(13));
        reach.Store();
        Inner inner(scene, 1);
        nodegraph::Graph& graph = isBoundary ? inner.graph : scene.Main();
        const Guid call = scene.AddTo(graph, ControlRigCallFunctionNodeKey,
                                      CallFunctionProperties(env, FunctionId(1)));
        const Guid idle = isBoundary ? inner.entry : scene.Add(nodegraph::RerouteNodeTypeName);
        const StringView idlePin = isBoundary ? "Idle" : "Out";
        scene.ConnectIn(graph, idle, idlePin, call, PinKey(1));
        scene.ConnectIn(graph, idle, idlePin, call, PinKey(2, 'Y'));
        const double four = 4.0;
        scene.SetPinIn(graph, call, PinKey(1), Span<const double>(&four, 1));
        const double vector[] = {7.0, 8.0, 9.0};
        scene.SetPinIn(graph, call, PinKey(2), vector);
        Guid from = call;
        Guid graphId = MainGraphId;
        if (isBoundary) {
            graphId = inner.graph.id;
            inner.Input("Idle", "Float");
            const StringView names[] = {"A", "B", "C"};
            for (uint32 index = 0; index < 3; ++index) {
                inner.Output(names[index], "Float");
                inner.Connect(call, PinKey(11 + index), inner.exit, names[index]);
            }

            from = inner.Close(scene.Main());
        }

        for (uint32 index = 0; index < 3; ++index) {
            const StringView names[] = {"A", "B", "C"};
            scene.Log(from, isBoundary ? names[index] : StringView(PinKey(11 + index)));
        }

        if (isBoundary) {
            Store(scene, inner);
        }

        REQUIRE(scene.Start() && scene.Logs(4.0, 8.0, 6.0));
        Conversion conversion(scene);
        REQUIRE(conversion.ToCollapsed(graphId, call));
        CHECK(scene.Start() && scene.Logs(4.0, 8.0, 6.0));
        // 되돌려도 같다.
        REQUIRE(conversion.ToFunction(graphId, conversion.result.node));
        CHECK(scene.Start() && scene.Logs(4.0, 8.0, 6.0));
    }
}

// 함수는 입력에 이은 변수의 사본을 고치고, 접은 그래프는 변수를 고친다. 바꿔도 그렇다.
TEST(ControlRigConversion_VariablesChangedAcross) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        FunctionGraph reach(scene, 1);
        reach.Input(1, RigValueType::Float, true);
        const Guid append = reach.Step("Test.Append");
        reach.Connect(reach.entry, PinKey(1), append, "Values");
        reach.SetNumber(append, "Value", 7.0);
        reach.Return();
        reach.Store();
        const Guid call = scene.Call(1);
        scene.Connect(scene.Get("log", RigValueType::Float, true), "Value", call, PinKey(1));
        scene.Log(2.0);
        REQUIRE(scene.Start() && scene.Logs(2.0));
        Conversion conversion(scene);
        REQUIRE(conversion.ToCollapsed(MainGraphId, call));
        CHECK(scene.Start() && scene.Logs(2.0));
        // 사이의 Constant 덕에 다시 함수로 바꿀 수 있다.
        REQUIRE(conversion.ToFunction(MainGraphId, conversion.result.node));
        CHECK(scene.Start() && scene.Logs(2.0));
    }

    // 안에서 읽은 변수와, 함수를 그대로 지나는 변수를 바깥에서 고친다.
    for (const bool isPassed : {true, false}) {
        CompileScene scene(env);
        FunctionGraph reach(scene, 1, true);
        reach.Input(1, RigValueType::Float, true);
        reach.Output(11, RigValueType::Float, true);
        const Guid inside = reach.Get("log", RigValueType::Float, true);
        reach.Connect(isPassed ? reach.entry : inside,
                      isPassed ? StringView(PinKey(1)) : StringView("Value"), reach.exit,
                      PinKey(11));
        reach.Store();
        const Guid call = scene.AddCall(1);
        const Guid outside = scene.Get("log", RigValueType::Float, true);
        scene.Connect(outside, "Value", call, PinKey(1));
        const Guid append = scene.Step("Test.Append");
        scene.Connect(call, PinKey(11), append, "Values");
        scene.SetNumber(append, "Value", 7.0);
        scene.Log(2.0);
        REQUIRE(scene.Start() && scene.Logs(2.0));
        Conversion conversion(scene);
        REQUIRE(conversion.ToCollapsed(MainGraphId, call));
        CHECK(scene.Start() && scene.Logs(2.0));
        Inner inner(scene, 1);
        inner.Input("In", "Float[]");
        inner.Output("List", "Float[]");
        const Guid get = scene.AddTo(inner.graph, ControlRigGetVariableNodeKey,
                                     env.Variable("log", RigValueType::Float, true));
        inner.Connect(isPassed ? inner.entry : get, isPassed ? StringView("In") : "Value",
                      inner.exit, "List");
        const Guid owner = inner.Close(scene.Main());
        const Guid exit = inner.exit;
        Store(scene, inner);
        scene.Connect(outside, "Value", owner, "In");
        const Guid change = scene.Step("Test.Append");
        scene.Connect(owner, "List", change, "Values");
        scene.SetNumber(change, "Value", 9.0);
        REQUIRE(scene.Start() && scene.Logs(2.0, 9.0));
        Conversion refused(scene);
        CHECK(refused.Refuses(MainGraphId, owner, Problem::VariableChangedAcross, exit, "List"));
    }

    CompileScene scene(env);
    Inner inner(scene, 1);
    inner.Input("Run", "Execution");
    inner.Input("List", "Float[]");
    const Guid append = inner.Add("Test.Append");
    inner.Connect(inner.entry, "Run", append, "Execute");
    inner.Connect(inner.entry, "List", append, "Values");
    inner.SetNumber(append, "Value", 7.0);
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    scene.Connect(scene.lineNode, scene.linePin, owner, "Run");
    scene.Connect(scene.Get("log", RigValueType::Float, true), "Value", owner, "List");
    REQUIRE(scene.Start() && scene.Logs(7.0));
    Conversion conversion(scene);
    CHECK(conversion.Refuses(MainGraphId, owner, Problem::VariableChangedAcross, owner, "List"));
}

// 부른 뒤에 도는 노드의 값은 부를 때 읽을 수 없다.
TEST(ControlRigConversion_InputsAreReadyForTheCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isPure : {true, false}) {
        CompileScene scene(env);
        Inner inner(scene, 1);
        inner.Input("Late", "Float");
        inner.Output("Early", "Float");
        inner.Output("Sum", "Float");
        const Guid early = inner.Add("Test.Add");
        const Guid sum = inner.Add("Test.Add");
        inner.SetNumber(early, "A", 1.0);
        inner.Connect(early, "Result", inner.exit, "Early");
        inner.Connect(inner.entry, "Late", sum, "A");
        inner.Connect(sum, "Result", inner.exit, "Sum");
        if (!isPure) {
            inner.Input("Run", "Execution");
            inner.Output("Done", "Execution");
            inner.Connect(inner.entry, "Run", inner.exit, "Done");
        }

        const Guid owner = inner.Close(scene.Main());
        Store(scene, inner);
        if (!isPure) {
            scene.Connect(scene.lineNode, scene.linePin, owner, "Run");
            scene.From(owner, "Done");
        }

        scene.Log(owner, "Early");
        const Guid echo = scene.Step("Test.Echo");
        scene.SetNumber(echo, "Value", 5.0);
        scene.Connect(echo, "Result", owner, "Late");
        scene.Log(owner, "Sum");
        REQUIRE(scene.Start() && scene.Logs(1.0, 5.0));
        Conversion conversion(scene);
        CHECK(conversion.Refuses(MainGraphId, owner, Problem::InputNotReady, owner, "Late"));
    }
}

// 옮길 연결의 반대쪽 핀이 없어진 것이면 다시 이을 수 없다.
TEST(ControlRigConversion_RefusesOrphanedNeighbors) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Place : uint8 {
        Inside,
        Reader,
        Source
    };

    for (const Place place : {Place::Inside, Place::Reader, Place::Source}) {
        CompileScene scene(env);
        Inner inner(scene, 1);
        inner.Input("Value", "Float");
        inner.Output("Sum", "Float");
        const Guid add = inner.Add("Test.Add");
        inner.Connect(inner.entry, "Value", add,
                      place == Place::Inside ? StringView("Gone") : StringView("A"));
        inner.Connect(add, "Result", inner.exit, "Sum");
        const Guid owner = inner.Close(scene.Main());
        FunctionGraph reach(scene, 1, true);
        reach.Input(1);
        reach.Output(11);
        reach.Connect(reach.entry, PinKey(1), reach.exit, PinKey(11));
        reach.Store();
        const Guid call = scene.AddCall(1);
        const Guid source = scene.Add("Test.Add");
        const Guid reader = scene.Add("Test.Add");
        const StringView result = place == Place::Source ? "Gone" : "Result";
        scene.Connect(source, result, owner, "Value");
        scene.Connect(source, result, call, PinKey(1));
        scene.Connect(owner, "Sum", reader, place == Place::Reader ? StringView("Gone") : "A");
        scene.Connect(call, PinKey(11), reader,
                      place == Place::Reader ? StringView("Lost") : StringView("B"));
        Guid at = add;
        if (place == Place::Inside) {
            AddOrphan(scene, inner.graph, add, "Gone", nodegraph::PinDirection::Input);
        } else if (place == Place::Reader) {
            at = reader;
            AddOrphan(scene, scene.Main(), at, "Gone", nodegraph::PinDirection::Input);
            AddOrphan(scene, scene.Main(), at, "Lost", nodegraph::PinDirection::Input);
        } else {
            at = source;
            AddOrphan(scene, scene.Main(), at, "Gone", nodegraph::PinDirection::Output);
        }

        Store(scene, inner);
        (void)scene.Compile();
        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        CHECK(conversion.Refuses(MainGraphId, owner, Problem::HasOrphanedPin, at, "Gone"));
        if (place != Place::Inside) {
            CHECK(conversion.RefusesCall(MainGraphId, call, Problem::HasOrphanedPin, at,
                                         place == Place::Reader ? StringView("Lost") : "Gone"));
        }
    }
}

namespace {

// 문서의 주 그래프에서 고른 노드를 접는다. 건너는 연결마다 경계 핀이 하나다.
class RandomFold {
public:
    RandomFold(CompileScene& scene, RandomStream& random) noexcept
        : scene_(scene), random_(random), inner_(scene, 1), taken_(scene.env.allocator) {
    }

    // 접은 노드다.
    Guid Fold() noexcept {
        nodegraph::Graph& main = scene_.Main();
        const Name forward = scene_.env.N(ControlRigForwardNodeKey);
        // 실행 줄에서 이어진 몇 개와 값 노드 여럿을 고른다.
        const uint32 start = random_.NextUInt32Below(static_cast<uint32>(main.nodes.Size()));
        Guid next = main.nodes[start].type == forward ? Guid{} : main.nodes[start].id;
        for (uint32 left = 1 + random_.NextUInt32Below(4); left > 0 && next != Guid{}; --left) {
            CHECK(taken_.TryPushBack(next));
            const Guid current = next;
            next = Guid{};
            for (const nodegraph::GraphEdge& edge : main.edges) {
                if (edge.fromNode == current && edge.toPin == scene_.env.N("Execute") &&
                    !IsTaken(edge.toNode)) {
                    next = edge.toNode;
                }
            }
        }

        const uint32 percent = random_.NextUInt32Below(60);
        for (const nodegraph::GraphNode& node : main.nodes) {
            if (node.type != forward && !IsTaken(node.id) &&
                random_.NextUInt32Below(100) < percent && !HasExecution(node.id)) {
                CHECK(taken_.TryPushBack(node.id));
            }
        }

        const Guid owner = inner_.Close(main);
        Split(owner);
        for (usize index = main.nodes.Size(); index-- > 0;) {
            if (IsTaken(main.nodes[index].id)) {
                CHECK(inner_.graph.nodes.TryPushBack(Move(main.nodes[index])));
                CHECK(main.nodes.TryRemoveAt(index));
            }
        }

        Store(scene_, inner_);
        return owner;
    }

private:
    bool IsTaken(Guid node) const noexcept {
        for (const Guid& each : taken_) {
            if (each == node) {
                return true;
            }
        }

        return false;
    }

    bool HasExecution(Guid node) noexcept {
        for (const nodegraph::GraphEdge& edge : scene_.Main().edges) {
            if (edge.toNode == node && edge.toPin == scene_.env.N("Execute")) {
                return true;
            }
        }

        return false;
    }

    // 연결을 안과 밖으로 나눈다.
    void Split(Guid owner) noexcept {
        nodegraph::Graph& main = scene_.Main();
        Array<nodegraph::GraphEdge> edges(Move(main.edges));
        main.edges = Array<nodegraph::GraphEdge>(scene_.env.allocator);
        for (const nodegraph::GraphEdge& edge : edges) {
            const bool isFromInside = IsTaken(edge.fromNode);
            const bool isToInside = IsTaken(edge.toNode);
            if (isFromInside == isToInside) {
                CHECK((isFromInside ? inner_.graph : main).edges.TryPushBack(edge));
                continue;
            }

            StringBuilder<> name(scene_.env.allocator);
            CHECK(name.TryAppend(isToInside ? StringView("In") : StringView("Out")));
            for (uint32 number = count_++, power = 1000; power > 0; power /= 10) {
                const char digit = static_cast<char>('0' + number / power % 10);
                CHECK(name.TryAppend(StringView(&digit, 1)));
            }

            const bool isExecution = edge.toPin == scene_.env.N("Execute");
            const StringView type = isExecution ? "Execution" : "Any";
            nodegraph::GraphEdge outside = edge;
            nodegraph::GraphEdge inside = edge;
            if (isToInside) {
                inner_.Input(name.View(), type);
                outside.toNode = owner;
                outside.toPin = scene_.env.N(name.View());
                inside.fromNode = inner_.entry;
                inside.fromPin = outside.toPin;
            } else {
                inner_.Output(name.View(), type);
                outside.fromNode = owner;
                outside.fromPin = scene_.env.N(name.View());
                inside.toNode = inner_.exit;
                inside.toPin = outside.fromPin;
            }

            CHECK(main.edges.TryPushBack(outside));
            CHECK(inner_.graph.edges.TryPushBack(inside));
        }
    }

    CompileScene& scene_;
    RandomStream& random_;
    Inner inner_;
    Array<Guid> taken_;
    uint32 count_ = 0;
};

} // namespace

// 무작위로 접은 그래프를 함수로 바꾼다. 받아들인 것은 언제나 컴파일되고, 변수를 고치지 않는
// 그래프면 결과도 같다.
TEST(ControlRigConversion_RandomFolds) {
    ToolsEnv env;
    REQUIRE(env.ready);
    uint32 converted = 0;
    uint32 compared = 0;
    uint32 refused = 0;
    for (uint32 seed = 1; seed <= 1200; ++seed) {
        RandomGraph graph(env, seed, 6 + seed % 24);
        CompileScene& scene = graph.scene;
        bool hasSet = false;
        for (const nodegraph::GraphNode& node : scene.Main().nodes) {
            hasSet = hasSet || node.type == env.N(ControlRigSetVariableNodeKey);
        }

        RandomStream random(seed * 77);
        const Guid owner = RandomFold(scene, random).Fold();
        REQUIRE(scene.Compile() == ErrorCode::None);
        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        conversion.commands.Clear();
        REQUIRE(conversion.Take(BuildCollapsedToFunctionCommands(
            conversion.edit.mutator.View(), &conversion.edit.layout, env.Catalog(), MainGraphId,
            owner, "", conversion.edit.ids, conversion.commands)));
        if (conversion.result.problem != Problem::None) {
            ++refused;
            continue;
        }

        REQUIRE(conversion.edit.Execute(conversion.commands));
        const ErrorCode compiled = scene.Compile();
        if (compiled != ErrorCode::None) {
            printf("  seed %u\n", seed);
            scene.PrintDiagnostics();
        }

        CHECK(compiled == ErrorCode::None);
        ++converted;
        if (compiled != ErrorCode::None || hasSet) {
            continue;
        }

        ++compared;
        REQUIRE(scene.Start(scene.diagnostics.items.Size()));
        graph.Evaluate();
        (void)scene.Run();
        const Span<const double> found = scene.Variable("log").Values<double>();
        bool isSame = found.Size() == graph.log.Size();
        for (usize index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index] == graph.log[index];
        }

        if (!isSame) {
            printf("  seed %u: different result\n", seed);
        }

        CHECK(isSame);
    }

    printf("  %u converted, %u compared, %u refused\n", converted, compared, refused);
    CHECK(converted > 200 && compared > 50 && refused > 100);
}

} // namespace rocks::rig_tools_test
