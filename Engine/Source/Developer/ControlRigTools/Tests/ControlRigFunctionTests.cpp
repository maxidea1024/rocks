#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <Base/InitializerList.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 함수를 부른 결과를 시험한다(Docs/Design/ControlRig 16.3–16.6절). 틀린 문서는
// ControlRigFunctionDiagnosticTests.cpp에, 다른 rig의 함수는 ControlRigFunctionAssetTests.cpp에
// 있다.
namespace rocks::rig_tools_test {

namespace {

constexpr double One = 1.0;

Span<const double> OneNumber(const double& value) noexcept {
    return Span<const double>(&value, 1);
}

} // namespace

// 부르는 자리마다, 반복의 차례마다 노드의 상태가 따로다.
TEST(ControlRigFunction_EveryCallHasItsOwnState) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph counter(scene, 1);
    counter.Output(11);
    const Guid count = counter.Step("Test.Count");
    counter.Return(11, count, "Count");
    counter.Store();
    // 안쪽에서 두 번 부른 것도 저마다다.
    FunctionGraph twice(scene, 2);
    twice.Output(11);
    twice.Join(twice.Call(1));
    const Guid second = twice.Join(twice.Call(1));
    twice.Return(11, second, PinKey(11));
    twice.Store();

    scene.Log(scene.Call(1), PinKey(11));
    scene.Log(scene.Call(2), PinKey(11));
    const Guid loop = scene.Join(scene.Add(ControlRigForLoopNodeKey), "Body");
    scene.SetNumber(loop, "Count", 2.0);
    scene.Log(scene.Call(1), PinKey(11));
    scene.From(loop, "Completed");
    scene.Log(scene.Call(1), PinKey(11));
    REQUIRE(scene.Start());
    CHECK(scene.CountNodes("Test.Count") == 5);
    CHECK(scene.Logs(1.0, 1.0, 1.0, 1.0, 1.0));
    CHECK(scene.Logs(2.0, 2.0, 2.0, 2.0, 2.0));
}

// 입력은 부를 때의 값이다. 함수가 그 변수를 고쳐도 그대로다.
TEST(ControlRigFunction_InputsKeepTheValueOfTheCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("v", RigValueType::Float, false, OneNumber(One));
    const double place[] = {1.0, 2.0, 3.0};
    scene.AddVariable("place", RigValueType::Vec3, false, place);
    FunctionGraph direct(scene, 1);
    direct.Input(1);
    direct.SetNumber(direct.Set("v"), "Value", 5.0);
    direct.Log(direct.entry, PinKey(1));
    direct.Log(direct.Get("v"), "Value");
    direct.Store();
    // 변수를 제자리에서 고친 노드의 출력도 자리는 변수다.
    FunctionGraph modified(scene, 2);
    modified.Input(1, RigValueType::Vec3);
    const Guid again = modified.Step("Test.Pair");
    modified.Connect(modified.Get("place", RigValueType::Vec3), "Value", again, "First");
    modified.Log(modified.entry, PinKey(1, 'Z'));
    modified.Store();

    const Guid first = scene.Call(1);
    scene.Connect(scene.Get("v", RigValueType::Float), "Value", first, PinKey(1));
    const Guid pair = scene.Step("Test.Pair");
    scene.Connect(scene.Get("place", RigValueType::Vec3), "Value", pair, "First");
    scene.Connect(pair, "First.Out", scene.Call(2), PinKey(1));
    scene.Log(scene.Get("place", RigValueType::Vec3), "Value.Z");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 5.0, 13.0, 23.0));
}

