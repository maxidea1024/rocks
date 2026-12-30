#include <Base/InitializerList.h>
#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

using namespace rocks;
using namespace rocks::rig_tools_test;

// 실행 줄과 값 노드를 계산하는 차례다(Docs/Design/ControlRig 3.4절, 8.5절). 컴파일한 것을 실제로
// 돌려 결과를 본다.

TEST(ControlRigCompile_AnEmptyGraphDoesNothing) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    REQUIRE(scene.Start());
    CHECK(scene.Logs());
    CHECK(scene.program->Events().Size() == 1 && scene.program->NodeCount() == 0);
    // 이벤트가 하나도 없어도 된다.
    scene.Main().nodes.Clear();
    REQUIRE(scene.Start());
    CHECK(scene.program->Events().IsEmpty());
    CHECK(scene.program->FindVariable(env.N("log")) == 0);
}

TEST(ControlRigCompile_RunsTheLineInOrder) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid add = scene.Add("Test.Add");
    scene.SetNumber(add, "A", 2.0);
    scene.SetNumber(add, "B", 3.0);
    scene.Log(1.0);
    scene.Log(add, "Result");
    scene.Log(3.0);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 5.0, 3.0));
}

TEST(ControlRigCompile_AValueIsComputedOnceAtItsFirstUse) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddBone("hand");
    const Guid early = scene.ReadBone("hand");
    const Guid late = scene.ReadBone("hand");
    scene.MoveBone("hand", 1.0);
    scene.Log(early, "Place.X");
    scene.MoveBone("hand", 2.0);
    scene.Log(early, "Place.X");
    scene.Log(late, "Place.X");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 1.0, 2.0));
}

TEST(ControlRigCompile_UnusedValuesAreLeftOut) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid probe = scene.Add("Test.Probe");
    scene.Connect(probe, "Result", scene.Add("Test.Add"), "A");
    // 닿지 않는 노드는 잘못되어도 된다.
    (void)scene.Add("Test.Missing");
    scene.Log(1.0);
    REQUIRE(scene.Start());
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.program->NodeCount() == 1);
}

TEST(ControlRigCompile_BranchRunsOneSide) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("value", RigValueType::Float);
    const Guid less = scene.Add("Test.Less");
    scene.Connect(scene.Get("value", RigValueType::Float), "Value", less, "A");
    scene.SetNumber(less, "B", 1.0);
    const Guid branch = scene.Step(ControlRigBranchNodeKey);
    scene.Connect(less, "Result", branch, "Condition");
    scene.From(branch, "True");
    scene.Log(1.0);
    scene.From(branch, "False");
    scene.Log(2.0);
    scene.Log(3.0);
    scene.From(branch, "Completed");
    scene.Log(4.0);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 4.0));
    scene.Variable("value").Get<double>() = 1.0;
    CHECK(scene.Logs(2.0, 3.0, 4.0));
}

TEST(ControlRigCompile_BranchSidesCanBeEmpty) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (uint32 sides = 0; sides < 4; ++sides) {
        CompileScene scene(env);
        scene.AddVariable("choice", RigValueType::Bool);
        const Guid branch = scene.Step(ControlRigBranchNodeKey);
        scene.Connect(scene.Get("choice", RigValueType::Bool), "Value", branch, "Condition");
        if ((sides & 1) != 0) {
            scene.From(branch, "True");
            scene.Log(1.0);
        }

        if ((sides & 2) != 0) {
            scene.From(branch, "False");
            scene.Log(2.0);
        }

        scene.From(branch, "Completed");
        scene.Log(3.0);
        REQUIRE(scene.Start());
        CHECK((sides & 2) != 0 ? scene.Logs(2.0, 3.0) : scene.Logs(3.0));
        scene.Variable("choice").Get<bool>() = true;
        CHECK((sides & 1) != 0 ? scene.Logs(1.0, 3.0) : scene.Logs(3.0));
    }
}

