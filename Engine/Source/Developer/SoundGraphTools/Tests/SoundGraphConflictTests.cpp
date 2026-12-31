#include "SoundGraphMemberTestScene.h"

#include <Base/InitializerList.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// 노드 여럿이 함께 만드는 오류의 자리 시험이다(Docs/Design/AudioSystem 3.68.1절): 출력 노드 둘,
// 겹친 이름, 어긋난 변수, 순환은 관련된 노드 모두에 나고 다른 노드에는 나지 않는다. 노드 id의
// 순서를 바꿔도 같다.
namespace sound_graph_conflict_tests_file {

using namespace sound_graph_tools_test_env;
using namespace sound_graph_member_test_scene;

namespace {

// 뒤에 만든 노드의 id가 앞서게 하는 시작 번호다.
constexpr uint64 LateIds = 1000;

// code 오류가 정확히 expected 노드마다 하나씩인가.
bool OnlyAt(const nodegraph::GraphDiagnosticList& diagnostics, SoundGraphDiagnosticCode code,
            std::initializer_list<Guid> expected) noexcept {
    usize found = 0;
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        found += diagnostic.code == static_cast<uint32>(code) ? 1 : 0;
    }

    for (const Guid& node : expected) {
        usize here = 0;
        for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
            here += diagnostic.code == static_cast<uint32>(code) && diagnostic.node == node ? 1 : 0;
        }

        if (here != 1) {
            return false;
        }
    }

    return found == expected.size();
}

// 컴파일이 실패하고 code가 정확히 expected에만 있는가.
bool FailsAt(SoundDocument& document, SoundGraphDiagnosticCode code,
             std::initializer_list<Guid> expected) noexcept {
    nodegraph::GraphDiagnosticList diagnostics(document.env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    return document.ready && !compiled && compiled.Error() == ErrorCode::InvalidArgument &&
           OnlyAt(diagnostics, code, expected);
}

bool ProblemsAt(const Array<SoundPatchInterfaceProblem>& problems, SoundGraphDiagnosticCode code,
                std::initializer_list<Guid> expected) noexcept {
    if (problems.Size() != expected.size()) {
        return false;
    }

    for (const Guid& node : expected) {
        bool found = false;
        for (const SoundPatchInterfaceProblem& problem : problems) {
            found = found || (problem.code == code && problem.node == node);
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

// pin의 값을 mono 출력으로 보낸다(Float → Audio 자동 변환).
void SendToOutput(SoundDocument& document, Guid from, StringView pin) noexcept {
    const Guid gain = document.Add("Sound.Gain");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(from, pin, gain, "In");
    document.Connect(gain, "Out", output, "Out 0");
}

} // namespace

// 출력 노드가 셋이면 셋 모두의 오류다. 형식이 달라도, id가 앞이어도 뒤여도 같다.
TEST(SoundGraphConflicts_EveryOutputNode) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    for (const bool late : {false, true}) {
        SoundDocument document(env);
        document.nextId = late ? LateIds : 0;
        const Guid first = document.Add("Sound.Output.Stereo");
        document.nextId = late ? 0 : LateIds;
        const Guid second = document.Add("Sound.Output.Mono");
        const Guid third = document.Add("Sound.Output.Stereo");
        (void)document.Add("Sound.OnPlay");
        CHECK(FailsAt(document, SoundGraphDiagnosticCode::DuplicateOutput, {first, second, third}));
    }
}

// 겹친 이름: 입력은 입력끼리, 값 출력은 값 출력끼리 본다. 합친 입력(같은 이름과 값)도 화면에는 따로
// 있으므로 모두 표시한다.
TEST(SoundGraphConflicts_EveryNodeWithTheName) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    for (const bool late : {false, true}) {
        SoundDocument document(env);
        (void)document.Add("Sound.Output.Mono");
        document.nextId = late ? LateIds : 100;
        const Guid level = document.AddInput("Sound.Input.Float", "Level", 1.0f);
        const Guid same = document.AddInput("Sound.Input.Float", "Level", 1.0f);
        document.nextId = late ? 100 : LateIds;
        const Guid other = document.AddInput("Sound.Input.Float", "Level", 2.0f);
        (void)document.AddInput("Sound.Input.Float", "Speed", 1.0f);
        CHECK(
            FailsAt(document, SoundGraphDiagnosticCode::DuplicateInputName, {level, same, other}));
    }

    SoundDocument outputs(env);
    (void)outputs.Add("Sound.Output.Mono");
    const Guid level = outputs.AddInput("Sound.Input.Float", "Level", 1.0f);
    const Guid first = outputs.Add("Sound.ValueOutput.Float", NamedOutput(env, "Level"));
    const Guid second = outputs.Add("Sound.ValueOutput.Float", NamedOutput(env, "Level"));
    const Guid third = outputs.Add("Sound.ValueOutput.Float", NamedOutput(env, "Peak"));
    outputs.Connect(level, "Value", first, "Value");
    outputs.Connect(level, "Value", second, "Value");
    outputs.Connect(level, "Value", third, "Value");
    CHECK(FailsAt(outputs, SoundGraphDiagnosticCode::DuplicateOutputName, {first, second}));

    // 입력과 값 출력은 이름이 같아도 된다.
    SoundDocument both(env);
    (void)both.Add("Sound.Output.Mono");
    const Guid in = both.AddInput("Sound.Input.Float", "Level", 1.0f);
    const Guid out = both.Add("Sound.ValueOutput.Float", NamedOutput(env, "Level"));
    both.Connect(in, "Value", out, "Value");
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(both.Compile(diagnostics, {}) && diagnostics.items.IsEmpty());
}

// 합친 입력의 다른 오류도 화면에 보이는 노드 모두에 난다.
TEST(SoundGraphConflicts_MergedInputsShareErrors) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    (void)document.Add("Sound.Output.Mono");
    const Guid first = document.AddInput("Sound.Input.Bool", "OnPlay", 0.0f);
    const Guid second = document.AddInput("Sound.Input.Bool", "OnPlay", 0.0f);
    CHECK(FailsAt(document, SoundGraphDiagnosticCode::ReservedInputName, {first, second}));
}

