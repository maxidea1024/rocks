#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>

// 다른 rig 에셋의 함수를 부르는 것을 시험한다(Docs/Design/ControlRig 16.4, 16.6, 16.7절).
namespace rocks::rig_tools_test {

namespace {

constexpr Guid LibraryId{0x5249474C49425231ull, 1};
constexpr Guid OtherId{0x5249474C49425231ull, 2};

// 문서 둘까지 아는 곳이다. 문서의 노드의 id는 부르는 rig의 것과 같을 수 있다.
class Library final : public ControlRigFunctionSource {
public:
    Library(GraphScene& first, GraphScene* second = nullptr) noexcept
        : first_(first), second_(second) {
        RecordCalls(first, LibraryId, this);
        first.Canonicalize();
        if (second != nullptr) {
            RecordCalls(*second, OtherId, this);
            second->Canonicalize();
        }
    }

    const nodegraph::GraphDocument* Find(Guid rig) const noexcept override {
        return rig == LibraryId                       ? &first_.document
               : rig == OtherId && second_ != nullptr ? &second_->document
                                                      : nullptr;
    }

private:
    GraphScene& first_;
    GraphScene* second_;
};

// 진단 하나의 글에 text가 있는지다.
bool SaysOnce(const CompileScene& scene, StringView text) noexcept {
    return scene.diagnostics.items.Size() == 1 &&
           scene.diagnostics.items[0].message.View().Contains(text);
}

} // namespace

TEST(ControlRigFunctionAsset_RunsFunctionsOfAnotherRig) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    // 다른 rig의 함수는 자기 rig의 비공개 함수를 부를 수 있다. 빈 id와 자기 id가 모두 자기다.
    FunctionGraph hidden(library, 2);
    hidden.isPublic = false;
    hidden.Output(11);
    const Guid count = hidden.Step("Test.Count");
    hidden.Return(11, count, "Count");
    hidden.Store();
    FunctionGraph shown(library, 1);
    shown.Input(1);
    shown.Output(11);
    const Guid first = shown.Join(shown.Call(2));
    const Guid second = shown.Join(shown.Call(2, LibraryId));
    const Guid add = shown.Add("Test.Add");
    shown.Connect(first, PinKey(11), add, "A");
    shown.Connect(second, PinKey(11), add, "B");
    const Guid sum = shown.Add("Test.Add");
    shown.Connect(add, "Result", sum, "A");
    shown.Connect(shown.entry, PinKey(1), sum, "B");
    shown.Return(11, sum, "Result");
    shown.Store();
    const Library functions(library);

    CompileScene scene(env);
    scene.functions = &functions;
    const Guid call = scene.Call(1, LibraryId);
    scene.SetNumber(call, PinKey(1), 10.0);
    scene.Log(call, PinKey(11));
    REQUIRE(scene.Start());
    CHECK(scene.Logs(12.0));
    CHECK(scene.Logs(14.0));
    // 소스 맵은 그 rig의 노드를 가리킨다.
    REQUIRE(scene.map.nodes.Size() == 5);
    const ControlRigSourceNode& inside = scene.map.nodes[0];
    CHECK(inside.asset == LibraryId && inside.graph == FunctionId(2) && inside.node == count);
    REQUIRE(inside.call < scene.map.calls.Size());
    const ControlRigSourceNode& middle = scene.map.calls[inside.call];
    CHECK(middle.asset == LibraryId && middle.node == first);
    REQUIRE(middle.call < scene.map.calls.Size());
    CHECK(scene.map.calls[middle.call] == (ControlRigSourceNode{MainGraphId, call}));
}