// 출력은 Function Output에 닿은 때의 값이다. 뒤에 변수가 바뀌어도 그대로다.
TEST(ControlRigFunction_OutputsKeepTheValueOfTheReturn) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("v", RigValueType::Float, false, OneNumber(One));
    FunctionGraph read(scene, 1);
    read.Output(11);
    // Function Output 뒤에 남은 줄은 이어서 돈다.
    const Guid sequence = read.Join(read.Add(ControlRigSequenceNodeKey), "Then0");
    read.Return(11, read.Get("v"), "Value");
    read.From(sequence, "Then1");
    read.SetNumber(read.Set("v"), "Value", 8.0);
    read.Store();
    FunctionGraph pure(scene, 2, true);
    pure.Output(11);
    pure.Connect(pure.Get("v"), "Value", pure.exit, PinKey(11));
    pure.Store();

    const Guid call = scene.Call(1);
    const Guid value = scene.AddCall(2);
    scene.Log(value, PinKey(11));
    scene.SetTo("v", 9.0);
    scene.Log(call, PinKey(11));
    // 값 함수는 처음 쓰일 때 읽은 것을 그 블록에서 다시 쓴다.
    scene.Log(value, PinKey(11));
    scene.Log(scene.Get("v", RigValueType::Float), "Value");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(8.0, 1.0, 8.0, 9.0));
}

// 돌지 않은 부르기의 출력은 기본값이다. 그것을 되돌려도 입력으로 준 값은 지워지지 않는다.
TEST(ControlRigFunction_ACallThatDoesNotRunGivesTheDefault) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("run", RigValueType::Bool);
    FunctionGraph same(scene, 1);
    same.Input(1);
    same.Output(11);
    same.Return(11, same.entry, PinKey(1));
    same.Store();
    const Guid echo = scene.Step("Test.Echo");
    scene.SetNumber(echo, "Value", 7.0);
    const Guid branch = scene.Join(scene.Add(ControlRigBranchNodeKey), "True");
    scene.Connect(scene.Get("run", RigValueType::Bool), "Value", branch, "Condition");
    const Guid call = scene.Call(1);
    scene.Connect(echo, "Result", call, PinKey(1));
    scene.From(branch, "Completed");
    scene.Log(call, PinKey(11));
    scene.Log(echo, "Result");
    REQUIRE(scene.Start(1));
    CHECK(scene.Logs(0.0, 7.0));
    scene.Variable("run").Get<bool>() = true;
    CHECK(scene.Logs(7.0, 7.0));
    scene.Variable("run").Get<bool>() = false;
    CHECK(scene.Logs(0.0, 7.0));
}

// 갈래의 한쪽에만 Function Output이 있으면, 닿지 않은 부름의 출력은 앞의 값이 아니라 기본값이다.
TEST(ControlRigFunction_AReturnInABranchMayNotRun) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph choose(scene, 1);
    choose.Input(1, RigValueType::Bool);
    choose.Output(11);
    const Guid branch = choose.Join(choose.Add(ControlRigBranchNodeKey), "True");
    choose.Connect(choose.entry, PinKey(1), branch, "Condition");
    choose.SetNumber(choose.exit, PinKey(11), 3.0);
    choose.Return();
    const Guid exit = choose.exit;
    choose.Store();
    // 반복의 차례가 짝수면 참이다. 같은 부르는 노드가 앞 차례의 값을 남기지 않는지 본다.
    const Guid loop = scene.Join(scene.Add(ControlRigForLoopNodeKey), "Body");
    scene.SetNumber(loop, "Count", 3.0);
    const Guid less = scene.Add("Test.Less");
    scene.Connect(loop, "Index", less, "A");
    scene.SetNumber(less, "B", 1.0);
    const Guid call = scene.Call(1);
    scene.Connect(less, "Result", call, PinKey(1));
    scene.Log(call, PinKey(11));
    scene.From(loop, "Completed");
    const Guid never = scene.Call(1);
    scene.Log(never, PinKey(11));
    REQUIRE(scene.Start(1));
    CHECK(scene.Has(Code::ValueMaybeMissing, exit));
    CHECK(scene.diagnostics.items[0].graph == FunctionId(1));
    CHECK(scene.Logs(3.0, 0.0, 0.0, 0.0));
}

// 반복 안의 Function Output은 마지막으로 닿은 때의 값을 남긴다.
TEST(ControlRigFunction_AReturnInALoopKeepsTheLastValue) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph last(scene, 1);
    last.Input(1, RigValueType::Int);
    last.Output(11);
    const Guid loop = last.Join(last.Add(ControlRigForLoopNodeKey), "Body");
    last.Connect(last.entry, PinKey(1), loop, "Count");
    last.Return(11, loop, "Index");
    last.Store();
    for (const double count : {4.0, 0.0, 2.0}) {
        const Guid call = scene.Call(1);
        scene.SetNumber(call, PinKey(1), count);
        scene.Log(call, PinKey(11));
    }

    REQUIRE(scene.Start(1));
    CHECK(scene.Logs(3.0, 0.0, 1.0));
}