// 어긋난 변수는 그 변수의 노드 모두, Set이 둘이면 Set 노드 모두다. 다른 변수에는 나지 않는다.
TEST(SoundGraphConflicts_EveryNodeOfTheVariable) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    for (const bool late : {false, true}) {
        SoundDocument document(env);
        document.nextId = late ? LateIds : 0;
        const Guid get = document.Add("Sound.VariableGet.Float", NamedVariable(env, "v", 1.0f));
        const Guid delayed =
            document.Add("Sound.VariableGetDelayed.Float", NamedVariable(env, "v", 1.0f));
        document.nextId = late ? 0 : LateIds;
        const Guid set = document.Add("Sound.VariableSet.Float", NamedVariable(env, "v", 2.0f));
        (void)document.Add("Sound.VariableGet.Float", NamedVariable(env, "w", 2.0f));
        SendToOutput(document, get, "Value");
        CHECK(FailsAt(document, SoundGraphDiagnosticCode::VariableMismatch, {get, delayed, set}));
    }

    SoundDocument sets(env);
    const Guid get = sets.Add("Sound.VariableGet.Float", NamedVariable(env, "v", 1.0f));
    const Guid first = sets.Add("Sound.VariableSet.Float", NamedVariable(env, "v", 1.0f));
    const Guid second = sets.Add("Sound.VariableSet.Float", NamedVariable(env, "v", 1.0f));
    (void)sets.Add("Sound.VariableSet.Float", NamedVariable(env, "w", 1.0f));
    SendToOutput(sets, get, "Value");
    CHECK(FailsAt(sets, SoundGraphDiagnosticCode::VariableMultipleSet, {first, second}));
}

// 순환은 고리 위의 노드 모두(Reroute 포함)다. 고리로 들어가거나 고리에서 나오는 노드, 두 고리
// 사이의 노드에는 나지 않는다.
TEST(SoundGraphConflicts_EveryNodeOnTheCycle) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    for (const bool late : {false, true}) {
        SoundDocument document(env);
        const Guid source = document.AddInput("Sound.Input.Float", "Source", 1.0f);
        // 고리 뒤의 노드가 가장 작은 id여도 자리가 바뀌지 않는다.
        document.nextId = late ? LateIds : 100;
        const Guid mix = document.Add("Sound.Add.Float");
        const Guid back = document.Add("Sound.Add.Float");
        const Guid turn = document.Add(nodegraph::RerouteNodeTypeName);
        document.nextId = late ? 100 : LateIds;
        const Guid between = document.Add("Sound.Add.Float");
        const Guid self = document.Add("Sound.Add.Float");
        document.Connect(source, "Value", mix, "A");
        document.Connect(back, "Out", mix, "B");
        document.Connect(mix, "Out", turn, "In");
        document.Connect(turn, "Out", back, "A");
        document.Connect(back, "Out", between, "A");
        document.Connect(between, "Out", self, "A");
        document.Connect(self, "Out", self, "B");
        SendToOutput(document, self, "Out");
        CHECK(FailsAt(document, SoundGraphDiagnosticCode::Cycle, {mix, back, turn, self}));
    }
}

