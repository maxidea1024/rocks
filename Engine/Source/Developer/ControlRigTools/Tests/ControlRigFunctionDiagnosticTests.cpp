#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>

// 틀린 함수의 진단과 함수의 핀을 바꾼 결과를 시험한다(Docs/Design/ControlRig 16.2, 16.5절).
namespace rocks::rig_tools_test {

namespace {

Span<const double> Single(const double& value) noexcept {
    return Span<const double>(&value, 1);
}

// 그래프가 number인 함수에 난 진단 하나로 실패하는지다.
bool FailsInside(CompileScene& scene, uint64 number, Code code, Guid node,
                 StringView pin = {}) noexcept {
    return scene.FailsWith(code, node, pin) &&
           scene.diagnostics.items[0].graph == FunctionId(number);
}

void RemoveFunction(CompileScene& scene, uint64 number) noexcept {
    for (usize index = 0; index < scene.document.graphs.Size(); ++index) {
        if (scene.document.graphs[index].id == FunctionId(number)) {
            CHECK(scene.document.graphs.TryRemoveAt(index));
            return;
        }
    }

    CHECK(false);
}

} // namespace

TEST(ControlRigFunction_ReportsAMissingOrBrokenFunction) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        const Guid call = scene.Call(1);
        CHECK(scene.FailsWith(Code::FunctionMissing, call));
        // 접힌 그래프나 주 그래프의 id는 함수가 아니다.
        const Guid main = scene.Join(
            scene.Add(ControlRigCallFunctionNodeKey, CallFunctionProperties(env, MainGraphId)));
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        CHECK(scene.Has(Code::FunctionMissing, call) && scene.Has(Code::FunctionMissing, main));
    }

    {
        CompileScene scene(env);
        FunctionGraph two(scene, 1);
        (void)two.Add(ControlRigFunctionOutputNodeKey);
        two.Store();
        CHECK(scene.FailsWith(Code::FunctionInvalid, scene.Call(1)));
    }

    {
        // 틀린 노드의 진단은 몇 번을 불러도 그 노드에 하나다.
        CompileScene scene(env);
        FunctionGraph broken(scene, 1);
        const Guid missing = broken.Add("Test.Missing");
        broken.Join(missing);
        broken.Store();
        (void)scene.Call(1);
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::UnknownNodeType, missing));
    }

    {
        CompileScene scene(env);
        FunctionGraph event(scene, 1);
        const Guid forward = event.Add(ControlRigForwardNodeKey);
        event.Store();
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::FunctionInvalid, forward));
    }

    {
        CompileScene scene(env);
        FunctionGraph mixed(scene, 1);
        mixed.isExitDifferent = true;
        mixed.Store();
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::FunctionInvalid, mixed.exit));
    }

    {
        // 함수의 노드는 함수 밖에서 뜻이 없다.
        CompileScene scene(env);
        const Guid output = scene.Join(scene.Add(ControlRigFunctionOutputNodeKey));
        CHECK(scene.FailsWith(Code::FunctionInvalid, output));
    }
}

// 닿지 않는 호출은 틀려도 컴파일을 막지 않는다. 부르지 않는 함수의 잘못은 경고다.
TEST(ControlRigFunction_UnreachedMistakesDoNotStopTheRig) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph broken(scene, 1);
    const Guid missing = broken.Join(broken.Add("Test.Missing"));
    broken.Store();
    const Guid loose = scene.AddCall(7);
    scene.Log(2.0);
    REQUIRE(scene.Start(2));
    CHECK(scene.Has(Code::NodeNotExecuted, loose));
    CHECK(scene.Has(Code::UnknownNodeType, missing));
    CHECK(scene.Logs(2.0));
}

TEST(ControlRigFunction_ReportsAFunctionThatRunsItself) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        FunctionGraph self(scene, 1);
        const Guid again = self.Join(self.Call(1));
        self.Store();
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::FunctionCycle, again));
    }

    {
        CompileScene scene(env);
        FunctionGraph first(scene, 1);
        first.Join(first.Call(2));
        first.Store();
        FunctionGraph second(scene, 2);
        const Guid back = second.Join(second.Call(1));
        second.Store();
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 2, Code::FunctionCycle, back));
    }

    {
        // 부르는 노드의 출력을 자기 입력에 이으면 함수가 읽지 않아도 순환이다.
        CompileScene scene(env);
        FunctionGraph pure(scene, 1, true);
        pure.Input(1);
        pure.Output(11);
        pure.Store();
        const Guid call = scene.AddCall(1);
        scene.Connect(call, PinKey(11), call, PinKey(1));
        scene.Log(call, PinKey(11));
        CHECK(scene.FailsWith(Code::Cycle, call));
    }
}