// 지역 변수는 부를 때마다 처음 값이고, 게임의 변수가 아니다.
TEST(ControlRigFunction_LocalsStartOverAtEveryCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    // 이름이 같은 rig의 변수와 섞이지 않는다.
    const double ten = 10.0;
    scene.AddVariable("n", RigValueType::Float, false, OneNumber(ten));
    FunctionGraph grow(scene, 1);
    const double start[] = {1.0, 2.0};
    grow.Local("n", RigValueType::Float, false, OneNumber(start[1]));
    grow.Local("list", RigValueType::Float, true, start);
    grow.Local("unused", RigValueType::Transform);
    grow.Input(1, RigValueType::Bool);
    grow.Output(11);
    const Guid add = grow.Add("Test.Add");
    grow.Connect(grow.GetLocal("n"), "Value", add, "A");
    grow.Connect(grow.Get("n"), "Value", add, "B");
    grow.Connect(add, "Result", grow.Set("n", true), "Value");
    // 갈래 안에서 배열을 고치고 밖에서 읽는다.
    const Guid branch = grow.Join(grow.Add(ControlRigBranchNodeKey), "True");
    grow.Connect(grow.entry, PinKey(1), branch, "Condition");
    const Guid append = grow.Step("Test.Append");
    grow.Connect(grow.GetLocal("list", RigValueType::Float, true), "Value", append, "Values");
    grow.SetNumber(append, "Value", 3.0);
    grow.From(branch, "Completed");
    const Guid each = grow.Join(grow.Add(ControlRigForEachNodeKey), "Body");
    grow.Connect(grow.GetLocal("list", RigValueType::Float, true), "Value", each, "Array");
    grow.Log(each, "Element");
    grow.From(each, "Completed");
    grow.Return(11, grow.GetLocal("n"), "Value");
    grow.Store();
    for (const bool isGrown : {true, false, true}) {
        const Guid call = scene.Call(1);
        scene.SetNumber(call, PinKey(1), isGrown ? 1.0 : 0.0);
        scene.Log(call, PinKey(11));
    }

    REQUIRE(scene.Start());
    for (uint32 turn = 0; turn < 2; ++turn) {
        CHECK(scene.Logs(1.0, 2.0, 3.0, 12.0, 1.0, 2.0, 12.0, 1.0, 2.0, 3.0, 12.0));
    }

    CHECK(scene.Variable("n").Get<double>() == 10.0);
    CHECK(scene.program->FindVariable(env.N("list")) == RigProgram::NoIndex);
    CHECK(scene.program->FindVariable(env.N("unused")) == RigProgram::NoIndex);
}

// 지역 변수를 고치는 규칙은 rig의 변수와 같다: 제자리에서 고치기, 성분을 함께 이은 것, 자기 성분을
// 읽는 대입.
TEST(ControlRigFunction_LocalsFollowTheRulesOfVariables) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const double place[] = {1.0, 2.0, 3.0};
    double expected[5] = {};
    for (const bool isLocal : {false, true}) {
        CompileScene scene(env);
        scene.AddVariable("p", RigValueType::Vec3, false, place);
        FunctionGraph edit(scene, 1);
        edit.Local("p", RigValueType::Vec3, false, place);
        const auto get = [&]() noexcept {
            return isLocal ? edit.GetLocal("p", RigValueType::Vec3)
                           : edit.Get("p", RigValueType::Vec3);
        };
        const auto log = [&](StringView pin) noexcept { edit.Log(get(), pin); };
        const Guid pair = edit.Step("Test.Pair");
        edit.Connect(get(), "Value", pair, "First");
        edit.Connect(get(), "Value", pair, "Second");
        log("Value.Z");
        // X와 Y를 바꾼다.
        const Guid swap = edit.Set("p", isLocal, RigValueType::Vec3);
        edit.Connect(get(), "Value", swap, "Value");
        edit.Connect(get(), "Value.Y", swap, "Value.X");
        edit.Connect(get(), "Value.X", swap, "Value.Y");
        log("Value.X");
        log("Value.Y");
        const Guid mixed = edit.Step("Test.Pair");
        edit.Connect(get(), "Value", mixed, "First");
        edit.Connect(get(), "Value.X", mixed, "First.Z");
        log("Value.Z");
        edit.Log(mixed, "First.Out.Z");
        edit.Store();
        (void)scene.Call(1);
        REQUIRE(scene.Start());
        (void)scene.Run();
        const Span<const double> found = scene.Variable("log").Values<double>();
        REQUIRE(found.Size() == 5);
        CHECK(found[1] == 2.0 && found[2] == 1.0);
        for (usize index = 0; index < found.Size(); ++index) {
            CHECK(!isLocal || expected[index] == found[index]);
            expected[index] = found[index];
        }
    }
}

