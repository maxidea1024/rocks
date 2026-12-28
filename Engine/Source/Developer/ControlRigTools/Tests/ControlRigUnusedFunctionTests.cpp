#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <TestSupport/NFailAllocator.h>

// 어느 이벤트에서도 부르지 않는 함수의 검사를 시험한다(Docs/Design/ControlRig 16.7절).
namespace rocks::rig_tools_test {

namespace {

// 컴파일에 성공하고, 진단이 함수 number의 node에 난 code 경고 하나뿐인지다.
bool WarnsInside(CompileScene& scene, uint64 number, Code code, Guid node,
                 StringView pin = {}) noexcept {
    if (scene.Compile() != ErrorCode::None || scene.diagnostics.items.Size() != 1 ||
        !scene.Has(code, node, pin)) {
        scene.PrintDiagnostics();
        return false;
    }

    const nodegraph::GraphDiagnostic& found = scene.diagnostics.items[0];
    return found.graph == FunctionId(number) &&
           found.severity == nodegraph::GraphDiagnosticSeverity::Warning &&
           !scene.bytes.IsEmpty() && !scene.map.instructions.IsEmpty();
}

} // namespace

TEST(ControlRigUnusedFunction_MistakesAreWarnings) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        FunctionGraph broken(scene, 1);
        const Guid missing = broken.Join(broken.Add("Test.Missing"));
        broken.Store();
        CHECK(WarnsInside(scene, 1, Code::UnknownNodeType, missing));
    }

    {
        // 값 함수는 출력을 모두 읽는 것으로 하고 본다.
        CompileScene scene(env);
        FunctionGraph pure(scene, 1, true);
        pure.Output(11);
        pure.Output(12, RigValueType::Vec3);
        const Guid less = pure.Add("Test.Less");
        pure.Connect(less, "Result", pure.exit, PinKey(12));
        pure.Store();
        CHECK(WarnsInside(scene, 1, Code::TypeMismatch, pure.exit, PinKey(12)));
    }

    {
        CompileScene scene(env);
        FunctionGraph leave(scene, 1);
        const Guid stop = leave.Step(ControlRigBreakNodeKey);
        leave.Store();
        CHECK(WarnsInside(scene, 1, Code::OutsideLoop, stop));
    }

    {
        CompileScene scene(env);
        FunctionGraph self(scene, 1);
        const Guid again = self.Join(self.Call(1));
        self.Store();
        CHECK(WarnsInside(scene, 1, Code::FunctionCycle, again));
    }

    {
        // 모양이 틀린 함수는 그래프에 적는다.
        CompileScene scene(env);
        FunctionGraph two(scene, 1);
        (void)two.Add(ControlRigFunctionOutputNodeKey);
        two.Store();
        CHECK(WarnsInside(scene, 1, Code::FunctionInvalid, Guid{}));
    }

    {
        // 부르는 노드의 핀은 문서에 없으므로 기본값의 잘못은 Function Input에 적는다.
        CompileScene scene(env);
        FunctionGraph sized(scene, 1);
        const double pair[] = {1.0, 2.0};
        sized.Input(1, RigValueType::Float, false, pair);
        sized.Log(sized.entry, PinKey(1));
        sized.Store();
        CHECK(WarnsInside(scene, 1, Code::InvalidPinValue, sized.entry, PinKey(1)));
    }
}

// 올바른 함수는 아무것도 알리지 않는다. 있어도 없어도 프로그램은 같다.
TEST(ControlRigUnusedFunction_DoesNotChangeTheProgram) {
    ToolsEnv env;
    REQUIRE(env.ready);
    ContentHash hashes[2]{};
    for (usize index = 0; index < 2; ++index) {
        CompileScene scene(env);
        if (index != 0) {
            for (const bool isPure : {false, true}) {
                FunctionGraph spare(scene, isPure ? 2 : 1, isPure);
                spare.Input(1);
                spare.Output(11);
                spare.Local("n", RigValueType::Float);
                if (!isPure) {
                    const Guid set = spare.Set("n", true);
                    spare.Connect(spare.entry, PinKey(1), set, "Value");
                    spare.Log(spare.entry, PinKey(1));
                    spare.Return();
                }

                spare.Connect(isPure ? spare.entry : spare.GetLocal("n"),
                              isPure ? StringView(PinKey(1)) : StringView("Value"), spare.exit,
                              PinKey(11));
                spare.Store();
            }
        }

        scene.Log(2.0);
        REQUIRE(scene.Start());
        CHECK(scene.Logs(2.0));
        hashes[index] = ContentHasher::Hash(scene.bytes.View());
    }

    CHECK(hashes[0] == hashes[1]);
}

