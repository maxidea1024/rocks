#include "SoundGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <SoundGraphTools/SoundGraphProbeTable.h>

// AU10h4c 출력 핀의 출처 테이블 시험이다(Docs/Design/AudioSystem 3.60b.4절): 노드·그래프 입력·고정
// 값, Reroute·접은 그래프의 안팎·합친 입력·변수·Patch 호출, 가지치기로 빠진 노드, 이어지지 않은
// 출력, 프로그램 byte가 그대로인 것.
using namespace rocks;
namespace sound_graph_probe_table_tests_file {

using namespace rocks::soundgraph;
using namespace sound_graph_tools_test_env;

namespace {

constexpr Guid SubGraphId{0x534e445052425355ull, 1};
constexpr Guid PatchAssetId{0x534e445052425041ull, 1};
constexpr float InputLevel = 0.5f;
constexpr float FixedLevel = 0.25f;

struct Compiled {
    explicit Compiled(Allocator& allocator) noexcept : table(allocator) {
    }

    SharedPtr<const SoundGraphProgram> program;
    SoundGraphProbeTable table;
};

bool Compile(SoundDocument& document, Compiled& out,
             const SoundGraphPatchProvider* patches = nullptr) noexcept {
    SoundToolsEnv& env = document.env;
    if (!document.ready || !nodegraph::CanonicalizeGraphDocument(document.document, nullptr,
                                                                 env.names, env.allocator)) {
        return false;
    }

    const SoundGraphCompileInput input{document.document,
                                       env.registry,
                                       env.catalog,
                                       env.names,
                                       {},
                                       SoundTestAssetId,
                                       false,
                                       {},
                                       {},
                                       {},
                                       patches};
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto plain = CompileSoundGraph(input, env.allocator, diagnostics);
    const usize reported = diagnostics.items.Size();
    diagnostics.items.Clear();
    auto compiled = CompileSoundGraph(input, env.allocator, diagnostics, &out.table);
    if (!plain || !compiled || diagnostics.items.Size() != reported) {
        return false;
    }

    out.program = compiled.Value();
    // 테이블을 만들어도 프로그램과 진단은 같다.
    Array<uint8> left(env.allocator);
    Array<uint8> right(env.allocator);
    if (!WriteSoundGraphProgram(*plain.Value(), left) ||
        !WriteSoundGraphProgram(*compiled.Value(), right) || left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// pin이 type 종류 런타임 노드의 출력을 가리키는지다.
bool IsNode(const Compiled& compiled, SoundToolsEnv& env, Guid node, StringView pin,
            StringView type) noexcept {
    const SoundGraphPinOrigin* origin = compiled.table.Find(node, env.Intern(pin));
    return origin != nullptr && !origin->fixed &&
           origin->probe.kind == SoundGraphProbeKind::NodeOutput &&
           origin->probe.node < compiled.program->Nodes().Size() &&
           compiled.program->Nodes()[origin->probe.node].type->id == type;
}

bool IsInput(const Compiled& compiled, SoundToolsEnv& env, Guid node, StringView pin,
             StringView name) noexcept {
    const SoundGraphPinOrigin* origin = compiled.table.Find(node, env.Intern(pin));
    return origin != nullptr && !origin->fixed &&
           origin->probe.kind == SoundGraphProbeKind::GraphInput &&
           compiled.program->Inputs()[origin->probe.output].name.View() == name;
}

bool SamePlace(const Compiled& compiled, SoundToolsEnv& env, Guid left, StringView leftPin,
               Guid right, StringView rightPin) noexcept {
    const SoundGraphPinOrigin* a = compiled.table.Find(left, env.Intern(leftPin));
    const SoundGraphPinOrigin* b = compiled.table.Find(right, env.Intern(rightPin));
    return a != nullptr && b != nullptr && a->fixed == b->fixed && a->probe.kind == b->probe.kind &&
           a->probe.node == b->probe.node && a->probe.output == b->probe.output;
}

Array<uint8> VariableRecord(SoundToolsEnv& env, StringView name) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph probe table test variable was not assigned");
    }

    return env.Save(properties);
}

Array<uint8> ConstantRecord(SoundToolsEnv& env, float value) noexcept {
    SoundConstantProperties properties(env.objects.ObjectAllocator());
    properties.floatValue = value;
    return env.Save(properties);
}

} // namespace

// 노드 출력, 그래프 입력, 상수, Reroute, 이어지지 않은 출력, 가지치기로 빠진 노드다.
TEST(SoundGraphProbeTable_NodesInputsAndConstants) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid reroute = document.AddTo(SoundMainGraphId, nodegraph::RerouteNodeTypeName,
                                        Array<uint8>(env.allocator));
    const Guid gain = document.Add("Sound.Gain");
    const Guid level = document.AddInput("Sound.Input.Float", "Level", InputLevel);
    const Guid second = document.Add("Sound.Gain");
    const Guid constant = document.Add("Sound.Constant.Float", ConstantRecord(env, FixedLevel));
    const Guid player = document.Add("Sound.ClipPlayer.Mono");
    const Guid onPlay = document.Add("Sound.OnPlay");
    const Guid unused = document.Add("Sound.Constant.Float", ConstantRecord(env, 1.0f));
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(sine, "Audio", reroute, "In");
    document.Connect(reroute, "Out", gain, "In");
    document.Connect(level, "Value", gain, "Gain");
    document.Connect(gain, "Out", second, "In");
    document.Connect(constant, "Value", second, "Gain");
    document.Connect(second, "Out", output, "Out 0");
    document.Connect(onPlay, "On Play", player, "Play");
    Compiled compiled(env.allocator);
    REQUIRE(Compile(document, compiled));