// 값 함수는 값 노드 하나처럼 한 블록에서 한 번 계산한다. 쓰지 않는 출력은 계산하지 않는다.
TEST(ControlRigFunction_PureFunctionsAreValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph pure(scene, 1, true);
    pure.Input(1);
    // 함수가 읽지 않는 입력도 부르는 쪽이 이었으면 계산한다.
    pure.Input(2);
    for (uint64 pin = 1; pin <= 3; ++pin) {
        pure.Output(10 + pin);
    }

    const double four = 4.0;
    pure.Local("start", RigValueType::Float, false, OneNumber(four));
    const Guid probe = pure.Add("Test.Probe");
    pure.Connect(pure.entry, PinKey(1), probe, "Value");
    const Guid add = pure.Add("Test.Add");
    pure.Connect(probe, "Result", add, "A");
    pure.Connect(pure.GetLocal("start"), "Value", add, "B");
    pure.Connect(probe, "Result", pure.exit, PinKey(11));
    pure.Connect(add, "Result", pure.exit, PinKey(12));
    const Guid unread = pure.Add("Test.Probe");
    pure.Connect(unread, "Result", pure.exit, PinKey(13));
    pure.Store();

    const Guid call = scene.AddCall(1);
    scene.SetNumber(call, PinKey(1), 2.0);
    scene.Connect(scene.Add("Test.Probe"), "Result", call, PinKey(2));
    scene.Log(call, PinKey(11));
    scene.Log(call, PinKey(12));
    scene.Log(call, PinKey(11));
    REQUIRE(scene.Start());
    CHECK(scene.Run().failureCount == 2);
    CHECK(scene.TakeLog(2.0, 6.0, 2.0));
}

// 이은 입력은 부르는 자리에서 계산한다. 함수가 갈래 안에서만 쓰거나 쓰지 않아도 그렇다.
TEST(ControlRigFunction_InputsAreEvaluatedBeforeTheCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddBone("hand");
    FunctionGraph move(scene, 1);
    move.Input(1);
    move.Input(2);
    const Guid place = move.Step("Test.Place");
    const double bone = static_cast<double>(RigElementKind::Bone);
    const StringView hand = "hand";
    scene.SetPinIn(move.graph, place, "Item", OneNumber(bone), Span<const StringView>(&hand, 1));
    const double nine[] = {9.0, 0.0, 0.0};
    scene.SetPinIn(move.graph, place, "Place", nine);
    move.Log(move.entry, PinKey(1));
    move.Store();
    scene.MoveBone("hand", 1.0);
    const Guid call = scene.Call(1);
    scene.Connect(scene.ReadBone("hand"), "Place.X", call, PinKey(1));
    scene.Connect(scene.Add("Test.Probe"), "Result", call, PinKey(2));
    scene.Log(scene.ReadBone("hand"), "Place.X");
    REQUIRE(scene.Start());
    CHECK(scene.Run().failureCount == 1);
    CHECK(scene.TakeLog(1.0, 9.0));
}