// 변수로 도는 고리: 런타임 노드 사이의 Set과 Get도 고리 위의 노드다. 같은 변수의 다른 Get은 아니다.
// Get Delayed로 바꾸면 고리가 아니다.
TEST(SoundGraphConflicts_CycleThroughVariable) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    for (const bool delayed : {false, true}) {
        SoundDocument document(env);
        const Guid get = document.Add(delayed ? StringView("Sound.VariableGetDelayed.Float")
                                              : StringView("Sound.VariableGet.Float"),
                                      NamedVariable(env, "v", 1.0f));
        const Guid add = document.Add("Sound.Add.Float");
        const Guid set = document.Add("Sound.VariableSet.Float", NamedVariable(env, "v", 1.0f));
        const Guid other = document.Add("Sound.VariableGet.Float", NamedVariable(env, "v", 1.0f));
        document.Connect(get, "Value", add, "A");
        document.Connect(add, "Out", set, "Value");
        SendToOutput(document, other, "Value");
        if (delayed) {
            nodegraph::GraphDiagnosticList diagnostics(env.allocator);
            CHECK(document.ready && document.Compile(diagnostics, {}) &&
                  diagnostics.items.IsEmpty());
        } else {
            CHECK(FailsAt(document, SoundGraphDiagnosticCode::Cycle, {get, add, set}));
        }
    }

    // 런타임 노드 없이 도는 고리다.
    SoundDocument alias(env);
    const Guid get = alias.Add("Sound.VariableGet.Float", NamedVariable(env, "v", 1.0f));
    const Guid set = alias.Add("Sound.VariableSet.Float", NamedVariable(env, "v", 1.0f));
    alias.Connect(get, "Value", set, "Value");
    const Guid other = alias.Add("Sound.VariableGet.Float", NamedVariable(env, "v", 1.0f));
    SendToOutput(alias, other, "Value");
    CHECK(FailsAt(alias, SoundGraphDiagnosticCode::Cycle, {get, set}));
}

// 출력에 닿지 않아 빠지는 고리는 앞처럼 NodePruned 경고다(프로그램에 들지 않는다).
TEST(SoundGraphConflicts_PrunedCycleCompiles) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    (void)document.Add("Sound.Output.Mono");
    const Guid first = document.Add("Sound.Add.Float");
    const Guid second = document.Add("Sound.Add.Float");
    document.Connect(first, "Out", second, "A");
    document.Connect(second, "Out", first, "A");
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(document.ready && document.Compile(diagnostics, {}));
    CHECK(OnlyAt(diagnostics, SoundGraphDiagnosticCode::NodePruned, {first, second}));
    CHECK(diagnostics.items.Size() == 2);
}

// 한 번의 컴파일에서 빌더 오류가 여럿이면 저마다 자기 코드다. 앞 오류의 코드와 자리를 되풀이하지
// 않는다.
TEST(SoundGraphConflicts_BuilderErrorsKeepTheirCodes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    for (const bool late : {false, true}) {
        SoundDocument document(env);
        (void)document.Add("Sound.Output.Mono");
        document.nextId = late ? LateIds : 100;
        const Guid reserved = document.AddInput("Sound.Input.Bool", "OnPlay", 0.0f);
        document.nextId = late ? 100 : LateIds;
        // 이름 붙은 입력이 한도보다 많다(예약된 이름은 세지 않는다).
        char name[] = "Input AAA";
        const usize digits = sizeof(name) - 4;
        for (uint32 index = 0; index <= MaxSoundGraphInputs; ++index) {
            name[digits] = static_cast<char>('A' + index / 26 % 26);
            name[digits + 1] = static_cast<char>('A' + index % 26);
            (void)document.AddInput("Sound.Input.Float", StringView(name, sizeof(name) - 1), 0.0f);
        }

        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!document.Compile(diagnostics, {}));
        CHECK(OnlyAt(diagnostics, SoundGraphDiagnosticCode::ReservedInputName, {reserved}));
        // 한도는 그래프 전체의 오류라 노드 없이 한 번이다.
        CHECK(OnlyAt(diagnostics, SoundGraphDiagnosticCode::TooManyInputs, {Guid{}}));
    }
}