TEST(ControlRigCompile_BranchSidesComputeTheirOwnValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("choice", RigValueType::Bool);
    const Guid probe = scene.Add("Test.Probe");
    scene.SetNumber(probe, "Value", 5.0);
    const Guid shared = scene.Add("Test.Probe");
    scene.SetNumber(shared, "Value", 6.0);
    scene.Log(shared, "Result");
    const Guid branch = scene.Step(ControlRigBranchNodeKey);
    scene.Connect(scene.Get("choice", RigValueType::Bool), "Value", branch, "Condition");
    scene.From(branch, "True");
    scene.Log(probe, "Result");
    scene.Log(probe, "Result");
    scene.From(branch, "False");
    scene.Log(shared, "Result");
    REQUIRE(scene.Start());
    // 고르지 않은 쪽의 값은 계산하지 않는다. 앞에서 계산한 것은 다시 하지 않는다.
    CHECK(scene.Run().failureCount == 1);
    CHECK(scene.TakeLog(6.0, 6.0));
    scene.Variable("choice").Get<bool>() = true;
    CHECK(scene.Run().failureCount == 2);
    CHECK(scene.TakeLog(6.0, 5.0, 5.0));

    // 분기 뒤에서 처음 쓰는 것과 같으므로 다시 계산한다.
    scene.From(branch, "Completed");
    scene.Log(probe, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Run().failureCount == 2);
    CHECK(scene.TakeLog(6.0, 6.0, 5.0));
    scene.Variable("choice").Get<bool>() = true;
    CHECK(scene.Run().failureCount == 3);
}

TEST(ControlRigCompile_SequenceRunsEveryOutput) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid probe = scene.Add("Test.Probe");
    scene.SetNumber(probe, "Value", 9.0);
    const Guid outer = scene.Step(ControlRigSequenceNodeKey, env.PinCount(4));
    scene.From(outer, "Then0");
    scene.Log(probe, "Result");
    const Guid inner = scene.Step(ControlRigSequenceNodeKey, env.PinCount(2));
    scene.From(inner, "Then1");
    scene.Log(3.0);
    scene.From(inner, "Then0");
    scene.Log(2.0);
    // Then1은 비어 있다.
    scene.From(outer, "Then3");
    scene.Log(probe, "Result");
    scene.From(outer, "Then2");
    scene.Log(4.0);
    REQUIRE(scene.Start());
    // 출력들은 같은 블록이라 값을 함께 쓴다.
    CHECK(scene.Run().failureCount == 1);
    CHECK(scene.TakeLog(9.0, 2.0, 3.0, 4.0, 9.0));
}

TEST(ControlRigCompile_SwitchChoosesByNumber) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("choice", RigValueType::Int);
    const Guid choose = scene.Step(ControlRigSwitchNodeKey,
                                   env.Properties<ControlRigSwitchProperties>([](auto& w) noexcept {
                                       CHECK(w.WriteInteger("count", 4));
                                   }));
    scene.Connect(scene.Get("choice", RigValueType::Int), "Value", choose, "Value");
    scene.From(choose, "Case3");
    scene.Log(3.0);
    scene.From(choose, "Case0");
    scene.Log(10.0);
    scene.Log(11.0);
    scene.From(choose, "Case1");
    scene.Log(1.0);
    scene.From(choose, "Completed");
    scene.Log(5.0);
    REQUIRE(scene.Start());
    const auto logs = [&](int32 value, auto... numbers) noexcept {
        scene.Variable("choice").Get<int32>() = value;
        return scene.Logs(numbers...);
    };
    CHECK(logs(0, 10.0, 11.0, 5.0));
    CHECK(logs(1, 1.0, 5.0));
    CHECK(logs(3, 3.0, 5.0));
    // 이어지지 않은 경우는 아무것도 하지 않는다. 표에 없는 값도 Default가 비어 있다.
    CHECK(logs(2, 5.0));
    CHECK(logs(4, 5.0));
    CHECK(logs(-1, 5.0));

    scene.From(choose, "Default");
    scene.Log(7.0);
    REQUIRE(scene.Start());
    CHECK(logs(2, 5.0));
    CHECK(logs(4, 7.0, 5.0));
    CHECK(logs(-1, 7.0, 5.0));
    CHECK(logs(0, 10.0, 11.0, 5.0));
}