TEST(ControlRigFunctionAsset_ReportsAtTheCallOfThisRig) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto compile = [&](GraphScene& library, Code code, StringView text,
                             Guid rig = LibraryId) noexcept {
        const Library functions(library);
        CompileScene scene(env);
        scene.functions = &functions;
        const Guid call = scene.Call(1, rig);
        const bool isRight = scene.FailsWith(code, call) && SaysOnce(scene, text) &&
                             scene.diagnostics.items[0].graph == MainGraphId;
        CHECK(isRight);
    };
    {
        GraphScene library(env);
        compile(library, Code::FunctionMissing, "function is not found");
        compile(library, Code::FunctionMissing, "rig that has the function is not found", OtherId);
        FunctionGraph hidden(library, 1);
        hidden.isPublic = false;
        hidden.Store();
        compile(library, Code::FunctionNotPublic, "not public");
        library.document.domain = env.N("Other");
        compile(library, Code::FunctionInvalid, "is broken");
    }

    {
        // 함수 안의 오류는 함수의 이름을 붙여 알린다. 부른 자리가 여럿이어도 저마다 한 번이다.
        GraphScene library(env);
        FunctionGraph broken(library, 1);
        broken.name = "Twist";
        broken.Join(broken.Add("Test.Missing"));
        broken.Store();
        compile(library, Code::UnknownNodeType, "In the function 'Twist': ");
    }

    {
        // 불변식을 어긴 문서다. 같은 id의 노드가 둘이다.
        GraphScene library(env);
        FunctionGraph twice(library, 1);
        twice.Store();
        nodegraph::GraphNode copy(env.allocator);
        copy.id = twice.entry;
        copy.type = env.N("Test.Add");
        const Library functions(library);
        CHECK(library.document.graphs[1].nodes.TryPushBack(Move(copy)));
        CompileScene scene(env);
        scene.functions = &functions;
        CHECK(scene.FailsWith(Code::FunctionInvalid, scene.Call(1, LibraryId)));
    }

    // 찾을 곳을 주지 않아도 자기 rig의 id는 자기다.
    CompileScene scene(env);
    FunctionGraph own(scene, 1);
    own.isPublic = false;
    own.SetNumber(own.LogNode(), "Value", 4.0);
    own.Store();
    (void)scene.Call(1, RigAssetId);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(4.0));
    const Guid other = scene.Call(1, LibraryId);
    CHECK(scene.FailsWith(Code::FunctionMissing, other));
}

// 다른 rig의 함수 안의 경고는 그 rig를 컴파일할 때 나온다. 이 rig에 없는 요소만 알린다.
TEST(ControlRigFunctionAsset_HidesTheWarningsInside) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph maybe(library, 1);
    maybe.Output(11);
    (void)maybe.Join(maybe.Add(ControlRigBranchNodeKey), "True");
    maybe.Return();
    maybe.Store();
    FunctionGraph element(library, 2);
    const Guid place = element.Step("Test.Place");
    const double bone = static_cast<double>(RigElementKind::Bone);
    const StringView tail = "tail";
    library.SetPinIn(element.graph, place, "Item", Span<const double>(&bone, 1),
                     Span<const StringView>(&tail, 1));
    element.Store();
    const Library functions(library);
    CompileScene scene(env);
    scene.functions = &functions;
    scene.Log(scene.Call(1, LibraryId), PinKey(11));
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0.0));
    const Guid call = scene.Call(2, LibraryId);
    REQUIRE(scene.Compile() == ErrorCode::None);
    CHECK(scene.Has(Code::UnknownElement, call) && SaysOnce(scene, "tail"));
}