    CHECK(IsNode(compiled, env, sine, "Audio", "Sound.Oscillator"));
    CHECK(SamePlace(compiled, env, sine, "Audio", reroute, "Out"));
    CHECK(IsNode(compiled, env, gain, "Out", "Sound.Gain"));
    CHECK(!SamePlace(compiled, env, gain, "Out", second, "Out"));
    CHECK(IsInput(compiled, env, level, "Value", "Level"));
    const SoundGraphPinOrigin* fixed = compiled.table.Find(constant, env.Intern("Value"));
    REQUIRE(fixed != nullptr);
    CHECK(fixed->fixed && fixed->type == SoundPinType::Float &&
          ReadFixedSoundValue(*compiled.program, fixed->value).number ==
              static_cast<double>(FixedLevel));
    // 아무 데도 이어지지 않은 출력도 도는 노드면 본다.
    CHECK(IsNode(compiled, env, player, "On Finished", "Sound.ClipPlayer"));
    CHECK(compiled.table.Find(unused, env.Intern("Value")) == nullptr);
    CHECK(compiled.table.Find(gain, env.Intern("Missing")) == nullptr);
    CHECK(compiled.table.Find(Guid{1, 1}, env.Intern("Out")) == nullptr);
    // 정렬되어 있고 겹치지 않는다.
    for (usize index = 1; index < compiled.table.origins.Size(); ++index) {
        const SoundGraphPinOrigin& before = compiled.table.origins[index - 1];
        const SoundGraphPinOrigin& here = compiled.table.origins[index];
        CHECK(!GuidLess(here.node, before.node));
        CHECK(before.node != here.node || before.pin != here.pin);
    }
}

// 접은 노드의 출력, 안쪽 경계 노드의 출력, 안쪽 노드, 안팎에 둔 같은 입력이다.
TEST(SoundGraphProbeTable_CollapsedGraphs) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid outer = document.AddInput("Sound.Input.Float", "Level", InputLevel);
    const Guid convert = document.Add("Sound.Convert.FloatToAudio");
    const Guid output = document.Add("Sound.Output.Mono");
    const Guid collapsed = document.Add(nodegraph::CollapsedNodeTypeName);
    nodegraph::Graph sub(env.allocator);
    sub.id = SubGraphId;
    sub.role = nodegraph::GraphRole::Collapsed;
    sub.ownerNode = collapsed;
    const auto boundary = [&](StringView key) noexcept {
        nodegraph::GraphBoundaryPin pin;
        pin.key = env.Intern(key);
        pin.type = env.Intern("Audio");
        return pin;
    };
    REQUIRE(sub.inputs.TryPushBack(boundary("In0")));
    REQUIRE(sub.outputs.TryPushBack(boundary("Out0")));
    REQUIRE(document.document.graphs.TryPushBack(Move(sub)));
    const Array<uint8> none(env.allocator);
    const Guid subIn = document.AddTo(SubGraphId, nodegraph::GraphInputNodeTypeName, none,
                                      nodegraph::BoundarySchemaVersion);
    const Guid subOut = document.AddTo(SubGraphId, nodegraph::GraphOutputNodeTypeName, none,
                                       nodegraph::BoundarySchemaVersion);
    const Guid gain = document.AddTo(SubGraphId, "Sound.Gain", none);
    const Guid inner =
        document.AddTo(SubGraphId, "Sound.Input.Float", document.Find(outer)->properties.bytes);
    document.ConnectIn(SubGraphId, subIn, "In0", gain, "In");
    document.ConnectIn(SubGraphId, inner, "Value", gain, "Gain");
    document.ConnectIn(SubGraphId, gain, "Out", subOut, "Out0");
    document.Connect(outer, "Value", convert, "In");
    document.Connect(convert, "Out", collapsed, "In0");
    document.Connect(collapsed, "Out0", output, "Out 0");
    Compiled compiled(env.allocator);
    REQUIRE(Compile(document, compiled));

    CHECK(IsNode(compiled, env, collapsed, "Out0", "Sound.Gain"));
    CHECK(SamePlace(compiled, env, collapsed, "Out0", gain, "Out"));
    CHECK(SamePlace(compiled, env, subIn, "In0", convert, "Out"));
    CHECK(IsInput(compiled, env, outer, "Value", "Level"));
    CHECK(SamePlace(compiled, env, outer, "Value", inner, "Value"));
}