// Patch interface: 입력 형식 노드 둘, 겹친 핀 이름은 관련된 노드 모두다. 쓰는 핀은 앞처럼 하나다.
TEST(SoundGraphConflicts_PatchInterface) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    Array<SoundPatchInterfacePin> pins(env.allocator);
    Array<SoundPatchInterfaceProblem> problems(env.allocator);

    SoundDocument formats(env);
    const Guid stereo = formats.Add("Sound.InputFormat.Stereo");
    const Guid mono = formats.Add("Sound.InputFormat.Mono");
    REQUIRE(formats.ready);
    REQUIRE(CollectSoundGraphPatchInterface(formats.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    CHECK(ProblemsAt(problems, SoundGraphDiagnosticCode::DuplicateInputFormat, {stereo, mono}));
    CHECK(pins.Size() == 2 && pins[0].node == stereo && pins[1].node == stereo);

    // 입력 둘(합쳐지는 것 포함)과 값 출력 하나가 한 이름이다.
    SoundDocument names(env);
    const Guid first = names.AddInput("Sound.Input.Float", "Amount", 1.0f);
    const Guid same = names.AddInput("Sound.Input.Float", "Amount", 1.0f);
    const Guid other = names.AddInput("Sound.Input.Float", "Amount", 2.0f);
    const Guid out = names.Add("Sound.ValueOutput.Float", NamedOutput(env, "Amount"));
    (void)names.AddInput("Sound.Input.Float", "Speed", 1.0f);
    REQUIRE(names.ready);
    REQUIRE(CollectSoundGraphPatchInterface(names.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    CHECK(ProblemsAt(problems, SoundGraphDiagnosticCode::PatchPinNameClash,
                     {first, same, other, out}));
    CHECK(pins.Size() == 2 && pins[0].node == first && pins[1].name == "Speed");

    // Patch 검사도 같은 자리다.
    REQUIRE(
        nodegraph::CanonicalizeGraphDocument(names.document, nullptr, env.names, env.allocator));
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    const SoundGraphCompileInput input{names.document,   env.registry, env.catalog, env.names, {},
                                       SoundTestAssetId, false,        {},          {},        {}};
    CHECK(!CheckSoundGraphPatch(input, env.allocator, diagnostics));
    CHECK(OnlyAt(diagnostics, SoundGraphDiagnosticCode::PatchPinNameClash,
                 {first, same, other, out}));
}

// 접힌 노드의 출력을 자기 입력에 이으면 순환이다. 안에서 계산하면 안의 노드에, 지나가기만 하면
// 접힌 노드와 그 안의 Reroute에 난다. 주 그래프든 Patch든 같다.
TEST(SoundGraphConflicts_CollapsedNodeThatFeedsItself) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const Guid subId{0x534e44535542475aull, 7};
    for (const bool computes : {true, false}) {
        SoundDocument document(env);
        const Guid collapsed = document.Add(nodegraph::CollapsedNodeTypeName);
        nodegraph::Graph sub(env.allocator);
        sub.id = subId;
        sub.role = nodegraph::GraphRole::Collapsed;
        sub.ownerNode = collapsed;
        nodegraph::GraphBoundaryPin pin;
        pin.type = env.Intern("Float");
        pin.key = env.Intern("In0");
        REQUIRE(sub.inputs.TryPushBack(pin));
        pin.key = env.Intern("Out0");
        REQUIRE(sub.outputs.TryPushBack(pin));
        REQUIRE(document.document.graphs.TryPushBack(Move(sub)));
        const Array<uint8> none(env.allocator);
        const Guid entry = document.AddTo(subId, nodegraph::GraphInputNodeTypeName, none,
                                          nodegraph::BoundarySchemaVersion);
        const Guid exit = document.AddTo(subId, nodegraph::GraphOutputNodeTypeName, none,
                                         nodegraph::BoundarySchemaVersion);
        const Guid inside = document.AddTo(
            subId, computes ? StringView("Sound.Add.Float") : nodegraph::RerouteNodeTypeName, none);
        document.ConnectIn(subId, entry, "In0", inside, computes ? "A" : "In");
        document.ConnectIn(subId, inside, "Out", exit, "Out0");
        document.Connect(collapsed, "Out0", collapsed, "In0");
        SendToOutput(document, collapsed, "Out0");
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(document.ready && !document.Compile(diagnostics, {}));
        CHECK(computes ? OnlyAt(diagnostics, SoundGraphDiagnosticCode::Cycle, {inside})
                       : OnlyAt(diagnostics, SoundGraphDiagnosticCode::Cycle, {collapsed, inside}));
        for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
            CHECK((diagnostic.graph == subId) == (diagnostic.node == inside));
        }

        // interface를 모으는 쪽은 펼치지 못한 그래프만 알린다.
        Array<SoundPatchInterfacePin> pins(env.allocator);
        Array<SoundPatchInterfaceProblem> problems(env.allocator);
        REQUIRE(CollectSoundGraphPatchInterface(document.document, env.catalog, env.names,
                                                env.allocator, pins, problems));
        CHECK(computes
                  ? problems.IsEmpty()
                  : ProblemsAt(problems, SoundGraphDiagnosticCode::Cycle, {collapsed, inside}));
    }
}

} // namespace sound_graph_conflict_tests_file