// 부르는 깊이는 32까지다. 노드의 합도 막는다.
TEST(ControlRigFunction_LimitsDepthAndSize) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const uint64 depth : {32ull, 33ull}) {
        CompileScene scene(env);
        for (uint64 number = 1; number <= depth; ++number) {
            FunctionGraph next(scene, number);
            if (number < depth) {
                next.Join(next.Call(number + 1));
            } else {
                next.SetNumber(next.LogNode(), "Value", 1.0);
            }

            next.Store();
        }

        (void)scene.Call(1);
        if (depth == 32) {
            REQUIRE(scene.Start());
            CHECK(scene.Logs(1.0));
            continue;
        }

        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::FunctionTooLarge));
        CHECK(scene.diagnostics.items[0].graph == FunctionId(32));
    }

    // 함수마다 다음 것을 네 번 부른다. 4의 9제곱은 한도를 넘는다.
    CompileScene scene(env);
    for (uint64 number = 1; number <= 9; ++number) {
        FunctionGraph next(scene, number);
        for (uint32 index = 0; number < 9 && index < 4; ++index) {
            next.Join(next.Call(number + 1));
        }

        next.Store();
    }

    (void)scene.Call(1);
    CHECK(scene.Compile() == ErrorCode::InvalidArgument);
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::FunctionTooLarge));
}

// 부르는 쪽의 반복은 함수 안의 Break에 보이지 않는다.
TEST(ControlRigFunction_BreakNeedsALoopInTheFunction) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const StringView key : {ControlRigBreakNodeKey, ControlRigContinueNodeKey}) {
        CompileScene scene(env);
        FunctionGraph leave(scene, 1);
        const Guid stop = leave.Step(key);
        leave.Store();
        (void)scene.Join(scene.Add(ControlRigForLoopNodeKey), "Body");
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::OutsideLoop, stop));
    }
}

// Function Output이 실행 줄에 없는데 출력을 읽으면 오류다. 읽지 않으면 괜찮다.
TEST(ControlRigFunction_ReadOutputsNeedTheReturn) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isRead : {true, false}) {
        CompileScene scene(env);
        FunctionGraph open(scene, 1);
        open.Output(11);
        open.Store();
        const Guid call = scene.Call(1);
        if (isRead) {
            scene.Log(call, PinKey(11));
            CHECK(scene.Compile() == ErrorCode::InvalidArgument);
            CHECK(scene.Has(Code::ValueNotReady, open.exit));
        } else {
            CHECK(scene.Compile() == ErrorCode::None);
        }
    }
}

TEST(ControlRigFunction_ReportsWrongLocals) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        FunctionGraph twice(scene, 1);
        twice.Local("n", RigValueType::Float);
        twice.Local("n", RigValueType::Int);
        twice.Store();
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::DuplicateVariable, twice.entry, "n"));
    }

    {
        // rig의 변수가 있어도 지역 변수가 없으면 틀린 것이다.
        CompileScene scene(env);
        scene.AddVariable("n", RigValueType::Float);
        FunctionGraph unknown(scene, 1);
        const Guid set = unknown.Set("n", true);
        unknown.Store();
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::UnknownVariable, set));
    }

    {
        CompileScene scene(env);
        FunctionGraph typed(scene, 1);
        typed.Local("n", RigValueType::Vec3);
        const Guid set = typed.Set("n", true);
        typed.Store();
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::VariableTypeMismatch, set));
    }

    {
        // 처음 값의 수가 타입과 맞지 않는다.
        CompileScene scene(env);
        FunctionGraph sized(scene, 1);
        const double pair[] = {1.0, 2.0};
        sized.Local("n", RigValueType::Float, false, pair);
        sized.Store();
        (void)scene.Call(1);
        CHECK(FailsInside(scene, 1, Code::InvalidVariable, sized.entry, "n"));
    }

    {
        // 주 그래프에는 지역 변수가 없다.
        CompileScene scene(env);
        scene.AddVariable("n", RigValueType::Float);
        FunctionGraph properties(scene, 1);
        const Guid set = scene.Step(ControlRigSetVariableNodeKey,
                                    properties.VariableNode("n", RigValueType::Float, false, true));
        CHECK(scene.FailsWith(Code::UnknownVariable, set));
    }
}

