#include "ControlRigConversionScene.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 접은 그래프를 함수로 바꾸는 명령의 시험이다(Docs/Design/ControlRig 16.8절).
namespace rocks::rig_tools_test {

namespace {

using Problem = ControlRigConversionProblem;
using InputProperties = ControlRigFunctionInputProperties;
using OutputProperties = ControlRigFunctionOutputProperties;

bool IsPure(const GraphScene& scene, const nodegraph::GraphNode& input) noexcept {
    auto reader = Read<InputProperties>(scene.env, input.properties.bytes.View());
    auto isPure = reader.ReadBool("isPure", false);
    CHECK(isPure);
    return isPure && isPure.Value();
}

// 실행 노드 하나가 든 접은 노드다. 받은 값을 log에 적고 두 배를 낸다.
struct StepScene {
    explicit StepScene(ToolsEnv& env, StringView runKey = "In0",
                       StringView doneKey = "Out0") noexcept
        : scene(env), inner(scene, 1) {
        inner.Input(runKey, "Execution");
        inner.Input("In1", "Float");
        inner.Output(doneKey, "Execution");
        inner.Output("Out1", "Float");
        echo = inner.Add("Test.Echo");
        add = inner.Add("Test.Add");
        inner.Connect(inner.entry, runKey, echo, "Execute");
        inner.Connect(inner.entry, "In1", echo, "Value");
        inner.Connect(echo, "Result", add, "A");
        inner.Connect(echo, "Result", add, "B");
        inner.Connect(echo, "Then", inner.exit, doneKey);
        inner.Connect(add, "Result", inner.exit, "Out1");
        graph = inner.graph.id;
        owner = inner.Close(scene.Main());
        Store(scene, inner);
        scene.Connect(scene.lineNode, scene.linePin, owner, runKey);
        scene.From(owner, doneKey);
    }

    CompileScene scene;
    Inner inner;
    Guid echo;
    Guid add;
    Guid graph;
    Guid owner;
};

} // namespace

// 하는 일이 그대로다. 노드의 id도 그대로이고, 되돌리면 앞의 문서다. 저절로 붙은 경계의 이름은 안의
// 핀의 이름으로 바뀐다.
TEST(ControlRigToFunction_KeepsTheResult) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isWritten : {true, false}) {
        StepScene step(env);
        CompileScene& scene = step.scene;
        if (isWritten) {
            scene.SetNumber(step.owner, "In1", 4.0);
        } else {
            const Guid source = scene.Add("Test.Add");
            scene.SetNumber(source, "A", 4.0);
            scene.Connect(source, "Result", step.owner, "In1");
        }

        scene.Log(step.owner, "Out1");
        REQUIRE(scene.Start() && scene.Logs(8.0));
        Conversion conversion(scene);
        const Array<uint8> before = conversion.edit.Bytes();
        REQUIRE(conversion.edit.ready && conversion.ToFunction(MainGraphId, step.owner));
        const ControlRigFunctionNodes made = conversion.Function();
        REQUIRE(made.isValid && made.output != nullptr);
        CHECK(!IsPure(scene, *made.input));
        CHECK(PinNames<InputProperties>(scene, made.input->id, "inputs").View() == "Value");
        CHECK(PinNames<OutputProperties>(scene, made.output->id, "outputs").View() == "Result");
        CHECK(&NodeOf(scene, step.echo) >= made.graph->nodes.Data());
        CHECK(Title(scene, conversion.result.node).View() == "Function");
        CHECK(scene.document.graphs.Size() == 2);
        CHECK(scene.Start() && scene.Logs(8.0));
        CHECK(conversion.edit.Undo());
        CHECK(EditScene::IsSame(conversion.edit.Bytes(), before));
        CHECK(scene.Start() && scene.Logs(8.0));
    }
}

