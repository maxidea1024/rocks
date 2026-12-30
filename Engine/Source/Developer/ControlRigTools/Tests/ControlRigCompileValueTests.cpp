#include <Base/InitializerList.h>
#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <ControlRig/RigProgramTables.h>

using namespace rocks;
using namespace rocks::rig_tools_test;

// 입력마다 읽을 자리를 고르는 규칙이다(Docs/Design/ControlRig 8.7절).

namespace {

// owner의 pin에 Test.Count를 잇는다. 출력 Count는 실행할 때마다 1씩 커진다.
Guid AddCountIn(CompileScene& scene, Guid owner, StringView pin) noexcept {
    scene.From(owner, pin);
    return scene.Step("Test.Count");
}

} // namespace

TEST(ControlRigCompile_PinValuesBecomeConstants) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    // Test.Target은 핀마다 기본값이 다르다. 하나만 고쳐 적는다.
    const Guid target = scene.Add("Test.Target");
    scene.SetNumber(target, "Float", -0.0);
    scene.Log(target, "Result");
    const Guid add = scene.Add("Test.Add");
    scene.SetNumber(add, "A", 0.0);
    scene.SetNumber(add, "B", -0.0);
    scene.Log(add, "Result");
    REQUIRE(scene.Start());
    RigProgramFile file(env.allocator);
    REQUIRE(file.Read(scene.bytes.View(), env.names));
    const RigProgramTables tables = file.Tables();
    // log의 빈 배열, Target의 13개, Add의 0.0. 부호만 다른 0은 다른 상수이고 같은 것은 모은다.
    // Ints의 빈 배열은 log의 것과 타입이 다르다. Floats의 것은 같다.
    CHECK(tables.constants.Size() == 15);
    const auto has = [&](RigValueType type, std::initializer_list<double> numbers) noexcept {
        for (const RigProgramConstant& constant : tables.constants) {
            if (constant.type != type || constant.isArray) {
                continue;
            }

            bool isSame = true;
            usize index = constant.firstNumber;
            for (const double number : numbers) {
                isSame = isSame && tables.numbers[index++] == number;
            }

            if (isSame) {
                return true;
            }
        }

        return false;
    };
    CHECK(has(RigValueType::Bool, {1.0}) && has(RigValueType::Int, {7.0}));
    CHECK(has(RigValueType::Vec3, {1.0, 2.0, 3.0}));
    CHECK(has(RigValueType::Rotator, {10.0, 20.0, 30.0}));
    CHECK(has(RigValueType::Quaternion, {0.0, 0.0, 0.0, 1.0}));
    CHECK(has(RigValueType::Transform, {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0}));
    CHECK(has(RigValueType::Enum, {static_cast<double>(RigRotationOrder::YZX)}));
}

TEST(ControlRigCompile_VariablesAreReadWhenUsed) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("value", RigValueType::Float, false, Span<const double>({3.0}));
    const Guid get = scene.Get("value", RigValueType::Float);
    const Guid add = scene.Add("Test.Add");
    scene.Connect(get, "Value", add, "A");
    scene.Log(get, "Value");
    scene.Log(add, "Result");
    scene.SetTo("value", 5.0);
    scene.Log(get, "Value");
    // 계산한 값은 바뀌지 않는다.
    scene.Log(add, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3.0, 3.0, 5.0, 3.0));
    // 이벤트가 끝나도 변수의 값은 남는다.
    CHECK(scene.Logs(5.0, 5.0, 5.0, 5.0));
    CHECK(!scene.program->Variables()[1].isPublic);
}