// 적지도 잇지도 않은 핀은 함수가 정한 기본값이다.
TEST(ControlRigFunction_UnwrittenPinsUseTheDefaultOfTheFunction) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddBone("hand");
    FunctionGraph preset(scene, 1);
    const double six = 6.0;
    const double bone = static_cast<double>(RigElementKind::Bone);
    const StringView hand = "hand";
    const double list[] = {4.0, 5.0};
    preset.Input(1, RigValueType::Float, false, OneNumber(six));
    preset.Input(2, RigValueType::Element, false, OneNumber(bone),
                 Span<const StringView>(&hand, 1));
    preset.Input(3, RigValueType::Float, true, list);
    preset.Output(11, RigValueType::Float, false, OneNumber(six));
    preset.Output(12);
    const Guid place = preset.Step("Test.Place");
    preset.Connect(preset.entry, PinKey(2), place, "Item");
    preset.Connect(preset.entry, PinKey(1), place, "Place.X");
    const Guid each = preset.Join(preset.Add(ControlRigForEachNodeKey), "Body");
    preset.Connect(preset.entry, PinKey(3), each, "Array");
    preset.Log(each, "Element");
    preset.From(each, "Completed");
    preset.Return();
    preset.Store();
    const Guid first = scene.Call(1);
    scene.Log(first, PinKey(11));
    scene.Log(first, PinKey(12));
    scene.Log(scene.ReadBone("hand"), "Place.X");
    scene.SetNumber(scene.Call(1), PinKey(1), 2.0);
    scene.Log(scene.ReadBone("hand"), "Place.X");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(4.0, 5.0, 6.0, 0.0, 6.0, 4.0, 5.0, 2.0));
}

// 함수 안의 Break는 함수 안의 반복에서만 나간다.
TEST(ControlRigFunction_BreakLeavesOnlyTheLoopOfTheFunction) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph stop(scene, 1);
    const Guid inner = stop.Join(stop.Add(ControlRigForLoopNodeKey), "Body");
    stop.SetNumber(inner, "Count", 5.0);
    stop.Log(inner, "Index");
    stop.Step(ControlRigBreakNodeKey);
    stop.From(inner, "Completed");
    stop.SetNumber(stop.LogNode(), "Value", 9.0);
    stop.Store();
    const Guid outer = scene.Join(scene.Add(ControlRigForLoopNodeKey), "Body");
    scene.SetNumber(outer, "Count", 2.0);
    (void)scene.Call(1);
    scene.Log(outer, "Index");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0.0, 9.0, 0.0, 0.0, 9.0, 1.0));
}

// 할 일이 없는 함수, 출력이 없는 함수, 이벤트를 부르는 함수다.
TEST(ControlRigFunction_SmallFunctions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph empty(scene, 1);
    empty.Store();
    // Function Output은 출력이 없으면 없어도 된다.
    FunctionGraph open(scene, 2);
    open.SetNumber(open.LogNode(), "Value", 2.0);
    open.hasExit = false;
    open.Store();
    FunctionGraph event(scene, 3);
    event.Join(event.Add(ControlRigCallEventNodeKey, env.EventName("Other")));
    event.Store();
    (void)scene.Call(1);
    (void)scene.Call(2);
    (void)scene.Call(3);
    scene.From(scene.Add(ControlRigNamedEventNodeKey, env.EventName("Other")), "Then");
    scene.Log(5.0);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.0, 5.0));
}