// 사용자가 지은 이름은 그대로 쓰고, 함수의 이름은 겹치지 않게 한다.
TEST(ControlRigToFunction_ChoosesNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isNamed : {true, false}) {
        StepScene step(env, "Run", "Done");
        CompileScene& scene = step.scene;
        FunctionGraph other(scene, 1);
        other.name = "Reach";
        other.Return();
        other.Store();
        REQUIRE(scene.Start());
        Conversion conversion(scene);
        nodegraph::GraphCommandList rename(env.allocator);
        CHECK(
            rename.RenameGraph(step.graph, isNamed ? StringView("Lift") : StringView("Collapsed")));
        REQUIRE(conversion.edit.Execute(rename));
        REQUIRE(conversion.ToFunction(MainGraphId, step.owner));
        CHECK(Title(scene, conversion.result.node).View() ==
              (isNamed ? StringView("Lift") : StringView("Function")));
        CHECK(conversion.edit.Undo());
        REQUIRE(conversion.ToFunction(MainGraphId, step.owner, "reach"));
        CHECK(Title(scene, conversion.result.node).View() == "reach_1");
        CHECK(scene.Start());
    }
}

// 값만 내는 그래프는 Pure 함수다. 값이 그대로 지나는 경계와, 적은 값만 있는 출력도 된다.
TEST(ControlRigToFunction_ValuesOnly) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    Inner inner(scene, 1);
    inner.Input("Left", "Float");
    inner.Output("Sum", "Float");
    inner.Output("Same", "Float");
    inner.Output("Fixed", "Float");
    inner.Output("Nothing", "Float");
    const Guid add = inner.Add("Test.Add");
    inner.Connect(inner.entry, "Left", add, "A");
    inner.SetNumber(add, "B", 1.0);
    inner.Connect(add, "Result", inner.exit, "Sum");
    inner.Connect(inner.entry, "Left", inner.exit, "Same");
    inner.SetNumber(inner.exit, "Fixed", 7.0);
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    scene.SetNumber(owner, "Left", 3.0);
    scene.Log(owner, "Sum");
    scene.Log(owner, "Same");
    scene.Log(owner, "Fixed");
    // 값이 없는 출력을 이은 핀은 자기 값을 쓴다.
    const Guid idle = scene.Log(owner, "Nothing");
    scene.SetNumber(idle, "Value", 9.0);
    REQUIRE(scene.Start() && scene.Logs(4.0, 3.0, 7.0, 9.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToFunction(MainGraphId, owner));
    const ControlRigFunctionNodes made = conversion.Function();
    REQUIRE(made.isValid && made.output != nullptr);
    CHECK(IsPure(scene, *made.input));
    CHECK(PinNames<InputProperties>(scene, made.input->id, "inputs").View() == "Left");
    CHECK(PinNames<OutputProperties>(scene, made.output->id, "outputs").View() == "Sum,Same,Fixed");
    CHECK(!HasPin(conversion.edit, MainGraphId, conversion.result.node, "Execute"));
    CHECK(scene.Start() && scene.Logs(4.0, 3.0, 7.0, 9.0));
}