// 컴파일러는 부르는 노드에 적힌 핀이 아니라 함수의 지금 핀을 쓴다. 다시 저장한 것과 바이트가 같다.
TEST(ControlRigFunction_UsesThePinsTheFunctionHasNow) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const auto store = [&](bool isNew) noexcept {
        FunctionGraph sum(scene, 1);
        const double preset = isNew ? 20.0 : 10.0;
        const double added = 100.0;
        sum.pinName = isNew ? "Renamed" : "Amount";
        sum.name = isNew ? "Sum" : "Reach";
        if (isNew) {
            // 새 입력이 앞에 온다. 차례가 바뀌어도 핀은 id로 견준다.
            sum.Input(3, RigValueType::Float, false, Single(added));
        }

        sum.Input(1);
        sum.Input(2, RigValueType::Float, false, Single(preset));
        sum.Output(11);
        const Guid first = sum.Add("Test.Add");
        sum.Connect(sum.entry, PinKey(1), first, "A");
        sum.Connect(sum.entry, PinKey(2), first, "B");
        const Guid second = sum.Add("Test.Add");
        sum.Connect(first, "Result", second, "A");
        if (isNew) {
            sum.Connect(sum.entry, PinKey(3), second, "B");
        }

        sum.Return(11, second, "Result");
        sum.Store();
    };
    store(false);
    const Guid call = scene.Call(1);
    scene.SetNumber(call, PinKey(1), 1.0);
    scene.Log(call, PinKey(11));
    RecordCalls(scene, RigAssetId, nullptr, true);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(11.0));
    RemoveFunction(scene, 1);
    store(true);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(121.0));
    const ContentHash stale = ContentHasher::Hash(scene.bytes.View());
    RecordCalls(scene, RigAssetId, nullptr, true);
    REQUIRE(scene.Start());
    CHECK(ContentHasher::Hash(scene.bytes.View()) == stale);
    CHECK(scene.Logs(121.0));
}

TEST(ControlRigFunction_ReportsPinsThatChanged) {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 없어진 핀에 적은 값은 버리고, 이은 것은 오류다.
    for (const bool isConnected : {false, true}) {
        CompileScene scene(env);
        FunctionGraph before(scene, 1);
        before.Input(1);
        before.Store();
        const Guid call = scene.Call(1);
        if (isConnected) {
            scene.Connect(scene.Add("Test.Probe"), "Result", call, PinKey(1));
        } else {
            scene.SetNumber(call, PinKey(1), 3.0);
        }

        RecordCalls(scene, RigAssetId, nullptr, true);
        REQUIRE(scene.Start());
        RemoveFunction(scene, 1);
        FunctionGraph(scene, 1).Store();
        if (isConnected) {
            CHECK(scene.FailsWith(Code::RetainedPinConnected, call, PinKey(1)));
        } else {
            CHECK(scene.Start());
        }
    }

    // 타입이 바뀐 핀에 적은 값은 수의 개수가 맞아도 쓰지 않는다.
    {
        CompileScene scene(env);
        FunctionGraph before(scene, 1);
        before.Input(1);
        before.Store();
        const Guid call = scene.Call(1);
        scene.SetNumber(call, PinKey(1), 3.0);
        RecordCalls(scene, RigAssetId, nullptr, true);
        RemoveFunction(scene, 1);
        FunctionGraph after(scene, 1);
        const double seven = 7.0;
        after.Input(1, RigValueType::Int, false, Single(seven));
        after.Log(after.entry, PinKey(1));
        after.Store();
        REQUIRE(scene.Start(1));
        CHECK(scene.Has(Code::FunctionPinChanged, call, PinKey(1)));
        CHECK(scene.Logs(7.0));
    }

    // 이은 것은 새 타입으로 검사한다.
    {
        CompileScene scene(env);
        FunctionGraph after(scene, 1);
        after.Input(1, RigValueType::Vec3);
        after.Store();
        const Guid call = scene.Call(1);
        const Guid less = scene.Add("Test.Less");
        scene.Connect(less, "Result", call, PinKey(1));
        CHECK(scene.FailsWith(Code::TypeMismatch, call, PinKey(1)));
    }

    // 값 함수가 되면 실행 핀이 없어진다. 앞의 노드에서 오는 것과 뒤로 가는 것이 모두 틀렸다.
    {
        CompileScene scene(env);
        FunctionGraph(scene, 1).Store();
        const Guid call = scene.Call(1);
        scene.Log(1.0);
        REQUIRE(scene.Start());
        RemoveFunction(scene, 1);
        FunctionGraph(scene, 1, true).Store();
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        CHECK(scene.Has(Code::RetainedPinConnected, call, "Execute"));
    }

    // 실행 함수가 되면 실행 줄에 잇지 않은 출력은 읽을 수 없다.
    {
        CompileScene scene(env);
        FunctionGraph pure(scene, 1, true);
        pure.Output(11);
        pure.Store();
        const Guid call = scene.AddCall(1);
        const Guid log = scene.Log(call, PinKey(11));
        REQUIRE(scene.Start());
        RemoveFunction(scene, 1);
        FunctionGraph run(scene, 1);
        run.Output(11);
        run.Return();
        run.Store();
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        CHECK(scene.Has(Code::ValueNotReady, log, "Value"));
    }

    // 함수의 기본값이 타입과 맞지 않으면 그 핀을 쓰는 부르는 노드에 알린다.
    {
        CompileScene scene(env);
        FunctionGraph sized(scene, 1);
        const double pair[] = {1.0, 2.0};
        sized.Input(1, RigValueType::Float, false, pair);
        sized.Log(sized.entry, PinKey(1));
        sized.Store();
        const Guid call = scene.Call(1);
        CHECK(scene.FailsWith(Code::InvalidPinValue, call, PinKey(1)));
    }
}

} // namespace rocks::rig_tools_test