TEST(ControlRigCompile_ConnectionsConvertAndSplit) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("whole", RigValueType::Int, false, Span<const double>({4.0}));
    scene.AddVariable("choice", RigValueType::Bool, false, Span<const double>({1.0}));
    scene.AddVariable("place", RigValueType::Vec3, false, Span<const double>({1.0, 2.0, 3.0}));
    scene.AddVariable("turn", RigValueType::Rotator, false, Span<const double>({0.0, 90.0, 0.0}));
    scene.AddVariable("pose", RigValueType::Transform);
    // Int가 Float로 바뀐다.
    scene.Log(scene.Get("whole", RigValueType::Int), "Value");
    // Bool이 Int로 바뀐다.
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.Connect(scene.Get("choice", RigValueType::Bool), "Value", loop, "Count");
    scene.From(loop, "Body");
    scene.Log(20.0);
    scene.From(loop, "Completed");
    // 전체를 옮긴 뒤에 성분을 덮는다. 적어 둔 값이 있어도 이은 것이 앞선다.
    const Guid patch = scene.Set("place", RigValueType::Vec3);
    const double written[] = {7.0, 8.0, 9.0};
    scene.SetPin(patch, "Value", written);
    const Guid source = scene.Add("Test.Pass");
    scene.Connect(scene.Get("place", RigValueType::Vec3), "Value", source, "Value");
    scene.Connect(source, "Result", patch, "Value");
    scene.Connect(scene.Get("whole", RigValueType::Int), "Value", patch, "Value.Y");
    const Guid place = scene.Get("place", RigValueType::Vec3);
    scene.Log(place, "Value.X");
    scene.Log(place, "Value.Y");
    // 성분만 이으면 나머지는 적은 값이다.
    const Guid partial = scene.Set("place", RigValueType::Vec3);
    scene.SetPin(partial, "Value", written);
    scene.Connect(scene.Get("whole", RigValueType::Int), "Value", partial, "Value.Z");
    scene.Log(place, "Value.X");
    scene.Log(place, "Value.Z");
    // 각도가 사원수로 바뀌고, 변환의 성분에 들어간다.
    const Guid pose = scene.Set("pose", RigValueType::Transform);
    scene.Connect(scene.Get("turn", RigValueType::Rotator), "Value", pose, "Value.Rotation");
    scene.Connect(place, "Value.Z", pose, "Value.Translation.Y");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(4.0, 20.0, 1.0, 4.0, 7.0, 4.0));
    const Transform3d& value = scene.Variable("pose").Get<Transform3d>();
    CHECK(rig_test::NearTransform(value, Transform3d(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(),
                                                     Vec3d(0.0, 4.0, 0.0), Vec3d::One())));
}

TEST(ControlRigCompile_SetVariableReadsItself) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("place", RigValueType::Vec3, false, Span<const double>({1.0, 2.0, 3.0}));
    const Guid get = scene.Get("place", RigValueType::Vec3);
    // 자기 자신을 넣으면 그대로다.
    scene.Connect(get, "Value", scene.Set("place", RigValueType::Vec3), "Value");
    // X와 Y를 맞바꾼다.
    const Guid swap = scene.Set("place", RigValueType::Vec3);
    scene.Connect(get, "Value", swap, "Value");
    scene.Connect(get, "Value.X", swap, "Value.Y");
    scene.Connect(get, "Value.Y", swap, "Value.X");
    scene.Log(get, "Value.X");
    scene.Log(get, "Value.Y");
    scene.Log(get, "Value.Z");
    // 전체를 잇지 않고 성분끼리만 바꾼다. 나머지는 핀의 값이다.
    const Guid turn = scene.Set("place", RigValueType::Vec3);
    scene.Connect(get, "Value.Z", turn, "Value.X");
    scene.Connect(get, "Value.X", turn, "Value.Y");
    scene.Log(get, "Value.X");
    scene.Log(get, "Value.Y");
    scene.Log(get, "Value.Z");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.0, 1.0, 3.0, 3.0, 2.0, 0.0));
}