TEST(ControlRigCompile_SwitchChoosesByEnumerator) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid choose = scene.Step(ControlRigSwitchNodeKey, env.SwitchEnum(OrderEnumName));
    scene.SetNumber(choose, "Value", static_cast<double>(RigRotationOrder::ZXY));
    scene.From(choose, "CaseZXY");
    scene.Log(1.0);
    scene.From(choose, "CaseXYZ");
    scene.Log(2.0);
    scene.From(choose, "Default");
    scene.Log(3.0);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0));
    // 적지 않은 값은 0인 열거자다.
    scene.Node(choose).inputDefaults.Clear();
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.0));
}

TEST(ControlRigCompile_ForLoopCounts) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("count", RigValueType::Int, false, Span<const double>({3.0}));
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.Connect(scene.Get("count", RigValueType::Int), "Value", loop, "Count");
    scene.From(loop, "Body");
    scene.Log(loop, "Index");
    scene.Log(loop, "Ratio");
    scene.From(loop, "Completed");
    scene.Log(loop, "Index");
    scene.Log(100.0);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0.0, 0.0, 1.0, 0.5, 2.0, 1.0, 2.0, 100.0));
    // 한 번도 돌지 않으면 기본값이다. 앞 실행의 값이 남지 않는다.
    scene.Variable("count").Get<int32>() = 0;
    CHECK(scene.Logs(0.0, 100.0));
    scene.Variable("count").Get<int32>() = 1;
    CHECK(scene.Logs(0.0, 0.0, 0.0, 100.0));
}

TEST(ControlRigCompile_ForEachReadsElements) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("items", RigValueType::Vec3, true,
                      Span<const double>({1.0, 2.0, 3.0, 4.0, 5.0, 6.0}));
    const Guid loop = scene.Step(ControlRigForEachNodeKey);
    scene.Connect(scene.Get("items", RigValueType::Vec3, true), "Value", loop, "Array");
    const Guid split = scene.Add("Test.Pass");
    scene.Connect(loop, "Element", split, "Value");
    scene.AddVariable("last", RigValueType::Vec3);
    scene.From(loop, "Body");
    const Guid set = scene.Set("last", RigValueType::Vec3);
    scene.Connect(split, "Result", set, "Value");
    const Guid last = scene.Get("last", RigValueType::Vec3);
    scene.Log(last, "Value.Y");
    scene.Log(loop, "Index");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.0, 0.0, 5.0, 1.0));
}

TEST(ControlRigCompile_LoopsRecomputeTheirBody) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("sum", RigValueType::Float);
    const Guid outside = scene.Add("Test.Probe");
    scene.Connect(scene.Get("sum", RigValueType::Float), "Value", outside, "Value");
    const Guid inside = scene.Add("Test.Probe");
    scene.Connect(scene.Get("sum", RigValueType::Float), "Value", inside, "Value");
    scene.SetTo("sum", 1.0);
    scene.Log(outside, "Result");
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(loop, "Count", 3.0);
    scene.From(loop, "Body");
    const Guid add = scene.Add("Test.Add");
    scene.Connect(inside, "Result", add, "A");
    scene.Connect(outside, "Result", add, "B");
    scene.Connect(add, "Result", scene.Set("sum", RigValueType::Float), "Value");
    scene.From(loop, "Completed");
    scene.Log(scene.Get("sum", RigValueType::Float), "Value");
    REQUIRE(scene.Start());
    // 몸통의 값은 차례마다, 반복 앞의 값은 한 번 계산한다.
    CHECK(scene.Run().failureCount == 4);
    CHECK(scene.TakeLog(1.0, 4.0));
}

TEST(ControlRigCompile_BreakAndContinue) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid outer = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(outer, "Count", 2.0);
    scene.From(outer, "Body");
    const Guid inner = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(inner, "Count", 5.0);
    scene.From(inner, "Body");
    const Guid choose = scene.Step(ControlRigSwitchNodeKey,
                                   env.Properties<ControlRigSwitchProperties>([](auto& w) noexcept {
                                       CHECK(w.WriteInteger("count", 4));
                                   }));
    scene.Connect(inner, "Index", choose, "Value");
    scene.From(choose, "Case1");
    (void)scene.Step(ControlRigContinueNodeKey);
    scene.From(choose, "Case3");
    (void)scene.Step(ControlRigBreakNodeKey);
    scene.From(choose, "Completed");
    scene.Log(inner, "Index");
    scene.From(inner, "Completed");
    scene.Log(10.0);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0.0, 2.0, 10.0, 0.0, 2.0, 10.0));
}