// 다른 rig의 함수가 쓰는 변수는 부르는 노드에서 잇는다.
TEST(ControlRigFunctionAsset_LinksVariables) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph inner(library, 2);
    inner.isPublic = false;
    inner.SetNumber(inner.Set("speed"), "Value", 5.0);
    inner.Store();
    FunctionGraph outer(library, 1);
    outer.Output(11);
    const Guid read = outer.Get("speed");
    outer.Log(read, "Value");
    // 자기 rig의 함수에는 잇지 않아도 된다. 바깥의 이음이 안까지 간다.
    outer.Join(outer.Call(2));
    outer.Return(11, read, "Value");
    outer.Store();
    const Library functions(library);
    const VariableLink log{"log", "log"};
    const VariableLink fast[] = {{"speed", "fast"}, log};
    const VariableLink slow[] = {log, {"speed", "slow"}, {"unused", "nothing"}};
    const auto fill = [&](CompileScene& scene) noexcept {
        const double numbers[] = {1.0, 2.0};
        scene.AddVariable("fast", RigValueType::Float, false, Span<const double>(numbers, 1));
        scene.AddVariable("slow", RigValueType::Float, false, Span<const double>(numbers + 1, 1));
        scene.AddVariable("wide", RigValueType::Vec3);
        scene.functions = &functions;
    };
    {
        // 같은 함수를 저마다 다른 변수로 부른다.
        CompileScene scene(env);
        fill(scene);
        scene.Log(scene.Call(1, LibraryId, fast), PinKey(11));
        scene.Log(scene.Call(1, LibraryId, slow), PinKey(11));
        REQUIRE(scene.Start());
        CHECK(scene.Logs(1.0, 5.0, 2.0, 5.0));
        CHECK(scene.Variable("fast").Get<double>() == 5.0);
        CHECK(scene.Variable("slow").Get<double>() == 5.0);
    }

    {
        CompileScene scene(env);
        fill(scene);
        // 이름이 같은 변수가 있어도 잇지 않으면 쓰지 않는다. 쓰는 노드가 둘이어도 진단은 하나다.
        scene.AddVariable("speed", RigValueType::Float);
        const Guid call = scene.Call(1, LibraryId, Span<const VariableLink>(&log, 1));
        CHECK(scene.FailsWith(Code::FunctionVariableUnmapped, call, "speed"));
    }

    {
        CompileScene scene(env);
        fill(scene);
        const VariableLink missing[] = {{"speed", "gone"}, log};
        const Guid call = scene.Call(1, LibraryId, missing);
        CHECK(scene.FailsWith(Code::UnknownVariable, call, "gone"));
    }

    {
        CompileScene scene(env);
        fill(scene);
        const VariableLink wide[] = {{"speed", "wide"}, log};
        const Guid call = scene.Call(1, LibraryId, wide);
        CHECK(scene.FailsWith(Code::VariableTypeMismatch, call, "wide"));
    }
}

// 에셋을 여러 번 건너면 이음을 차례로 거친다. 부른 rig로 되돌아와도 된다.
TEST(ControlRigFunctionAsset_FollowsTheLinksOfEveryRig) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene distant(env);
    FunctionGraph set(distant, 1);
    set.SetNumber(set.Set("c"), "Value", 7.0);
    set.Store();
    const VariableLink toDistant{"c", "b"};
    const VariableLink toMain{"a", "b"};
    GraphScene middle(env);
    FunctionGraph pass(middle, 1);
    pass.Join(pass.Call(1, OtherId, Span<const VariableLink>(&toDistant, 1)));
    // 부른 rig의 함수도 다른 rig의 것이라 이음이 있어야 한다.
    pass.Join(pass.Call(5, RigAssetId, Span<const VariableLink>(&toMain, 1)));
    pass.Store();
    const Library functions(middle, &distant);
    CompileScene scene(env);
    scene.functions = &functions;
    scene.AddVariable("a", RigValueType::Float);
    scene.AddVariable("used", RigValueType::Float);
    FunctionGraph own(scene, 5);
    const Guid add = own.Add("Test.Add");
    own.Connect(own.Get("a"), "Value", add, "A");
    own.SetNumber(add, "B", 1.0);
    own.Connect(add, "Result", own.Set("a"), "Value");
    own.Store();
    const VariableLink link{"b", "used"};
    (void)scene.Call(1, LibraryId, Span<const VariableLink>(&link, 1));
    scene.Log(scene.Get("used", RigValueType::Float), "Value");
    scene.Log(scene.Get("a", RigValueType::Float), "Value");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(8.0, 0.0));
}

// 두 rig가 서로 부르는 것은 된다. 함수가 돌아오면 오류다.
TEST(ControlRigFunctionAsset_FindsCyclesThroughRigs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph there(library, 1);
    there.name = "There";
    there.Join(there.Call(1, RigAssetId));
    there.Store();
    const Library functions(library);
    CompileScene scene(env);
    scene.functions = &functions;
    FunctionGraph here(scene, 1);
    const Guid leave = here.Join(here.Call(1, LibraryId));
    here.Store();
    (void)scene.Call(1);
    CHECK(scene.FailsWith(Code::FunctionCycle, leave));
    CHECK(SaysOnce(scene, "In the function 'There': "));
}

} // namespace rocks::rig_tools_test