// 적지도 잇지도 않은 입력은 안의 핀의 값을 쓴다. 값이 하나면 함수 핀의 기본값이 되고, 여럿이면 핀을
// 만들지 않는다.
TEST(ControlRigToFunction_OpenInputsKeepTheInnerValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    Inner inner(scene, 1);
    inner.Input("Same", "Float");
    inner.Input("Different", "Float");
    inner.Input("Part", "Float");
    inner.Input("Unused", "Float");
    inner.Output("First", "Float");
    inner.Output("Second", "Float");
    inner.Output("Third", "Float");
    inner.Output("Through", "Float");
    const Guid first = inner.Add("Test.Add");
    const Guid second = inner.Add("Test.Add");
    const Guid part = inner.Add("Test.Target");
    inner.Connect(inner.entry, "Same", first, "A");
    inner.Connect(inner.entry, "Same", first, "B");
    inner.SetNumber(first, "A", 2.0);
    inner.SetNumber(first, "B", 2.0);
    inner.Connect(inner.entry, "Same", inner.exit, "Through");
    inner.Connect(inner.entry, "Different", second, "A");
    inner.Connect(inner.entry, "Different", second, "B");
    inner.SetNumber(second, "A", 5.0);
    inner.Connect(inner.entry, "Part", part, "Vec3.Y");
    inner.Connect(first, "Result", inner.exit, "First");
    inner.Connect(second, "Result", inner.exit, "Second");
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    scene.Log(owner, "First");
    scene.Log(owner, "Second");
    scene.SetNumber(scene.Log(owner, "Through"), "Value", 6.0);
    REQUIRE(scene.Start() && scene.Logs(4.0, 5.0, 6.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToFunction(MainGraphId, owner));
    const ControlRigFunctionNodes made = conversion.Function();
    REQUIRE(made.isValid && made.output != nullptr);
    CHECK(PinNames<InputProperties>(scene, made.input->id, "inputs").View() == "Same");
    CHECK(PinNames<OutputProperties>(scene, made.output->id, "outputs").View() == "First,Second");
    CHECK(scene.Start() && scene.Logs(4.0, 5.0, 6.0));
}

// 성분과 Any 핀, 배열, 저절로 바뀌는 타입으로 가는 값도 그대로다.
TEST(ControlRigToFunction_EveryKindOfPin) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddBone("hand");
    Inner inner(scene, 1);
    inner.Input("Run", "Execution");
    inner.Input("Whole", "Any");
    inner.Input("List", "Float[]");
    inner.Input("Height", "Float");
    inner.Output("Done", "Execution");
    inner.Output("Any", "Any");
    inner.Output("Items", "Float[]");
    inner.Output("Up", "Float");
    const Guid place = inner.Add("Test.Place");
    const double bone = static_cast<double>(RigElementKind::Bone);
    const StringView hand = "hand";
    scene.SetPinIn(inner.graph, place, "Item", Span<const double>(&bone, 1),
                   Span<const StringView>(&hand, 1));
    const Guid pass = inner.Add("Test.Pass");
    const Guid list = inner.Add("Test.PassArray");
    const Guid read = inner.Add("Test.ReadPlace");
    scene.SetPinIn(inner.graph, read, "Item", Span<const double>(&bone, 1),
                   Span<const StringView>(&hand, 1));
    const Guid reroute = inner.Add(nodegraph::RerouteNodeTypeName);
    inner.Connect(inner.entry, "Run", place, "Execute");
    inner.Connect(place, "Then", inner.exit, "Done");
    inner.Connect(inner.entry, "Whole", pass, "Value");
    inner.Connect(pass, "Result", inner.exit, "Any");
    inner.Connect(inner.entry, "List", list, "Values");
    inner.Connect(list, "Results", inner.exit, "Items");
    inner.Connect(inner.entry, "Height", place, "Place.Y");
    inner.Connect(read, "Place.Y", reroute, "In");
    inner.Connect(reroute, "Out", inner.exit, "Up");
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    scene.Connect(scene.lineNode, scene.linePin, owner, "Run");
    scene.From(owner, "Done");
    const Guid source = scene.Add("Test.Source");
    scene.Connect(source, "Int", owner, "Height");
    const Guid value = scene.Add("Test.Add");
    scene.SetNumber(value, "A", 8.0);
    scene.Connect(value, "Result", owner, "Whole");
    const double numbers[] = {4.0, 5.0};
    scene.SetPin(owner, "List", numbers);
    scene.Connect(owner, "Items", scene.Set("log", RigValueType::Float, true), "Value");
    scene.Log(owner, "Any");
    scene.Log(owner, "Up");
    REQUIRE(scene.Start() && scene.Logs(4.0, 5.0, 8.0, 0.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToFunction(MainGraphId, owner));
    const ControlRigFunctionNodes made = conversion.Function();
    REQUIRE(made.isValid);
    CHECK(PinNames<InputProperties>(scene, made.input->id, "inputs").View() == "Whole,List,Height");
    CHECK(scene.Start() && scene.Logs(4.0, 5.0, 8.0, 0.0));
}

// 나가는 실행이 없어도 출력이 있으면 줄의 끝에서 정한다. 갈라지는 노드에서는 Completed가 끝이다.
TEST(ControlRigToFunction_EndsTheLine) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    Inner inner(scene, 1);
    inner.Input("Run", "Execution");
    inner.Output("Sum", "Float");
    const Guid branch = inner.Add(ControlRigBranchNodeKey);
    const Guid echo = inner.Add("Test.Echo");
    inner.Connect(inner.entry, "Run", branch, "Execute");
    inner.Connect(branch, "Completed", echo, "Execute");
    inner.SetNumber(echo, "Value", 3.0);
    inner.Connect(echo, "Result", inner.exit, "Sum");
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    const Guid sequence = scene.Step(ControlRigSequenceNodeKey);
    scene.Connect(sequence, "Then0", owner, "Run");
    scene.From(sequence, "Then1");
    scene.Log(owner, "Sum");
    REQUIRE(scene.Start() && scene.Logs(3.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToFunction(MainGraphId, owner));
    CHECK(scene.Start() && scene.Logs(3.0));
}

// 실행이 그대로 지나는 그래프, 접힌 그래프 안의 접힌 그래프, 함수 안의 접힌 그래프도 된다. 바꾼
// 함수를 품은 접은 노드도 다시 바꿀 수 있다.
TEST(ControlRigToFunction_NestedGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph reach(scene, 1);
    reach.Input(1);
    reach.Output(2);
    Inner outer(scene, 1);
    outer.Input("Run", "Execution");
    outer.Input("Amount", "Float");
    outer.Output("Done", "Execution");
    outer.Output("Sum", "Float");
    Inner nested(scene, 2);
    nested.Input("Run", "Execution");
    nested.Input("Amount", "Float");
    nested.Output("Done", "Execution");
    nested.Output("Sum", "Float");
    const Guid echo = nested.Add("Test.Echo");
    nested.Connect(nested.entry, "Run", echo, "Execute");
    nested.Connect(echo, "Then", nested.exit, "Done");
    nested.Connect(nested.entry, "Amount", echo, "Value");
    nested.Connect(echo, "Result", nested.exit, "Sum");
    const Guid nestedOwner = nested.Close(outer.graph);
    const Guid outerGraph = outer.graph.id;
    outer.Connect(outer.entry, "Run", nestedOwner, "Run");
    outer.Connect(nestedOwner, "Done", outer.exit, "Done");
    outer.Connect(outer.entry, "Amount", nestedOwner, "Amount");
    outer.Connect(nestedOwner, "Sum", outer.exit, "Sum");
    const Guid outerOwner = outer.Close(reach.graph);
    reach.Connect(reach.entry, "Then", outerOwner, "Run");
    reach.Connect(reach.entry, PinKey(1), outerOwner, "Amount");
    reach.From(outerOwner, "Done");
    reach.Return(2, outerOwner, "Sum");
    reach.Store();
    Store(scene, outer);
    Store(scene, nested);
    const Guid call = scene.Call(1);
    scene.SetNumber(call, PinKey(1), 6.0);
    scene.Log(call, PinKey(2));
    REQUIRE(scene.Start() && scene.Logs(6.0));
    for (const bool isInnerFirst : {true, false}) {
        Conversion conversion(scene);
        const Array<uint8> before = conversion.edit.Bytes();
        if (isInnerFirst) {
            REQUIRE(conversion.ToFunction(outerGraph, nestedOwner));
            CHECK(scene.Start() && scene.Logs(6.0));
            CHECK(conversion.edit.Undo());
        } else {
            REQUIRE(conversion.ToFunction(FunctionId(1), outerOwner));
            CHECK(scene.Start() && scene.Logs(6.0));
            REQUIRE(conversion.ToFunction(conversion.result.graph, nestedOwner));
            CHECK(scene.document.graphs.Size() == 4);
            CHECK(scene.Start() && scene.Logs(6.0));
            continue;
        }

        CHECK(EditScene::IsSame(conversion.edit.Bytes(), before));
    }
}

// 뜻이 달라지는 것은 까닭과 자리를 알리고 바꾸지 않는다.
TEST(ControlRigToFunction_RefusesExecution) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Shape : uint8 {
        TwoInputs,
        TwoOutputs,
        InsideBranch,
        InsideSequence,
        Break,
        BreakInside
    };

    for (const Shape shape : {Shape::TwoInputs, Shape::TwoOutputs, Shape::InsideBranch,
                              Shape::InsideSequence, Shape::Break, Shape::BreakInside}) {
        CompileScene scene(env);
        Inner inner(scene, 1);
        inner.Input("Run", "Execution");
        inner.Input("Other", "Execution");
        inner.Output("Done", "Execution");
        inner.Output("Second", "Execution");
        const Guid loop = scene.Step(ControlRigForLoopNodeKey);
        Guid at = inner.exit;
        StringView pin = "Done";
        Problem problem = Problem::ExecutionLeavesEarly;
        const Guid echo = inner.Add("Test.Echo");
        if (shape == Shape::TwoInputs) {
            inner.Connect(inner.entry, "Run", echo, "Execute");
            inner.Connect(inner.entry, "Other", inner.exit, "Done");
            at = inner.entry;
            pin = "Other";
            problem = Problem::ManyExecutionInputs;
        } else if (shape == Shape::TwoOutputs || shape == Shape::InsideBranch) {
            const Guid branch = inner.Add(ControlRigBranchNodeKey);
            inner.Connect(inner.entry, "Run", branch, "Execute");
            inner.Connect(branch, "True", inner.exit, "Done");
            if (shape == Shape::TwoOutputs) {
                inner.Connect(branch, "Completed", inner.exit, "Second");
                pin = "Second";
                problem = Problem::ManyExecutionOutputs;
            }
        } else if (shape == Shape::InsideSequence) {
            const Array<uint8> two = env.PinCount(2);
            const Guid sequence = scene.AddTo(inner.graph, ControlRigSequenceNodeKey, two);
            inner.Connect(inner.entry, "Run", sequence, "Execute");
            inner.Connect(sequence, "Then0", inner.exit, "Done");
        } else {
            const Guid leave = inner.Add(ControlRigBreakNodeKey);
            if (shape == Shape::BreakInside) {
                const Guid own = inner.Add(ControlRigForLoopNodeKey);
                inner.Connect(inner.entry, "Run", own, "Execute");
                inner.Connect(own, "Body", echo, "Execute");
                inner.Connect(echo, "Then", leave, "Execute");
            } else {
                inner.Connect(inner.entry, "Run", echo, "Execute");
                inner.Connect(echo, "Then", leave, "Execute");
            }

            at = leave;
            pin = StringView();
            problem = Problem::LoopIsOutside;
        }

        const Guid owner = inner.Close(scene.Main());
        Store(scene, inner);
        scene.Connect(loop, "Body", owner, "Run");
        (void)scene.Compile();
        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        CHECK(shape == Shape::BreakInside
                  ? conversion.ToFunction(MainGraphId, owner)
                  : conversion.Refuses(MainGraphId, owner, problem, at, pin));
    }
}