// 다른 함수에서 이미 본 함수의 잘못은 한 번만 알린다.
TEST(ControlRigUnusedFunction_ReportsSharedMistakesOnce) {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 부르는 것이 앞에 있을 때와 뒤에 있을 때다.
    for (const uint64 broken : {1ull, 3ull}) {
        CompileScene scene(env);
        FunctionGraph inner(scene, broken);
        const Guid missing = inner.Join(inner.Add("Test.Missing"));
        inner.Store();
        for (const uint64 number : {2ull, 4ull}) {
            FunctionGraph outer(scene, number);
            outer.Join(outer.Call(broken));
            outer.Join(outer.Call(broken));
            outer.Store();
        }

        CHECK(WarnsInside(scene, broken, Code::UnknownNodeType, missing));
    }

    // 이벤트에서 부른 함수의 경고도 되풀이하지 않는다.
    CompileScene scene(env);
    FunctionGraph used(scene, 1);
    const Guid loose = used.Add("Test.Append");
    used.Store();
    FunctionGraph spare(scene, 2);
    spare.Join(spare.Call(1));
    spare.Store();
    (void)scene.Call(1);
    CHECK(WarnsInside(scene, 1, Code::NodeNotExecuted, loose));
}

// 부르는 rig의 것일 수 있는 이름은 알리지 않는다.
TEST(ControlRigUnusedFunction_AllowsNamesOfTheCallingRig) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool hasBones : {false, true}) {
        CompileScene scene(env);
        if (hasBones) {
            scene.AddBone("hand");
        }

        FunctionGraph spare(scene, 1);
        spare.Join(spare.Add(ControlRigCallEventNodeKey, env.EventName("Missing")));
        const Guid place = spare.Step("Test.Place");
        const double bone = static_cast<double>(RigElementKind::Bone);
        const StringView tail = "tail";
        scene.SetPinIn(spare.graph, place, "Item", Span<const double>(&bone, 1),
                       Span<const StringView>(&tail, 1));
        spare.Store();
        if (hasBones) {
            CHECK(WarnsInside(scene, 1, Code::UnknownElement, place, "Item"));
        } else {
            CHECK(scene.Start());
        }
    }
}

// 틀린 rig는 그 오류만 알린다. 부르지 않는 함수는 보지 않는다.
TEST(ControlRigUnusedFunction_WaitsForTheRigToCompile) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph broken(scene, 1);
    broken.Join(broken.Add("Test.Missing"));
    broken.Store();
    CHECK(scene.FailsWith(Code::UnknownNodeType, scene.Step("Test.Missing")));
}

TEST(ControlRigUnusedFunction_AllocationFailuresAreReported) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph pure(scene, 1, true);
    pure.Input(1);
    pure.Output(11);
    pure.Connect(pure.entry, PinKey(1), pure.exit, PinKey(11));
    pure.Store();
    FunctionGraph broken(scene, 2);
    broken.Log(broken.Call(1), PinKey(11));
    broken.Join(broken.Add("Test.Missing"));
    broken.Store();
    REQUIRE(scene.Compile() == ErrorCode::None);
    const usize warnings = scene.diagnostics.items.Size();
    CHECK(warnings == 1);
    test::NFailAllocator failing(env.allocator);
    failing.DisableFailure();
    REQUIRE(scene.Compile(failing));
    const uint64 attempts = failing.Attempts();
    uint32 failed = 0;
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto compiled = scene.Compile(failing);
        const bool isExpected = compiled ? scene.diagnostics.items.Size() == warnings
                                         : compiled.Error() == ErrorCode::OutOfMemory &&
                                               scene.bytes.IsEmpty() && scene.map.nodes.IsEmpty();
        REQUIRE(isExpected);
        failed += compiled ? 0 : 1;
    }

    CHECK(failed > attempts / 2);
}

} // namespace rocks::rig_tools_test