// 이어지지 않은 경계 핀의 기본값은 고정 값이다. 기본값이 없거나 값이 없는 타입이면 출처가 없다.
TEST(SoundGraphProbeTable_BoundaryDefaults) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid output = document.Add("Sound.Output.Mono");
    const Guid collapsed = document.Add(nodegraph::CollapsedNodeTypeName);
    const Guid outerGain = document.Add("Sound.Gain");
    nodegraph::Graph sub(env.allocator);
    sub.id = SubGraphId;
    sub.role = nodegraph::GraphRole::Collapsed;
    sub.ownerNode = collapsed;
    const auto boundary = [&](StringView key, StringView type) noexcept {
        nodegraph::GraphBoundaryPin pin;
        pin.key = env.Intern(key);
        pin.type = env.Intern(type);
        return pin;
    };
    REQUIRE(sub.inputs.TryPushBack(boundary("Level", "Float")));
    REQUIRE(sub.inputs.TryPushBack(boundary("Plain", "Float")));
    REQUIRE(sub.outputs.TryPushBack(boundary("Out0", "Audio")));
    REQUIRE(sub.outputs.TryPushBack(boundary("Fixed", "Float")));
    REQUIRE(document.document.graphs.TryPushBack(Move(sub)));
    const Array<uint8> none(env.allocator);
    const Guid subIn = document.AddTo(SubGraphId, nodegraph::GraphInputNodeTypeName, none,
                                      nodegraph::BoundarySchemaVersion);
    const Guid subOut = document.AddTo(SubGraphId, nodegraph::GraphOutputNodeTypeName, none,
                                       nodegraph::BoundarySchemaVersion);
    const Guid sine = document.AddTo(SubGraphId, "Sound.Oscillator.Sine", none);
    const Guid gain = document.AddTo(SubGraphId, "Sound.Gain", none);
    const Guid plain = document.AddTo(SubGraphId, "Sound.Gain", none);
    document.ConnectIn(SubGraphId, sine, "Audio", gain, "In");
    document.ConnectIn(SubGraphId, subIn, "Level", gain, "Gain");
    document.ConnectIn(SubGraphId, gain, "Out", plain, "In");
    document.ConnectIn(SubGraphId, subIn, "Plain", plain, "Gain");
    document.ConnectIn(SubGraphId, plain, "Out", subOut, "Out0");
    document.Connect(collapsed, "Out0", outerGain, "In");
    document.Connect(collapsed, "Fixed", outerGain, "Gain");
    document.Connect(outerGain, "Out", output, "Out 0");
    SoundPinValue level(env.objects.ObjectAllocator());
    level.floatValue = FixedLevel;
    document.SetValue(collapsed, "Level", level);
    level.floatValue = InputLevel;
    document.SetValue(subOut, "Fixed", level);
    Compiled compiled(env.allocator);
    REQUIRE(Compile(document, compiled));

    const auto fixedAt = [&](Guid node, StringView pin) noexcept {
        const SoundGraphPinOrigin* origin = compiled.table.Find(node, env.Intern(pin));
        return origin != nullptr && origin->fixed && origin->type == SoundPinType::Float
                   ? origin->value.floatValue
                   : -1.0f;
    };
    CHECK(fixedAt(subIn, "Level") == FixedLevel);
    CHECK(fixedAt(collapsed, "Fixed") == InputLevel);
    CHECK(compiled.table.Find(subIn, env.Intern("Plain")) == nullptr);
    CHECK(IsNode(compiled, env, collapsed, "Out0", "Sound.Gain"));
}