TEST(ControlRigToFunction_RefusesContents) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Shape : uint8 {
        Event,
        Local,
        AnyType,
        EndsInside,
        Orphan
    };

    for (const Shape shape :
         {Shape::Event, Shape::Local, Shape::AnyType, Shape::EndsInside, Shape::Orphan}) {
        CompileScene scene(env);
        FunctionGraph reach(scene, 1);
        reach.Local("held", RigValueType::Float);
        Inner inner(scene, 1);
        Inner nested(scene, 2);
        inner.Input("Run", "Execution");
        inner.Output("Sum", "Float");
        Guid at;
        StringView pin;
        Problem problem = Problem::HasEvent;
        const bool isLocal = shape == Shape::Local;
        if (shape == Shape::Event) {
            // 더 안쪽의 이벤트도 찾는다.
            at = nested.Add(ControlRigBackwardNodeKey);
        } else if (isLocal) {
            at = reach.GetLocal("held");
            CHECK(inner.graph.nodes.TryPushBack(Move(reach.graph.nodes[2])));
            CHECK(reach.graph.nodes.TryRemoveAt(2));
            problem = Problem::UsesLocalVariable;
        } else if (shape == Shape::AnyType) {
            const Guid choose = inner.Add(ControlRigIfNodeKey);
            inner.Connect(choose, "Result", inner.exit, "Sum");
            at = inner.exit;
            pin = "Sum";
            problem = Problem::TypeUnknown;
        } else if (shape == Shape::EndsInside) {
            nested.Input("Run", "Execution");
            at = nested.Add("Test.Echo");
            nested.Connect(nested.entry, "Run", at, "Execute");
            nested.Output("Sum", "Float");
            nested.Connect(at, "Result", nested.exit, "Sum");
            pin = "Then";
            problem = Problem::ExecutionEndsInside;
        } else {
            nodegraph::RetainedPin orphan(env.allocator);
            orphan.key = env.N("Gone");
            const double value = 1.0;
            auto record =
                WriteControlRigValueRecord(Span<const double>(&value, 1), {}, env.allocator);
            CHECK(record && orphan.value.bytes.TryAppend(record.Value().View()));
            CHECK(
                GraphScene::NodeIn(inner.graph, inner.exit).retainedPins.TryPushBack(Move(orphan)));
            at = inner.exit;
            pin = "Gone";
            problem = Problem::HasOrphanedPin;
        }

        const Guid nestedOwner = nested.Close(inner.graph);
        if (shape == Shape::EndsInside) {
            inner.Connect(inner.entry, "Run", nestedOwner, "Run");
            inner.Connect(nestedOwner, "Sum", inner.exit, "Sum");
        }

        const Guid owner = inner.Close(isLocal ? reach.graph : scene.Main());
        reach.Store();
        Store(scene, inner);
        Store(scene, nested);
        (void)scene.Compile();
        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        CHECK(conversion.Refuses(isLocal ? FunctionId(1) : MainGraphId, owner, problem, at, pin));
        CHECK(!conversion.Refuses(MainGraphId, at, problem, at));
    }
}