// 접은 그래프 안에서 함수를 부르고, 함수 안에 접은 그래프를 둔다.
TEST(ControlRigFunction_WorksWithCollapsedGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Array<uint8> none(env.allocator);
    const auto collapse = [&](uint64 number, nodegraph::Graph& parent, Guid function,
                              Guid& owner) noexcept {
        const auto boundary = [&](StringView key, StringView type) noexcept {
            nodegraph::GraphBoundaryPin pin;
            pin.key = env.N(key);
            pin.type = env.N(type);
            pin.kind = type == "Execution" ? nodegraph::PinKind::Flow : nodegraph::PinKind::Data;
            return pin;
        };
        nodegraph::Graph inner(env.allocator);
        inner.id = Guid{0x5249474756414c55ull, number};
        inner.role = nodegraph::GraphRole::Collapsed;
        CHECK(inner.inputs.TryPushBack(boundary("Run", "Execution")));
        CHECK(inner.inputs.TryPushBack(boundary("Amount", "Float")));
        CHECK(inner.outputs.TryPushBack(boundary("Done", "Execution")));
        CHECK(inner.outputs.TryPushBack(boundary("Sum", "Float")));
        const Guid entry = scene.AddTo(inner, nodegraph::GraphInputNodeTypeName, none);
        const Guid exit = scene.AddTo(inner, nodegraph::GraphOutputNodeTypeName, none);
        Guid middle;
        if (function == Guid{}) {
            middle = scene.AddTo(inner, "Test.Echo", none);
            scene.ConnectIn(inner, entry, "Amount", middle, "Value");
            scene.ConnectIn(inner, middle, "Result", exit, "Sum");
        } else {
            middle = scene.AddTo(inner, ControlRigCallFunctionNodeKey,
                                 CallFunctionProperties(env, function));
            scene.ConnectIn(inner, entry, "Amount", middle, PinKey(1));
            scene.ConnectIn(inner, middle, PinKey(11), exit, "Sum");
        }

        scene.ConnectIn(inner, entry, "Run", middle, "Execute");
        scene.ConnectIn(inner, middle, "Then", exit, "Done");
        owner = scene.AddTo(parent, nodegraph::CollapsedNodeTypeName, none);
        inner.ownerNode = owner;
        return inner;
    };
    FunctionGraph outer(scene, 1);
    outer.Input(1);
    outer.Output(11);
    Guid owner;
    nodegraph::Graph echo = collapse(1, outer.graph, Guid{}, owner);
    outer.Connect(outer.lineNode, outer.linePin, owner, "Run");
    outer.Connect(outer.entry, PinKey(1), owner, "Amount");
    outer.From(owner, "Done");
    outer.Return(11, owner, "Sum");
    outer.Store();
    nodegraph::Graph calling = collapse(2, scene.Main(), FunctionId(1), owner);
    scene.Connect(scene.lineNode, scene.linePin, owner, "Run");
    scene.SetNumber(owner, "Amount", 5.0);
    scene.From(owner, "Done");
    scene.Log(owner, "Sum");
    CHECK(scene.document.graphs.TryPushBack(Move(echo)));
    CHECK(scene.document.graphs.TryPushBack(Move(calling)));
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5.0));
    // 소스 맵은 접힌 그래프의 자리와 부른 길을 함께 안다.
    REQUIRE(scene.map.calls.Size() == 1);
    CHECK(scene.map.calls[0].graph == (Guid{0x5249474756414c55ull, 2}));
    CHECK(scene.map.calls[0].call == ControlRigSourceNode::NoCall);
    REQUIRE(!scene.map.nodes.IsEmpty());
    CHECK(scene.map.nodes[0].graph == (Guid{0x5249474756414c55ull, 1}));
    CHECK(scene.map.nodes[0].call == 0);
}

// 소스 맵은 같은 함수를 두 번 불러도 어느 부름인지 가린다.
TEST(ControlRigFunction_TheSourceMapKnowsTheCalls) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph counter(scene, 1);
    const Guid count = counter.Step("Test.Count");
    counter.Store();
    FunctionGraph outer(scene, 2);
    const Guid inner = outer.Join(outer.Call(1));
    outer.Store();
    const Guid direct = scene.Call(1);
    const Guid nested = scene.Call(2);
    REQUIRE(scene.Start());
    const Span<const ControlRigSourceNode> calls = scene.map.calls.View();
    REQUIRE(scene.map.nodes.Size() == 2 && calls.Size() == 3);
    const ControlRigSourceNode& first = scene.map.nodes[0];
    const ControlRigSourceNode& second = scene.map.nodes[1];
    CHECK(first.node == count && first.graph == FunctionId(1) && first.asset == Guid{});
    CHECK(second.node == count && second.graph == FunctionId(1));
    REQUIRE(first.call < 3 && second.call < 3);
    CHECK(calls[first.call] == (ControlRigSourceNode{MainGraphId, direct}));
    CHECK(calls[second.call].node == inner && calls[second.call].graph == FunctionId(2));
    REQUIRE(calls[second.call].call < 3);
    CHECK(calls[calls[second.call].call] == (ControlRigSourceNode{MainGraphId, nested}));
}

} // namespace rocks::rig_tools_test