TEST(ControlRigCompile_InOutChangesVariablesInPlace) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("list", RigValueType::Float, true, Span<const double>({1.0}));
    const auto addTo = [&](Guid from, StringView pin, double value) noexcept {
        const Guid node = scene.Step("Test.Append");
        if (from != Guid{}) {
            scene.Connect(from, pin, node, "Values");
        }

        scene.SetNumber(node, "Value", value);
        return node;
    };
    const auto logCount = [&](Guid from, StringView pin) noexcept {
        const Guid loop = scene.Step(ControlRigForEachNodeKey);
        scene.Connect(from, pin, loop, "Array");
        scene.From(loop, "Body");
        scene.Log(loop, "Element");
        scene.From(loop, "Completed");
    };
    const Guid list = scene.Get("list", RigValueType::Float, true);
    // 변수를 고친 출력은 변수를 읽는 것과 같다.
    const Guid direct = addTo(list, "Value", 2.0);
    // 다른 노드의 결과를 고치면 사본이다.
    const Guid copied = addTo(direct, "Values.Out", 3.0);
    // 잇지 않으면 빈 배열에서 시작한다.
    const Guid fresh = addTo(Guid{}, "", 4.0);
    logCount(list, "Value");
    logCount(direct, "Values.Out");
    logCount(copied, "Values.Out");
    logCount(fresh, "Values.Out");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 2.0, 1.0, 2.0, 1.0, 2.0, 3.0, 4.0));
    CHECK(scene.Variable("list").Values<double>().Size() == 2);
}

// 고치는 변수를 같은 노드의 다른 입력이 읽거나, 두 핀이 같은 변수를 고치려고 한다.
TEST(ControlRigCompile_InOutAvoidsSharedPlaces) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("list", RigValueType::Float, true, Span<const double>({1.0, 2.0}));
    const Guid list = scene.Get("list", RigValueType::Float, true);
    const Guid split = scene.Step("Test.Split");
    scene.Connect(list, "Value", split, "Values");
    scene.Connect(list, "Value", split, "More");
    const Guid both = scene.Step("Test.Pair");
    const Guid place = scene.Get("place", RigValueType::Vec3);
    const Guid other = scene.Get("other", RigValueType::Vec3);
    scene.AddVariable("place", RigValueType::Vec3, false, Span<const double>({1.0, 2.0, 3.0}));
    scene.AddVariable("other", RigValueType::Vec3, false, Span<const double>({4.0, 5.0, 6.0}));
    // 두 핀이 저마다 고칠 변수에 서로의 성분을 넣는다.
    scene.Connect(place, "Value", both, "First");
    scene.Connect(other, "Value.X", both, "First.X");
    scene.Connect(other, "Value", both, "Second");
    scene.Connect(place, "Value.X", both, "Second.X");
    // 한 변수를 두 핀에 이으면 앞의 핀만 고친다.
    const Guid twice = scene.Step("Test.Pair");
    scene.Connect(place, "Value", twice, "First");
    scene.Connect(place, "Value", twice, "Second");
    scene.Log(twice, "First.Out.Z");
    scene.Log(twice, "Second.Out.Z");
    REQUIRE(scene.Start());
    // Test.Pair는 First의 Z에 10을, Second의 Z에 20을 더한다.
    CHECK(scene.Logs(23.0, 33.0));
    CHECK(scene.Variable("place").Get<Vec3d>() == Vec3d(4.0, 2.0, 23.0));
    CHECK(scene.Variable("other").Get<Vec3d>() == Vec3d(1.0, 5.0, 26.0));
}

// 앞의 노드가 제자리에서 고친 변수를 그 출력의 성분으로 읽어 같은 변수에 넣는다.
TEST(ControlRigCompile_SetVariableReadsAnInPlaceResult) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("place", RigValueType::Vec3, false, Span<const double>({1.0, 2.0, 3.0}));
    const Guid pair = scene.Step("Test.Pair");
    scene.Connect(scene.Get("place", RigValueType::Vec3), "Value", pair, "First");
    const Guid set = scene.Set("place", RigValueType::Vec3);
    scene.Connect(pair, "First.Out.Z", set, "Value.X");
    scene.Connect(pair, "First.Out.X", set, "Value.Z");
    REQUIRE(scene.Start());
    (void)scene.Run();
    CHECK(scene.Variable("place").Get<Vec3d>() == Vec3d(13.0, 0.0, 1.0));
}