// 주석과 자리도 옮긴다. 부르는 노드는 접은 노드의 자리에 온다.
TEST(ControlRigToFunction_KeepsTheLayout) {
    ToolsEnv env;
    REQUIRE(env.ready);
    StepScene step(env);
    REQUIRE(step.scene.Start());
    Conversion conversion(step.scene);
    nodegraph::GraphCommandList place(env.allocator);
    nodegraph::NodeLayout at(env.allocator);
    at.position = Vec2(300.0f, 40.0f);
    CHECK(place.SetLayout(MainGraphId, step.owner, at));
    at.position = Vec2(-90.0f, 10.0f);
    CHECK(place.SetLayout(step.graph, step.inner.entry, at));
    at.position = Vec2(120.0f, 70.0f);
    CHECK(place.SetLayout(step.graph, step.echo, at));
    nodegraph::CommentBox comment(env.allocator);
    comment.id = Guid{1, 77};
    CHECK(comment.text.TryAssign("Lift the hand"));
    CHECK(place.AddComment(step.graph, comment));
    REQUIRE(conversion.edit.Execute(place));
    REQUIRE(conversion.ToFunction(MainGraphId, step.owner));
    const Guid input = conversion.Function().input->id;
    uint32 found = 0;
    for (const nodegraph::GraphLayout& graph : conversion.edit.layout.graphs) {
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            const float x = node.position.x;
            found += (node.node == conversion.result.node && x == 300.0f) ||
                             (node.node == input && x == -90.0f) ||
                             (node.node == step.echo && x == 120.0f)
                         ? 1
                         : 0;
        }

        const bool isFunction = graph.graph == conversion.result.graph;
        CHECK(graph.comments.Size() == (isFunction ? 1 : 0));
        CHECK(!isFunction || (graph.title.View() == "Function" &&
                              graph.comments[0].text.View() == "Lift the hand"));
    }

    CHECK(found == 3);
}

TEST(ControlRigToFunction_AllocationFailures) {
    ToolsEnv env;
    REQUIRE(env.ready);
    StepScene step(env);
    step.scene.SetNumber(step.owner, "In1", 2.0);
    REQUIRE(step.scene.Start());
    EditScene edit(step.scene);
    test::NFailAllocator failing(env.allocator);
    const auto build = [&](nodegraph::GraphCommandList& list) noexcept {
        nodegraph::SeededGraphIdSource ids(TestIdSeed, TestAssetId);
        return BuildCollapsedToFunctionCommands(edit.mutator.View(), &edit.layout, env.Catalog(),
                                                MainGraphId, step.owner, "", ids, list);
    };
    failing.DisableFailure();
    nodegraph::GraphCommandList commands(failing);
    REQUIRE(build(commands));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 50);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        nodegraph::GraphCommandList list(failing);
        failing.FailOnAttempt(attempt);
        const auto made = build(list);
        failing.DisableFailure();
        CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(edit.Execute(commands));
}

} // namespace rocks::rig_tools_test