TEST(ControlRigCompile_NodeStatesInLoops) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(loop, "Count", 2.0);
    scene.From(loop, "Body");
    const Guid count = scene.Step("Test.Count");
    scene.Log(count, "Count");
    REQUIRE(scene.Start());
    // 차례마다 상태가 따로 있다.
    CHECK(scene.Logs(1.0, 1.0));
    CHECK(scene.Logs(2.0, 2.0));
}

TEST(ControlRigCompile_IfComputesOnlyTheChosenInput) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("choice", RigValueType::Bool);
    const Guid shared = scene.Add("Test.Probe");
    scene.SetNumber(shared, "Value", 1.0);
    const Guid other = scene.Add("Test.Probe");
    scene.SetNumber(other, "Value", 10.0);
    const Guid sum = scene.Add("Test.Add");
    scene.Connect(shared, "Result", sum, "A");
    scene.Connect(other, "Result", sum, "B");
    const Guid choose = scene.Add(ControlRigIfNodeKey);
    scene.Connect(scene.Get("choice", RigValueType::Bool), "Value", choose, "Condition");
    scene.Connect(sum, "Result", choose, "True");
    scene.Connect(shared, "Result", choose, "False");
    scene.Log(choose, "Result");
    scene.Log(choose, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Run().failureCount == 1);
    CHECK(scene.TakeLog(1.0, 1.0));
    scene.Variable("choice").Get<bool>() = true;
    CHECK(scene.Run().failureCount == 2);
    CHECK(scene.TakeLog(11.0, 11.0));

    // If 뒤에서는 어느 쪽을 계산했는지 모르므로 다시 계산한다.
    scene.Log(shared, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Run().failureCount == 2);
    CHECK(scene.TakeLog(1.0, 1.0, 1.0));
}

TEST(ControlRigCompile_SelectComputesOnlyTheChosenInput) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const int64 count : {1, 3}) {
        CompileScene scene(env);
        scene.AddVariable("index", RigValueType::Int);
        const Guid select = scene.Add(ControlRigSelectNodeKey, env.PinCount(count));
        scene.Connect(scene.Get("index", RigValueType::Int), "Value", select, "Index");
        const StringView pins[] = {"Value0", "Value1", "Value2"};
        for (int64 index = 0; index < count; ++index) {
            const Guid probe = scene.Add("Test.Probe");
            scene.SetNumber(probe, "Value", static_cast<double>(index + 5));
            scene.Connect(probe, "Result", select, pins[index]);
        }

        scene.Log(select, "Result");
        REQUIRE(scene.Start());
        for (int32 index = -1; index <= count; ++index) {
            const bool isInside = index >= 0 && index < count;
            scene.Variable("index").Get<int32>() = index;
            CHECK(scene.Run().failureCount == 1);
            CHECK(scene.TakeLog(isInside ? index + 5.0 : 5.0));
        }
    }
}

TEST(ControlRigCompile_ChoicesOfArraysAndNestedChoices) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("choice", RigValueType::Bool);
    scene.AddVariable("few", RigValueType::Float, true, Span<const double>({1.0}));
    scene.AddVariable("many", RigValueType::Float, true, Span<const double>({2.0, 3.0}));
    const Guid inner = scene.Add(ControlRigIfNodeKey);
    const Guid outer = scene.Add(ControlRigIfNodeKey);
    scene.Connect(scene.Get("choice", RigValueType::Bool), "Value", inner, "Condition");
    scene.Connect(scene.Get("few", RigValueType::Float, true), "Value", inner, "True");
    scene.Connect(scene.Get("many", RigValueType::Float, true), "Value", inner, "False");
    scene.SetNumber(outer, "Condition", 1.0);
    scene.Connect(inner, "Result", outer, "True");
    const Guid loop = scene.Step(ControlRigForEachNodeKey);
    scene.Connect(outer, "Result", loop, "Array");
    scene.From(loop, "Body");
    scene.Log(loop, "Element");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.0, 3.0));
    scene.Variable("choice").Get<bool>() = true;
    CHECK(scene.Logs(1.0));
}