TEST(ControlRigCompile_ReadsResultsOfASideThatMayNotRun) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("choice", RigValueType::Bool, false, Span<const double>({1.0}));
    const Guid branch = scene.Step(ControlRigBranchNodeKey);
    scene.Connect(scene.Get("choice", RigValueType::Bool), "Value", branch, "Condition");
    const Guid count = AddCountIn(scene, branch, "True");
    scene.Log(count, "Count");
    scene.From(branch, "Completed");
    const Guid first = scene.Log(count, "Count");
    const Guid second = scene.Log(count, "Count");
    REQUIRE(scene.Start(2));
    CHECK(scene.Has(Code::ValueMaybeMissing, first, "Value"));
    CHECK(scene.Has(Code::ValueMaybeMissing, second, "Value"));
    CHECK(scene.diagnostics.items[0].severity == nodegraph::GraphDiagnosticSeverity::Warning);
    CHECK(scene.Logs(1.0, 1.0, 1.0));
    scene.Variable("choice").Get<bool>() = false;
    CHECK(scene.Logs(0.0, 0.0));
}

// 반복 안의 분기가 이번 차례에 돌지 않았으면 앞 차례의 값이 아니라 기본값이다.
TEST(ControlRigCompile_SkippedResultsResetEveryTurn) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(loop, "Count", 3.0);
    scene.From(loop, "Body");
    const Guid choose = scene.Step(ControlRigSwitchNodeKey);
    scene.Connect(loop, "Index", choose, "Value");
    const Guid count = AddCountIn(scene, choose, "Case1");
    scene.From(choose, "Completed");
    scene.Log(count, "Count");
    scene.From(loop, "Completed");
    // 두 블록 밖이다. 마지막 차례의 값이다.
    scene.Log(count, "Count");
    REQUIRE(scene.Start(2));
    CHECK(scene.Logs(0.0, 1.0, 0.0, 0.0));
    CHECK(scene.Logs(0.0, 2.0, 0.0, 0.0));
}

// 마지막 차례가 값을 내는 노드보다 앞에서 나가면, 밖에서 읽는 값은 앞 차례의 것이 아니라
// 기본값이다.
TEST(ControlRigCompile_LeavingATurnEarlyResetsItsResults) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const StringView leave : {ControlRigContinueNodeKey, ControlRigBreakNodeKey}) {
        for (const bool isInBranch : {false, true}) {
            CompileScene scene(env);
            const Guid loop = scene.Step(ControlRigForLoopNodeKey);
            scene.SetNumber(loop, "Count", 2.0);
            scene.From(loop, "Body");
            const Guid isLast = scene.Add("Test.Less");
            scene.SetNumber(isLast, "A", 0.0);
            scene.Connect(loop, "Index", isLast, "B");
            const Guid choose = scene.Step(ControlRigBranchNodeKey);
            scene.Connect(isLast, "Result", choose, "Condition");
            scene.From(choose, "True");
            (void)scene.Step(leave);
            scene.From(choose, "Completed");
            if (isInBranch) {
                const Guid inner = scene.Step(ControlRigBranchNodeKey);
                scene.SetNumber(inner, "Condition", 1.0);
                scene.From(inner, "True");
            }

            const Guid echo = scene.Step("Test.Echo");
            scene.SetNumber(echo, "Value", 10.0);
            // 안쪽 반복의 번호도 바깥 차례가 건너뛰면 남지 않는다.
            const Guid nested = scene.Step(ControlRigForLoopNodeKey);
            scene.SetNumber(nested, "Count", 4.0);
            scene.From(nested, "Body");
            scene.Log(nested, "Index");
            scene.From(loop, "Completed");
            scene.Log(echo, "Result");
            scene.Log(nested, "Index");
            scene.Log(nested, "Ratio");
            scene.Log(loop, "Index");
            // echo는 돌지 않았을 수 있다고 경고한다.
            REQUIRE(scene.Start(1));
            CHECK(scene.Logs(0.0, 1.0, 2.0, 3.0, 0.0, 0.0, 0.0, 1.0));
        }
    }
}