// 변수 Get은 그 변수에 값을 넣는 곳, Patch 호출의 출력은 Patch 안의 노드를 가리킨다.
TEST(SoundGraphProbeTable_VariablesAndPatches) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument patch(env);
    const Guid patchSine = patch.Add("Sound.Oscillator.Sine");
    SoundGraphOutputProperties outputs(env.objects.ObjectAllocator());
    REQUIRE(outputs.name.TryAssign("Tone"));
    const Guid patchOutput = patch.Add("Sound.ValueOutput.Audio", env.Save(outputs));
    patch.Connect(patchSine, "Audio", patchOutput, "Value");
    REQUIRE(patch.ready && nodegraph::CanonicalizeGraphDocument(patch.document, nullptr, env.names,
                                                                env.allocator));
    SoundGraphPatchSources sources(env.allocator);
    REQUIRE(sources.Add(PatchAssetId, "/Game/Sounds/Tone", patch.document));

    SoundDocument document(env);
    document.nextId = 100;
    SoundPatchProperties call(env.objects.ObjectAllocator());
    call.patch = AssetId{PatchAssetId};
    SoundPatchPin tone(env.objects.ObjectAllocator());
    tone.type = static_cast<int32>(SoundPinType::Audio);
    REQUIRE(tone.name.TryAssign("Tone") && call.outputs.TryPushBack(Move(tone)));
    const Guid caller = document.Add("Sound.Patch", env.Save(call));
    const Guid gain = document.Add("Sound.Gain");
    const Guid level = document.AddInput("Sound.Input.Float", "Level", InputLevel);
    const Guid set = document.Add("Sound.VariableSet.Float", VariableRecord(env, "v"));
    const Guid get = document.Add("Sound.VariableGet.Float", VariableRecord(env, "v"));
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(level, "Value", set, "Value");
    document.Connect(get, "Value", gain, "Gain");
    document.Connect(caller, "Tone", gain, "In");
    document.Connect(gain, "Out", output, "Out 0");
    Compiled compiled(env.allocator);
    REQUIRE(Compile(document, compiled, &sources));

    CHECK(IsNode(compiled, env, caller, "Tone", "Sound.Oscillator"));
    CHECK(SamePlace(compiled, env, get, "Value", level, "Value"));
    CHECK(IsNode(compiled, env, gain, "Out", "Sound.Gain"));
    // Patch 문서의 노드는 이 문서의 것이 아니다.
    CHECK(compiled.table.Find(patchSine, env.Intern("Audio")) == nullptr);
    CHECK(compiled.table.IsSame(compiled.table));
    // 이어지지 않은 호출 출력은 출처가 없거나 Patch 안의 노드다. 엉뚱한 노드를 가리키지 않는다.
    SoundDocument unlinked(env);
    unlinked.nextId = 200;
    const Guid lone = unlinked.Add("Sound.Patch", env.Save(call));
    const Guid sine = unlinked.Add("Sound.Oscillator.Sine");
    const Guid end = unlinked.Add("Sound.Output.Mono");
    unlinked.Connect(sine, "Audio", end, "Out 0");
    Compiled other(env.allocator);
    REQUIRE(Compile(unlinked, other, &sources));
    const SoundGraphPinOrigin* tone0 = other.table.Find(lone, env.Intern("Tone"));
    CHECK(tone0 == nullptr || !SamePlace(other, env, lone, "Tone", sine, "Audio"));
    CHECK(!compiled.table.IsSame(other.table));
}

// 한 블록 늦게 읽는 변수는 실제 노드다. 타입이 다른 값을 넣은 변수는 변환 노드를 가리킨다.
TEST(SoundGraphProbeTable_VariableForms) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid count = document.AddInput("Sound.Input.Int", "Count", 2.0f);
    const Guid set = document.Add("Sound.VariableSet.Float", VariableRecord(env, "v"));
    const Guid get = document.Add("Sound.VariableGet.Float", VariableRecord(env, "v"));
    const Guid delayed = document.Add("Sound.VariableGetDelayed.Float", VariableRecord(env, "v"));
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid first = document.Add("Sound.Gain");
    const Guid second = document.Add("Sound.Gain");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(count, "Value", set, "Value");
    document.Connect(sine, "Audio", first, "In");
    document.Connect(get, "Value", first, "Gain");
    document.Connect(first, "Out", second, "In");
    document.Connect(delayed, "Value", second, "Gain");
    document.Connect(second, "Out", output, "Out 0");
    Compiled compiled(env.allocator);
    REQUIRE(Compile(document, compiled));

    CHECK(IsInput(compiled, env, count, "Value", "Count"));
    const SoundGraphPinOrigin* now = compiled.table.Find(get, env.Intern("Value"));
    const SoundGraphPinOrigin* late = compiled.table.Find(delayed, env.Intern("Value"));
    REQUIRE(now != nullptr && late != nullptr);
    CHECK(now->type == SoundPinType::Float && late->type == SoundPinType::Float);
    CHECK(!now->fixed && now->probe.kind == SoundGraphProbeKind::NodeOutput);
    CHECK(!late->fixed && late->probe.kind == SoundGraphProbeKind::NodeOutput);
    CHECK(!(now->probe == late->probe));
}

} // namespace sound_graph_probe_table_tests_file