TEST(ControlRigCompile_EventsCallEvents) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.Log(1.0);
    (void)scene.Step(ControlRigCallEventNodeKey, env.EventName("Second"));
    scene.Log(2.0);
    (void)scene.Step(ControlRigCallEventNodeKey, env.EventName("first"));
    scene.From(scene.Add(ControlRigNamedEventNodeKey, env.EventName("First")), "Then");
    scene.Log(10.0);
    scene.From(scene.Add(ControlRigNamedEventNodeKey, env.EventName("Second")), "Then");
    scene.Log(20.0);
    (void)scene.Step(ControlRigCallEventNodeKey, env.EventName("First"));
    scene.From(scene.Add(ControlRigBackwardNodeKey), "Then");
    scene.Log(30.0);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 20.0, 10.0, 2.0, 10.0));
    (void)scene.Run(RigEvent::Backward);
    CHECK(scene.TakeLog(30.0));
    (void)scene.Run(RigEvent::Named, "Second");
    CHECK(scene.TakeLog(20.0, 10.0));
    // 표준 이벤트가 앞이고 이름 붙은 것은 이름의 순서다.
    REQUIRE(scene.program->Events().Size() == 4);
    CHECK(scene.program->Events()[0].event == RigEvent::Forward);
    CHECK(scene.program->Events()[1].event == RigEvent::Backward);
    CHECK(scene.program->Events()[2].name == env.N("First"));
}

TEST(ControlRigCompile_EventsAroundTheOthers) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.Log(1.0);
    struct Step {
        StringView key;
        RigEvent event;
    };

    const Step steps[] = {{ControlRigPostForwardNodeKey, RigEvent::PostForward},
                          {ControlRigPreForwardNodeKey, RigEvent::PreForward},
                          {ControlRigPostConstructionNodeKey, RigEvent::PostConstruction}};
    double value = 2.0;
    for (const Step& step : steps) {
        scene.From(scene.Add(step.key), "Then");
        scene.Log(value);
        value += 1.0;
    }

    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0));
    value = 2.0;
    for (const Step& step : steps) {
        (void)scene.Run(step.event);
        CHECK(scene.TakeLog(value));
        value += 1.0;
    }

    // 문서에 하나씩만 둔다.
    CompileScene twice(env);
    (void)twice.Add(ControlRigPreForwardNodeKey);
    (void)twice.Add(ControlRigPreForwardNodeKey);
    CHECK(twice.Compile() == ErrorCode::InvalidArgument);
    REQUIRE(twice.diagnostics.items.Size() == 1);
    CHECK(twice.diagnostics.items[0].code == static_cast<uint32>(Code::DuplicateEvent));
}

TEST(ControlRigCompile_ConstructionAddsElements) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    // 만들기 전에는 없는 요소다. 경고만 한다.
    scene.MoveBone("extra", 4.0);
    const Guid read = scene.ReadBone("extra");
    scene.Log(read, "Place.X");
    scene.From(scene.Add(ControlRigConstructionNodeKey), "Then");
    const Guid add = scene.Step("Test.AddBone");
    const StringView name = "extra";
    scene.SetPin(add, "Item", {}, Span<const StringView>(&name, 1));
    REQUIRE(scene.Start(2));
    CHECK(scene.Has(Code::UnknownElement, read, "Item"));
}

// 노드가 긴 사슬을 이루어도 스택이 모자라지 않는다.
TEST(ControlRigCompile_LongChains) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    Guid last = scene.Add("Test.Add");
    scene.SetNumber(last, "A", 1.0);
    for (uint32 index = 1; index < 5000; ++index) {
        const Guid next = scene.Add("Test.Add");
        scene.Connect(last, "Result", next, "A");
        scene.SetNumber(next, "B", 1.0);
        last = next;
    }

    scene.Log(last, "Result");
    for (uint32 index = 0; index < 3000; ++index) {
        const Guid sequence = scene.Step(ControlRigSequenceNodeKey, env.PinCount(2));
        scene.From(sequence, "Then1");
    }

    scene.Log(1.0);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5000.0, 1.0));
}