// 끼워 넣은 기본값이 점프와 반복의 목적지를 밀어낸다.
TEST(ControlRigCompile_InsertedDefaultsKeepTheJumps) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("choice", RigValueType::Bool);
    const Guid choice = scene.Get("choice", RigValueType::Bool);
    const auto branch = [&]() noexcept {
        const Guid node = scene.Step(ControlRigBranchNodeKey);
        scene.Connect(choice, "Value", node, "Condition");
        return node;
    };
    // 앞의 분기가 끝나고 가는 곳이 뒤의 분기의 시작이다. 그 앞에 기본값이 들어간다.
    const Guid first = branch();
    scene.From(first, "True");
    scene.Log(1.0);
    scene.From(first, "False");
    scene.Log(2.0);
    scene.From(first, "Completed");
    const Guid second = branch();
    const Guid count = AddCountIn(scene, second, "False");
    scene.From(second, "Completed");
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(loop, "Count", 3.0);
    scene.From(loop, "Body");
    const Guid third = branch();
    const Guid turn = AddCountIn(scene, third, "True");
    (void)scene.Step(ControlRigContinueNodeKey);
    scene.From(third, "Completed");
    scene.Log(loop, "Index");
    scene.From(loop, "Completed");
    scene.Log(count, "Count");
    scene.Log(turn, "Count");
    scene.Log(loop, "Ratio");
    REQUIRE(scene.Start(2));
    CHECK(scene.Logs(2.0, 0.0, 1.0, 2.0, 1.0, 0.0, 1.0));
    scene.Variable("choice").Get<bool>() = true;
    CHECK(scene.Logs(1.0, 0.0, 1.0, 1.0));
}

TEST(ControlRigCompile_AnyPinsFollowTheirConnections) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("place", RigValueType::Vec3, false, Span<const double>({1.0, 2.0, 3.0}));
    const Guid first = scene.Add("Test.Pass");
    const Guid choose = scene.Add(ControlRigIfNodeKey);
    scene.Connect(first, "Result", choose, "False");
    const double written[] = {4.0, 5.0, 6.0};
    // 이은 것이 타입을 정하고, 적은 값은 그 타입으로 읽는다.
    scene.SetPin(first, "Value", written);
    const Guid set = scene.Set("place", RigValueType::Vec3);
    scene.Connect(choose, "Result", set, "Value");
    scene.Log(scene.Get("place", RigValueType::Vec3), "Value.Y");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5.0));
}

// If가 앞의 If를 두 번씩 쓰면 갈래마다 다시 만들어 명령이 두 배씩 는다.
TEST(ControlRigCompile_RefusesProgramsThatGrowTooFast) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const uint32 depth : {8u, 40u, 200u}) {
        CompileScene scene(env);
        Guid last = scene.Add("Test.Probe");
        for (uint32 index = 0; index < depth; ++index) {
            const Guid next = scene.Add(ControlRigIfNodeKey);
            scene.Connect(last, "Result", next, "True");
            scene.Connect(last, "Result", next, "False");
            last = next;
        }

        scene.Log(last, "Result");
        if (depth == 8) {
            REQUIRE(scene.Start());
            CHECK(scene.Logs(0.0));
            continue;
        }

        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::ProgramTooLarge));
        CHECK(scene.bytes.IsEmpty());
    }
}
