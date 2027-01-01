#include "SoundGraphToolsTestEnv.h"

#include <Core/Text/StringBuilder.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// AU10f9a SoundGraph Patch 컴파일 시험이다(Docs/Design/AudioSystem 3.57.46절): 펼친 결과가 손으로
// 펼친 문서와 같은 출력, 기본값 우선순위·두 번 변환, 같은 Patch 두 번 호출(변수 scope)·중첩,
// 가지치기, 별칭 고리·변환 노드 하나, 사본 출력 노드, 오류마다 음성과 진단 위치·접두, 표 모으기,
// CheckSoundGraphPatch, interface 모으기, 동적 핀.
namespace sound_graph_patch_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr Guid ClipAssetId{0x534e44434c495031ull, 1};
constexpr uint64 PatchIdHigh = 0x534e445041544348ull;
constexpr float VolumeDefault = 0.25f;
constexpr float BiasDefault = 0.125f;
constexpr float TwiceFactor = 2.0f;
constexpr float LevelDefault = 1.0f;
constexpr float PassDefault = 3.0f;
constexpr float CallDefault = 5.0f;
constexpr float OuterValue = 7.0f;
constexpr float TruncatedSource = 2.7f;
constexpr float CounterSteps[] = {1.0f, 10.0f};
constexpr uint32 CounterBlocks = 3;
constexpr uint32 CompareBlocks = 2;
// 깊이 상한을 하나 넘는 Patch 사슬 길이다.
constexpr uint32 DeepChain = MaxSoundPatchDepth + 1;
// 펼친 노드 상한을 넘기는 Patch 하나의 노드 수와 호출 수다.
constexpr uint32 LargePatchNodes = 2048;
constexpr uint32 LargeCalls = MaxExpandedSoundGraphNodes / LargePatchNodes + 1;

Guid PatchId(uint64 low) noexcept {
    return Guid{PatchIdHigh, low};
}

struct PinSpec {
    StringView name;
    SoundPinType type;
};

// Sound.Patch 노드 속성(Patch id·interface 사본)이다.
Array<uint8> CallRecord(SoundToolsEnv& env, Guid patch, Span<const PinSpec> inputs,
                        Span<const PinSpec> outputs) noexcept {
    SoundPatchProperties properties(env.objects.ObjectAllocator());
    properties.patch = AssetId{patch};
    bool ok = true;
    const auto append = [&](Span<const PinSpec> specs, Array<SoundPatchPin>& out) noexcept {
        for (const PinSpec& spec : specs) {
            SoundPatchPin pin(env.objects.ObjectAllocator());
            pin.type = static_cast<int32>(spec.type);
            ok = ok && pin.name.TryAssign(spec.name).IsOk() && out.TryPushBack(Move(pin)).IsOk();
        }
    };

    append(inputs, properties.inputs);
    append(outputs, properties.outputs);
    if (!ok) {
        platform::Fatal("Sound graph patch test call record was not built");
    }

    return env.Save(properties);
}

Array<uint8> OutputRecord(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphOutputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph patch test output name was not assigned");
    }

    return env.Save(properties);
}

Array<uint8> VariableRecord(SoundToolsEnv& env, StringView name) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph patch test variable name was not assigned");
    }

    return env.Save(properties);
}

SoundPinValue FloatValue(SoundToolsEnv& env, float value) noexcept {
    SoundPinValue pin(env.objects.ObjectAllocator());
    pin.floatValue = value;
    return pin;
}

// 정규 순서로 맞춘 Patch 문서를 공급자에 더한다.
void AddPatch(SoundGraphPatchSources& sources, Guid asset, StringView name,
              SoundDocument& patch) noexcept {
    if (!patch.ready ||
        !nodegraph::CanonicalizeGraphDocument(patch.document, nullptr, patch.env.names,
                                              patch.env.allocator) ||
        !sources.Add(asset, name, patch.document)) {
        platform::Fatal("Sound graph patch test patch was not added");
    }
}

SoundGraphCompileInput InputOf(SoundDocument& document, const SoundGraphPatchProvider* patches,
                               Span<const Guid> clips) noexcept {
    if (!nodegraph::CanonicalizeGraphDocument(document.document, nullptr, document.env.names,
                                              document.env.allocator)) {
        platform::Fatal("Sound graph patch test document was not canonicalized");
    }

    SoundToolsEnv& env = document.env;
    return SoundGraphCompileInput{document.document,
                                  env.registry,
                                  env.catalog,
                                  env.names,
                                  clips,
                                  SoundTestAssetId,
                                  false,
                                  {},
                                  {},
                                  {},
                                  patches};
}

Result<SharedPtr<const SoundGraphProgram>> CompileWith(SoundDocument& document,
                                                       const SoundGraphPatchProvider* patches,
                                                       nodegraph::GraphDiagnosticList& diagnostics,
                                                       Span<const Guid> clips = {}) noexcept {
    return CompileSoundGraph(InputOf(document, patches, clips), document.env.allocator,
                             diagnostics);
}

Result<void> CheckPatch(SoundDocument& patch, const SoundGraphPatchProvider* patches,
                        nodegraph::GraphDiagnosticList& diagnostics,
                        Span<const Guid> clips = {}) noexcept {
    return CheckSoundGraphPatch(InputOf(patch, patches, clips), patch.env.allocator, diagnostics);
}

UniquePtr<SoundGraphInstance> Instantiate(SharedPtr<const SoundGraphProgram> program,
                                          Allocator& allocator) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), SoundNodeEnvironment{}, allocator);
    if (!made) {
        platform::Fatal("Sound graph patch test instance was not created");
    }

    return Move(made.Value());
}

// 첫 블록의 첫 표본이다.
float FirstSample(SharedPtr<const SoundGraphProgram> program, Allocator& allocator) noexcept {
    UniquePtr<SoundGraphInstance> instance = Instantiate(Move(program), allocator);
    instance->RenderBlock();
    return instance->Output(0)[0];
}

// 값 → Gain(Float → Audio 자동 변환) → mono 출력이다(출력 표본 = 값).
void OutputValue(SoundDocument& document, Guid from, StringView pin) noexcept {
    const Guid gain = document.Add("Sound.Gain");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(from, pin, gain, "In");
    document.Connect(gain, "Out", output, "Out 0");
}

uint32 CountRuntimeNodes(const SoundGraphProgram& program, StringView id) noexcept {
    uint32 count = 0;
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        count += node.type->id == id ? 1 : 0;
    }

    return count;
}

uint32 CountConverters(const SoundGraphProgram& program, SoundPinType from,
                       SoundPinType to) noexcept {
    uint32 count = 0;
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        count += node.type->id == SoundConvertRuntimeId &&
                         node.settings.ints[0] == static_cast<int32>(from) &&
                         node.settings.ints[1] == static_cast<int32>(to)
                     ? 1
                     : 0;
    }

    return count;
}

// code 진단(Error) 하나를 찾는다. 없으면 null이다.
const nodegraph::GraphDiagnostic* FindDiagnostic(const nodegraph::GraphDiagnosticList& diagnostics,
                                                 SoundGraphDiagnosticCode code) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        if (diagnostic.code == static_cast<uint32>(code)) {
            return &diagnostic;
        }
    }

    return nullptr;
}

uint32 CountDiagnostics(const nodegraph::GraphDiagnosticList& diagnostics,
                        SoundGraphDiagnosticCode code) noexcept {
    uint32 count = 0;
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        count += diagnostic.code == static_cast<uint32>(code) ? 1 : 0;
    }

    return count;
}

// code 진단이 node 위치에 있고 문구가 prefix로 시작하는가.
bool DiagnosedAt(const nodegraph::GraphDiagnosticList& diagnostics, SoundGraphDiagnosticCode code,
                 Guid node, StringView prefix) noexcept {
    const nodegraph::GraphDiagnostic* found = FindDiagnostic(diagnostics, code);
    return found != nullptr && found->node == node && found->asset == SoundTestAssetId &&
           found->message.View().StartsWith(prefix, StringComparison::CaseSensitive);
}

// --- Patch 문서 ---

// "Player" Patch: 입력 형식 Mono(In 0)·Go(Trigger)·Level(Float), 출력 Out 0·Done(Trigger)·
// Twice(Float). Go → Clip Player(Play), Player Out 0 × Level → + In 0 → Out 0, Player On Finished →
// Done, Level × 2 → Twice.
void BuildPlayerPatch(SoundDocument& patch) noexcept {
    SoundToolsEnv& env = patch.env;
    const Guid format = patch.Add("Sound.InputFormat.Mono");
    const Guid go = patch.AddInput("Sound.Input.Trigger", "Go", 0.0f);
    const Guid level = patch.AddInput("Sound.Input.Float", "Level", LevelDefault);
    const Guid player = patch.Add("Sound.ClipPlayer.Mono");
    const Guid gain = patch.Add("Sound.Gain");
    const Guid add = patch.Add("Sound.Add.Audio");
    const Guid twice = patch.Add("Sound.Multiply.Float");
    const Guid output = patch.Add("Sound.Output.Mono");
    const Guid done = patch.Add("Sound.ValueOutput.Trigger", OutputRecord(env, "Done"));
    const Guid twiceOut = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Twice"));
    SoundPinValue clip(env.objects.ObjectAllocator());
    clip.clipAsset = AssetId{ClipAssetId};
    patch.SetValue(player, "Clip", clip);
    patch.SetValue(twice, "B", FloatValue(env, TwiceFactor));
    patch.Connect(go, "Value", player, "Play");
    patch.Connect(player, "Out 0", gain, "In");
    patch.Connect(level, "Value", gain, "Gain");
    patch.Connect(gain, "Out", add, "A");
    patch.Connect(format, "In 0", add, "B");
    patch.Connect(level, "Value", twice, "A");
    patch.Connect(add, "Out", output, "Out 0");
    patch.Connect(player, "On Finished", done, "Value");
    patch.Connect(twice, "Out", twiceOut, "Value");
}

constexpr PinSpec PlayerInputs[] = {
    {"In 0", SoundPinType::Audio}, {"Go", SoundPinType::Trigger}, {"Level", SoundPinType::Float}};
constexpr PinSpec PlayerOutputs[] = {{"Out 0", SoundPinType::Audio},
                                     {"Done", SoundPinType::Trigger},
                                     {"Twice", SoundPinType::Float}};

// "Pass" Patch: X(Float, 기본 PassDefault) + 0 → Y(Float).
void BuildPassPatch(SoundDocument& patch) noexcept {
    const Guid x = patch.AddInput("Sound.Input.Float", "X", PassDefault);
    const Guid add = patch.Add("Sound.Add.Float");
    const Guid y = patch.Add("Sound.ValueOutput.Float", OutputRecord(patch.env, "Y"));
    patch.Connect(x, "Value", add, "A");
    patch.Connect(add, "Out", y, "Value");
}

constexpr PinSpec PassInputs[] = {{"X", SoundPinType::Float}};
constexpr PinSpec PassOutputs[] = {{"Y", SoundPinType::Float}};
constexpr PinSpec NoPins[] = {{"", SoundPinType::Float}};

Span<const PinSpec> Empty() noexcept {
    return Span<const PinSpec>(NoPins, 0);
}

// Pass를 부르는 호출 노드 하나 → 값 출력이다. 호출 노드 id를 돌려준다.
Guid CallPass(SoundDocument& document, Guid patch) noexcept {
    const Guid call =
        document.Add("Sound.Patch", CallRecord(document.env, patch, Span<const PinSpec>(PassInputs),
                                               Span<const PinSpec>(PassOutputs)));
    OutputValue(document, call, "Y");
    return call;
}

// "Source" Patch: 원본 전용 노드(OnPlay)를 쓴다.
void BuildSourceOnlyPatch(SoundDocument& patch) noexcept {
    (void)patch.Add("Sound.OnPlay");
    BuildPassPatch(patch);
}

} // namespace

// 펼친 결과: Patch를 부르는 문서와 Patch 내용을 손으로 펼친 문서는 출력·OnFinished frame이 같다
// (Audio·값·Trigger 입출력, 입력 형식·출력 형식 핀, 바깥 Float → Audio 경계 변환). Patch 안
// 입력은 그래프 입력이 아니고, Patch 안 clip은 바깥 clip 표 번호로 풀린다.
TEST(SoundGraphPatch_MatchesHandInlinedDocument) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const SharedPtr<const SoundPcm> clip = RampClip(env.allocator);
    const Guid clips[] = {ClipAssetId};
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    BuildPlayerPatch(patch);
    AddPatch(patches, PatchId(1), "Player", patch);

    SoundDocument patched(env);
    const Guid onPlay = patched.Add("Sound.OnPlay");
    const Guid volume = patched.AddInput("Sound.Input.Float", "Volume", VolumeDefault);
    const Guid bias = patched.AddInput("Sound.Input.Float", "Bias", BiasDefault);
    const Guid call =
        patched.Add("Sound.Patch", CallRecord(env, PatchId(1), Span<const PinSpec>(PlayerInputs),
                                              Span<const PinSpec>(PlayerOutputs)));
    const Guid gain = patched.Add("Sound.Gain");
    const Guid output = patched.Add("Sound.Output.Mono");
    patched.Connect(onPlay, "On Play", call, "Go");
    patched.Connect(volume, "Value", call, "Level");
    patched.Connect(bias, "Value", call, "In 0");
    patched.Connect(call, "Out 0", gain, "In");
    patched.Connect(call, "Twice", gain, "Gain");
    patched.Connect(gain, "Out", output, "Out 0");
    patched.Connect(call, "Done", output, "On Finished");
    REQUIRE(patched.ready);

    SoundDocument inlined(env);
    const Guid inOnPlay = inlined.Add("Sound.OnPlay");
    const Guid inVolume = inlined.AddInput("Sound.Input.Float", "Volume", VolumeDefault);
    const Guid inBias = inlined.AddInput("Sound.Input.Float", "Bias", BiasDefault);
    const Guid player = inlined.Add("Sound.ClipPlayer.Mono");
    const Guid inner = inlined.Add("Sound.Gain");
    const Guid add = inlined.Add("Sound.Add.Audio");
    const Guid twice = inlined.Add("Sound.Multiply.Float");
    const Guid outer = inlined.Add("Sound.Gain");
    const Guid inOutput = inlined.Add("Sound.Output.Mono");
    SoundPinValue clipValue(env.objects.ObjectAllocator());
    clipValue.clipAsset = AssetId{ClipAssetId};
    inlined.SetValue(player, "Clip", clipValue);
    inlined.SetValue(twice, "B", FloatValue(env, TwiceFactor));
    inlined.Connect(inOnPlay, "On Play", player, "Play");
    inlined.Connect(player, "Out 0", inner, "In");
    inlined.Connect(inVolume, "Value", inner, "Gain");
    inlined.Connect(inner, "Out", add, "A");
    inlined.Connect(inBias, "Value", add, "B");
    inlined.Connect(inVolume, "Value", twice, "A");
    inlined.Connect(add, "Out", outer, "In");
    inlined.Connect(twice, "Out", outer, "Gain");
    inlined.Connect(outer, "Out", inOutput, "Out 0");
    inlined.Connect(player, "On Finished", inOutput, "On Finished");
    REQUIRE(inlined.ready);

    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(patched, &patches, diagnostics, Span<const Guid>(clips));
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    nodegraph::GraphDiagnosticList inlineDiagnostics(env.allocator);
    auto reference = CompileWith(inlined, nullptr, inlineDiagnostics, Span<const Guid>(clips));
    REQUIRE(reference);
    CHECK(inlineDiagnostics.items.IsEmpty());
    // Patch 안 Level·Go는 그래프 입력이 아니다(Volume·Bias만).
    CHECK(compiled.Value()->Inputs().Size() == reference.Value()->Inputs().Size());
    CHECK(compiled.Value()->Nodes().Size() == reference.Value()->Nodes().Size());

    UniquePtr<SoundGraphInstance> left =
        Instantiate(Runnable(*compiled.Value(), clip, env.allocator), env.allocator);
    UniquePtr<SoundGraphInstance> right =
        Instantiate(Runnable(*reference.Value(), clip, env.allocator), env.allocator);
    bool same = true;
    bool audible = false;
    for (uint32 block = 0; block < CompareBlocks; ++block) {
        left->RenderBlock();
        right->RenderBlock();
        for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
            same = same && left->Output(0)[frame] == right->Output(0)[frame];
            audible = audible || left->Output(0)[frame] != 0.0f;
        }

        same = same && left->FinishedFrame() == right->FinishedFrame();
    }

    CHECK(same);
    CHECK(audible);
    CHECK(left->FinishedFrame() != NoSoundSlot);

    // 표 모으기: 문서가 부르는 Patch 안 clip이 바깥 표에 든다(공급자 없으면 문서 자신만).
    Array<Guid> used(env.allocator);
    REQUIRE(CollectSoundGraphClipIds(patched.document, env.allocator, used, &patches));
    REQUIRE(used.Size() == 1);
    CHECK(used[0] == ClipAssetId);
    REQUIRE(CollectSoundGraphClipIds(patched.document, env.allocator, used));
    CHECK(used.IsEmpty());

    // 바깥 표에 없으면 UnresolvedClip이 호출 노드 위치에 "(Patch Player) (Node ClipPlayer.Mono) "로
    // 난다.
    nodegraph::GraphDiagnosticList unresolved(env.allocator);
    CHECK(!CompileWith(patched, &patches, unresolved));
    CHECK(DiagnosedAt(unresolved, SoundGraphDiagnosticCode::UnresolvedClip, call,
                      "(Patch Player) (Node ClipPlayer.Mono) "));
}

// 기본값 우선순위: 호출 노드 입력 간선 > 호출 노드 기본값 > Patch 입력 노드 기본값.
TEST(SoundGraphPatch_DefaultPriority) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    BuildPassPatch(patch);
    AddPatch(patches, PatchId(2), "Pass", patch);
    const auto render = [&](bool callDefault, bool edge) noexcept {
        SoundDocument document(env);
        const Guid call = CallPass(document, PatchId(2));
        if (callDefault) {
            document.SetValue(call, "X", FloatValue(env, CallDefault));
        }

        if (edge) {
            const Guid outer = document.AddInput("Sound.Input.Float", "Outer", OuterValue);
            document.Connect(outer, "Value", call, "X");
        }

        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = CompileWith(document, &patches, diagnostics);
        if (!document.ready || !compiled || !diagnostics.items.IsEmpty()) {
            return -1.0f;
        }

        return FirstSample(compiled.Value(), env.allocator);
    };

    CHECK(render(false, false) == PassDefault);
    CHECK(render(true, false) == CallDefault);
    CHECK(render(true, true) == OuterValue);
}

// 두 번 변환: 바깥 Float 2.7 → Patch Int 입력(경계 변환) → 안쪽 Float 받는 핀 = 2.0(UE와 같다).
TEST(SoundGraphPatch_DoubleConversion) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid n = patch.AddInput("Sound.Input.Int", "N", 0.0f);
    const Guid add = patch.Add("Sound.Add.Float");
    const Guid y = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
    patch.Connect(n, "Value", add, "A");
    patch.Connect(add, "Out", y, "Value");
    AddPatch(patches, PatchId(3), "IntPass", patch);

    SoundDocument document(env);
    constexpr PinSpec inputs[] = {{"N", SoundPinType::Int}};
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(3), Span<const PinSpec>(inputs),
                                               Span<const PinSpec>(PassOutputs)));
    const Guid source = document.AddInput("Sound.Input.Float", "F", TruncatedSource);
    document.Connect(source, "Value", call, "N");
    OutputValue(document, call, "Y");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(CountConverters(*compiled.Value(), SoundPinType::Float, SoundPinType::Int) == 1);
    CHECK(CountConverters(*compiled.Value(), SoundPinType::Int, SoundPinType::Float) == 1);
    CHECK(FirstSample(compiled.Value(), env.allocator) == 2.0f);
}

// 같은 입력을 노드 둘로 둔 Patch의 호출은 노드 하나로 둔 Patch와 같은 프로그램이다. 이은 값이 두
// 곳에 모두 간다.
TEST(SoundGraphPatch_SharedInputNodes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    Array<uint8> programs[2] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator)};
    constexpr PinSpec Inputs[] = {{"X", SoundPinType::Float}};
    constexpr float Source = 3.0f;
    for (uint32 shared = 0; shared < 2; ++shared) {
        SoundGraphPatchSources patches(env.allocator);
        SoundDocument patch(env);
        // 두 문서의 노드 id가 같도록 두 번째 입력은 끝에 더한다.
        const Guid add = patch.Add("Sound.Add.Float");
        const Guid y = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
        const Guid first = patch.AddInput("Sound.Input.Float", "X", 1.0f);
        const Guid second = shared != 0 ? patch.AddInput("Sound.Input.Float", "X", 1.0f) : first;
        patch.Connect(first, "Value", add, "A");
        patch.Connect(second, "Value", add, "B");
        patch.Connect(add, "Out", y, "Value");
        AddPatch(patches, PatchId(30), "Shared", patch);

        SoundDocument document(env);
        const Guid call =
            document.Add("Sound.Patch", CallRecord(env, PatchId(30), Span<const PinSpec>(Inputs),
                                                   Span<const PinSpec>(PassOutputs)));
        const Guid source = document.AddInput("Sound.Input.Float", "F", Source);
        document.Connect(source, "Value", call, "X");
        OutputValue(document, call, "Y");
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = CompileWith(document, &patches, diagnostics);
        REQUIRE(compiled);
        CHECK(diagnostics.items.IsEmpty());
        CHECK(FirstSample(compiled.Value(), env.allocator) == Source + Source);
        REQUIRE(WriteSoundGraphProgram(*compiled.Value(), programs[shared]));
    }

    REQUIRE(programs[0].Size() == programs[1].Size());
    for (usize at = 0; at < programs[0].Size(); ++at) {
        CHECK(programs[0][at] == programs[1][at]);
    }
}

// 같은 Patch 두 번 호출: 변수는 호출 사본마다 따로다(Set 둘 오류 없음, 계수기 둘이 따로 센다).
// 사본 id가 겹치지 않고 같은 문서는 같은 byte다.
TEST(SoundGraphPatch_TwoCallsKeepScopes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid delayed = patch.Add("Sound.VariableGetDelayed.Float", VariableRecord(env, "acc"));
    const Guid step = patch.AddInput("Sound.Input.Float", "Step", 0.0f);
    const Guid add = patch.Add("Sound.Add.Float");
    const Guid set = patch.Add("Sound.VariableSet.Float", VariableRecord(env, "acc"));
    const Guid get = patch.Add("Sound.VariableGet.Float", VariableRecord(env, "acc"));
    const Guid total = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Total"));
    patch.Connect(delayed, "Value", add, "A");
    patch.Connect(step, "Value", add, "B");
    patch.Connect(add, "Out", set, "Value");
    patch.Connect(get, "Value", total, "Value");
    AddPatch(patches, PatchId(4), "Counter", patch);

    constexpr PinSpec inputs[] = {{"Step", SoundPinType::Float}};
    constexpr PinSpec outputs[] = {{"Total", SoundPinType::Float}};
    const auto build = [&](SoundDocument& document) noexcept {
        const Guid first =
            document.Add("Sound.Patch", CallRecord(env, PatchId(4), Span<const PinSpec>(inputs),
                                                   Span<const PinSpec>(outputs)));
        const Guid second =
            document.Add("Sound.Patch", CallRecord(env, PatchId(4), Span<const PinSpec>(inputs),
                                                   Span<const PinSpec>(outputs)));
        const Guid sum = document.Add("Sound.Add.Float");
        document.SetValue(first, "Step", FloatValue(env, CounterSteps[0]));
        document.SetValue(second, "Step", FloatValue(env, CounterSteps[1]));
        document.Connect(first, "Total", sum, "A");
        document.Connect(second, "Total", sum, "B");
        OutputValue(document, sum, "Out");
    };

    SoundDocument document(env);
    build(document);
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    // 사본 Add 둘 + 바깥 합 하나.
    CHECK(CountRuntimeNodes(*compiled.Value(), "Sound.Add.Float") == 3);
    UniquePtr<SoundGraphInstance> instance = Instantiate(compiled.Value(), env.allocator);
    for (uint32 block = 0; block < CounterBlocks; ++block) {
        instance->RenderBlock();
        CHECK(instance->Output(0)[0] ==
              static_cast<float>(block + 1) * (CounterSteps[0] + CounterSteps[1]));
    }

    SoundDocument again(env);
    build(again);
    REQUIRE(again.ready);
    nodegraph::GraphDiagnosticList againDiagnostics(env.allocator);
    auto repeated = CompileWith(again, &patches, againDiagnostics);
    REQUIRE(repeated);
    Array<uint8> left(env.allocator);
    Array<uint8> right(env.allocator);
    REQUIRE(WriteSoundGraphProgram(*compiled.Value(), left));
    REQUIRE(WriteSoundGraphProgram(*repeated.Value(), right));
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    CHECK(same);

    // 노드 키(3.60b절)는 사본마다 다르다. 겹치면 빌더가 거부한다.
    SoundGraphCompileInput keyedInput = InputOf(again, &patches, {});
    keyedInput.keepNodeKeys = true;
    auto keyed = CompileSoundGraph(keyedInput, env.allocator, againDiagnostics);
    REQUIRE(keyed);
    CHECK(keyed.Value()->NodeKeys().Size() == keyed.Value()->Nodes().Size());
}

// 중첩 Patch: Outer(A → Pass X, Pass Y × 2 → Z)를 부르면 바깥 1.5 → 3.0이다.
TEST(SoundGraphPatch_NestedPatch) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument pass(env);
    BuildPassPatch(pass);
    AddPatch(patches, PatchId(5), "Pass", pass);
    SoundDocument outerPatch(env);
    const Guid a = outerPatch.AddInput("Sound.Input.Float", "A", 0.0f);
    const Guid inner =
        outerPatch.Add("Sound.Patch", CallRecord(env, PatchId(5), Span<const PinSpec>(PassInputs),
                                                 Span<const PinSpec>(PassOutputs)));
    const Guid twice = outerPatch.Add("Sound.Multiply.Float");
    const Guid z = outerPatch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Z"));
    outerPatch.SetValue(twice, "B", FloatValue(env, TwiceFactor));
    outerPatch.Connect(a, "Value", inner, "X");
    outerPatch.Connect(inner, "Y", twice, "A");
    outerPatch.Connect(twice, "Out", z, "Value");
    AddPatch(patches, PatchId(6), "Outer", outerPatch);

    constexpr float Value = 1.5f;
    constexpr PinSpec inputs[] = {{"A", SoundPinType::Float}};
    constexpr PinSpec outputs[] = {{"Z", SoundPinType::Float}};
    SoundDocument document(env);
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(6), Span<const PinSpec>(inputs),
                                               Span<const PinSpec>(outputs)));
    const Guid v = document.AddInput("Sound.Input.Float", "V", Value);
    document.Connect(v, "Value", call, "A");
    OutputValue(document, call, "Z");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    // Patch 안 입력(A·X)은 그래프 입력이 아니다.
    bool innerInput = false;
    bool outerInput = false;
    for (const SoundGraphInput& input : compiled.Value()->Inputs()) {
        innerInput = innerInput || input.name.View() == "A" || input.name.View() == "X";
        outerInput = outerInput || input.name.View() == "V";
    }

    CHECK(!innerInput && outerInput);
    CHECK(FirstSample(compiled.Value(), env.allocator) == Value * TwiceFactor);

    // 표 모으기는 중첩 Patch도 따라간다(Pass 안 clip을 Outer를 부르는 문서가 모은다).
    SoundGraphPatchSources clipped(env.allocator);
    SoundDocument clipPass(env);
    const Guid player = clipPass.Add("Sound.ClipPlayer.Mono");
    SoundPinValue clip(env.objects.ObjectAllocator());
    clip.clipAsset = AssetId{ClipAssetId};
    clipPass.SetValue(player, "Clip", clip);
    AddPatch(clipped, PatchId(5), "Pass", clipPass);
    AddPatch(clipped, PatchId(6), "Outer", outerPatch);
    Array<Guid> used(env.allocator);
    REQUIRE(CollectSoundGraphClipIds(document.document, env.allocator, used, &clipped));
    REQUIRE(used.Size() == 1);
    CHECK(used[0] == ClipAssetId);
}

// 가지치기: 쓰지 않는 Patch 출력으로만 가는 사본은 빠지고 연결된 입력에서 닿는 사본은 남는다.
// 사본의 NodePruned는 내지 않는다.
TEST(SoundGraphPatch_PrunesUnusedOutputs) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid x = patch.AddInput("Sound.Input.Float", "X", 0.0f);
    const Guid used = patch.Add("Sound.Add.Float");
    const Guid other = patch.Add("Sound.Add.Float");
    const Guid spare = patch.Add("Sound.Multiply.Float");
    const Guid usedOut = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Used"));
    const Guid otherOut = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Other"));
    const Guid spareOut = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Spare"));
    patch.Connect(x, "Value", used, "A");
    patch.Connect(x, "Value", other, "A");
    patch.Connect(used, "Out", usedOut, "Value");
    patch.Connect(other, "Out", otherOut, "Value");
    patch.Connect(spare, "Out", spareOut, "Value");
    AddPatch(patches, PatchId(7), "Fork", patch);

    constexpr PinSpec outputs[] = {{"Other", SoundPinType::Float},
                                   {"Spare", SoundPinType::Float},
                                   {"Used", SoundPinType::Float}};
    SoundDocument document(env);
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(7), Span<const PinSpec>(PassInputs),
                                               Span<const PinSpec>(outputs)));
    const Guid v = document.AddInput("Sound.Input.Float", "V", 1.0f);
    document.Connect(v, "Value", call, "X");
    OutputValue(document, call, "Used");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(CountRuntimeNodes(*compiled.Value(), "Sound.Add.Float") == 2);
    CHECK(CountRuntimeNodes(*compiled.Value(), "Sound.Multiply.Float") == 0);
}

// 별칭 고리: 빌더 노드 없이 도는 호출 출력 → 다른 호출 입력 고리는 고리 위의 호출 노드마다
// Cycle이다(3.68.1절).
TEST(SoundGraphPatch_AliasCycle) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid x = patch.AddInput("Sound.Input.Float", "X", 0.0f);
    const Guid y = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
    patch.Connect(x, "Value", y, "Value");
    AddPatch(patches, PatchId(8), "Through", patch);

    SoundDocument document(env);
    const Guid first = CallPass(document, PatchId(8));
    const Guid second =
        document.Add("Sound.Patch", CallRecord(env, PatchId(8), Span<const PinSpec>(PassInputs),
                                               Span<const PinSpec>(PassOutputs)));
    document.Connect(first, "Y", second, "X");
    document.Connect(second, "Y", first, "X");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    CHECK(!compiled && compiled.Error() == ErrorCode::InvalidArgument);
    REQUIRE(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::Cycle) == 2);
    bool firstMarked = false;
    bool secondMarked = false;
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        firstMarked = firstMarked || diagnostic.node == first;
        secondMarked = secondMarked || diagnostic.node == second;
    }

    CHECK(firstMarked && secondMarked);
}

// Patch 안에서만 도는 고리는 안의 노드를 접두로 알리고 호출 노드에 놓인다. 고리 앞뒤의 호출
// 노드에는 나지 않는다.
TEST(SoundGraphPatch_CycleInsidePatch) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument loop(env);
    const Guid x = loop.AddInput("Sound.Input.Float", "X", 0.0f);
    const Guid add = loop.Add("Sound.Add.Float");
    const Guid multiply = loop.Add("Sound.Multiply.Float");
    const Guid y = loop.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
    loop.Connect(x, "Value", add, "A");
    loop.Connect(multiply, "Out", add, "B");
    loop.Connect(add, "Out", multiply, "A");
    loop.Connect(multiply, "Out", y, "Value");
    AddPatch(patches, PatchId(30), "Loop", loop);
    SoundDocument plain(env);
    BuildPassPatch(plain);
    AddPatch(patches, PatchId(31), "Pass", plain);

    SoundDocument document(env);
    const Array<uint8> pass = CallRecord(env, PatchId(31), Span<const PinSpec>(PassInputs),
                                         Span<const PinSpec>(PassOutputs));
    const Guid before = document.Add("Sound.Patch", pass);
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(30), Span<const PinSpec>(PassInputs),
                                               Span<const PinSpec>(PassOutputs)));
    const Guid after = document.Add("Sound.Patch", pass);
    document.Connect(before, "Y", call, "X");
    document.Connect(call, "Y", after, "X");
    OutputValue(document, after, "Y");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, &patches, diagnostics));
    uint32 prefixed = 0;
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        const StringView text = diagnostic.message.View();
        CHECK(diagnostic.node == call);
        prefixed += text.StartsWith("(Patch Loop) (Node Add.Float) ") ||
                            text.StartsWith("(Patch Loop) (Node Multiply.Float) ")
                        ? 1
                        : 0;
    }

    CHECK(diagnostics.items.Size() == 2 && prefixed == 2);
}

// 한 호출의 서로 다른 핀을 지나는 길은 고리가 아니다: 출력 A가 자기 입력 B로 가도 A와 B가 이어지지
// 않는다(입력 형식의 채널 핀도 같다).
TEST(SoundGraphPatch_SeparatePinsAreNotACycle) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid format = patch.Add("Sound.InputFormat.Stereo");
    const Guid output = patch.Add("Sound.Output.Stereo");
    patch.Connect(format, "In 0", output, "Out 0");
    patch.Connect(format, "In 1", output, "Out 1");
    AddPatch(patches, PatchId(32), "Stereo", patch);

    constexpr PinSpec inputs[] = {{"In 0", SoundPinType::Audio}, {"In 1", SoundPinType::Audio}};
    constexpr PinSpec outputs[] = {{"Out 0", SoundPinType::Audio}, {"Out 1", SoundPinType::Audio}};
    SoundDocument document(env);
    const Guid level = document.AddInput("Sound.Input.Float", "Level", LevelDefault);
    const Guid gain = document.Add("Sound.Gain");
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(32), Span<const PinSpec>(inputs),
                                               Span<const PinSpec>(outputs)));
    const Guid main = document.Add("Sound.Output.Mono");
    document.Connect(level, "Value", gain, "In");
    document.Connect(gain, "Out", call, "In 0");
    document.Connect(call, "Out 0", call, "In 1");
    document.Connect(call, "Out 1", main, "Out 0");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(FirstSample(compiled.Value(), env.allocator) == LevelDefault);
}

// 경계 변환은 사본 입력마다 한 번이다(소비자 둘이어도 Float → Int 변환 노드 하나).
TEST(SoundGraphPatch_OneConverterForConsumers) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid n = patch.AddInput("Sound.Input.Int", "N", 0.0f);
    const Guid p = patch.Add("Sound.Add.Float");
    const Guid q = patch.Add("Sound.Add.Float");
    const Guid pOut = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "P"));
    const Guid qOut = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Q"));
    patch.SetValue(p, "B", FloatValue(env, 1.0f));
    patch.SetValue(q, "B", FloatValue(env, 2.0f));
    patch.Connect(n, "Value", p, "A");
    patch.Connect(n, "Value", q, "A");
    patch.Connect(p, "Out", pOut, "Value");
    patch.Connect(q, "Out", qOut, "Value");
    AddPatch(patches, PatchId(9), "Fan", patch);

    constexpr PinSpec inputs[] = {{"N", SoundPinType::Int}};
    constexpr PinSpec outputs[] = {{"P", SoundPinType::Float}, {"Q", SoundPinType::Float}};
    SoundDocument document(env);
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(9), Span<const PinSpec>(inputs),
                                               Span<const PinSpec>(outputs)));
    const Guid source = document.AddInput("Sound.Input.Float", "F", TruncatedSource);
    const Guid sum = document.Add("Sound.Add.Float");
    document.Connect(source, "Value", call, "N");
    document.Connect(call, "P", sum, "A");
    document.Connect(call, "Q", sum, "B");
    OutputValue(document, sum, "Out");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(CountConverters(*compiled.Value(), SoundPinType::Float, SoundPinType::Int) == 1);
    // (2 + 1) + (2 + 2).
    CHECK(FirstSample(compiled.Value(), env.allocator) == 7.0f);
}

// 사본 출력 노드(Stereo)는 주 출력(Mono)을 밀어내지 않는다(DuplicateOutput 없음).
TEST(SoundGraphPatch_CopyOutputKeepsMainOutput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid x = patch.AddInput("Sound.Input.Float", "X", 0.0f);
    const Guid output = patch.Add("Sound.Output.Stereo");
    patch.Connect(x, "Value", output, "Out 0");
    patch.Connect(x, "Value", output, "Out 1");
    AddPatch(patches, PatchId(10), "Stereo", patch);

    constexpr float Value = 0.5f;
    constexpr PinSpec outputs[] = {{"Out 0", SoundPinType::Audio}, {"Out 1", SoundPinType::Audio}};
    SoundDocument document(env);
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(10), Span<const PinSpec>(PassInputs),
                                               Span<const PinSpec>(outputs)));
    const Guid v = document.AddInput("Sound.Input.Float", "V", Value);
    const Guid mono = document.Add("Sound.Output.Mono");
    document.Connect(v, "Value", call, "X");
    document.Connect(call, "Out 0", mono, "Out 0");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(compiled.Value()->OutputFormat() == audio::ChannelLayout::Mono);
    CHECK(FirstSample(compiled.Value(), env.allocator) == Value);
}

// 호출 노드 기본값을 실제 타입(Audio — 값 없음)으로 읽지 못하면 다음 단계로 넘어가지 않고
// TypeMismatch다(사본 타입 Float로 쓴 값 — "refresh the node").
TEST(SoundGraphPatch_CallDefaultTypeMismatch) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid x = patch.AddInput("Sound.Input.Audio", "X", 0.0f);
    const Guid output = patch.Add("Sound.Output.Mono");
    patch.Connect(x, "Value", output, "Out 0");
    AddPatch(patches, PatchId(11), "AudioIn", patch);

    constexpr PinSpec outputs[] = {{"Out 0", SoundPinType::Audio}};
    SoundDocument document(env);
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(11), Span<const PinSpec>(PassInputs),
                                               Span<const PinSpec>(outputs)));
    const Guid mono = document.Add("Sound.Output.Mono");
    document.SetValue(call, "X", FloatValue(env, 1.0f));
    document.Connect(call, "Out 0", mono, "Out 0");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    CHECK(!compiled && compiled.Error() == ErrorCode::InvalidArgument);
    const nodegraph::GraphDiagnostic* found =
        FindDiagnostic(diagnostics, SoundGraphDiagnosticCode::TypeMismatch);
    REQUIRE(found != nullptr);
    CHECK(found->node == call && found->pin == env.Intern("X"));
}

// 없는 Patch: 공급자에 없거나 공급자가 없거나 id가 0이면 MissingPatch(호출 노드, 접두 없음)다.
TEST(SoundGraphPatch_MissingPatch) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    const Guid ids[] = {PatchId(12), Guid{}};
    for (const Guid& id : ids) {
        SoundDocument document(env);
        const Guid call = CallPass(document, id);
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CompileWith(document, &patches, diagnostics));
        CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::MissingPatch, call, "The patch"));
        nodegraph::GraphDiagnosticList none(env.allocator);
        CHECK(!CompileWith(document, nullptr, none));
        CHECK(HasDiagnostic(none, SoundGraphDiagnosticCode::MissingPatch));
    }
}

// 재귀: 자기를 부르는 Patch는 RecursivePatch다(가장 바깥 호출 노드, "(Patch Self) (Node Patch) ").
TEST(SoundGraphPatch_RecursivePatch) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    (void)patch.Add("Sound.Patch", CallRecord(env, PatchId(13), Empty(), Empty()));
    AddPatch(patches, PatchId(13), "Self", patch);

    SoundDocument document(env);
    const Guid call = document.Add("Sound.Patch", CallRecord(env, PatchId(13), Empty(), Empty()));
    (void)document.Add("Sound.Output.Mono");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, &patches, diagnostics));
    CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::RecursivePatch, call,
                      "(Patch Self) (Node Patch) "));
}

// 깊이: MaxSoundPatchDepth를 넘는 사슬은 PatchTooDeep이다.
TEST(SoundGraphPatch_TooDeep) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    for (uint32 level = 1; level <= DeepChain; ++level) {
        SoundDocument patch(env);
        if (level < DeepChain) {
            (void)patch.Add("Sound.Patch",
                            CallRecord(env, PatchId(100 + level + 1), Empty(), Empty()));
        }

        auto name = TryFormat(env.allocator, "Deep{}", level);
        REQUIRE(name);
        AddPatch(patches, PatchId(100 + level), name.Value().View(), patch);
    }

    SoundDocument document(env);
    const Guid call = document.Add("Sound.Patch", CallRecord(env, PatchId(101), Empty(), Empty()));
    (void)document.Add("Sound.Output.Mono");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, &patches, diagnostics));
    CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::PatchTooDeep, call,
                      "(Patch Deep1) (Patch Deep2) "));
}

// 크기: 펼친 노드가 MaxExpandedSoundGraphNodes를 넘으면 PatchTooLarge다.
TEST(SoundGraphPatch_TooLarge) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    for (uint32 node = 0; node < LargePatchNodes; ++node) {
        (void)patch.Add("Sound.Add.Float");
    }

    AddPatch(patches, PatchId(14), "Large", patch);
    SoundDocument document(env);
    for (uint32 call = 0; call < LargeCalls; ++call) {
        (void)document.Add("Sound.Patch", CallRecord(env, PatchId(14), Empty(), Empty()));
    }

    (void)document.Add("Sound.Output.Mono");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, &patches, diagnostics));
    CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::PatchTooLarge));
}

// Patch 문서 오류(없는 핀의 간선 — 문서 검사): 호출 노드마다 PatchDocumentInvalid, 원래 GI 진단은
// Patch 자산 위치에 한 번이다.
TEST(SoundGraphPatch_DocumentInvalid) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid x = patch.AddInput("Sound.Input.Float", "X", 0.0f);
    const Guid y = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
    patch.Connect(x, "Nope", y, "Value");
    AddPatch(patches, PatchId(21), "Broken", patch);
    const auto compile = [&](uint32 calls, nodegraph::GraphDiagnosticList& diagnostics) noexcept {
        SoundDocument document(env);
        Guid first{};
        for (uint32 call = 0; call < calls; ++call) {
            const Guid id =
                document.Add("Sound.Patch", CallRecord(env, PatchId(21), Empty(), Empty()));
            first = call == 0 ? id : first;
        }

        (void)document.Add("Sound.Output.Mono");
        CHECK(document.ready);
        CHECK(!CompileWith(document, &patches, diagnostics));
        return first;
    };

    const auto countAtPatch = [&](const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
        uint32 count = 0;
        for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
            count += diagnostic.asset == PatchId(21) ? 1 : 0;
        }

        return count;
    };

    nodegraph::GraphDiagnosticList once(env.allocator);
    const Guid call = compile(1, once);
    CHECK(DiagnosedAt(once, SoundGraphDiagnosticCode::PatchDocumentInvalid, call,
                      "The patch document"));
    CHECK(countAtPatch(once) > 0);
    nodegraph::GraphDiagnosticList twice(env.allocator);
    (void)compile(2, twice);
    CHECK(CountDiagnostics(twice, SoundGraphDiagnosticCode::PatchDocumentInvalid) == 2);
    CHECK(countAtPatch(twice) == countAtPatch(once));
}

// 입력 형식 둘: interface 모으기는 둘 다 DuplicateInputFormat(핀은 id가 가장 작은 노드의 것)이고
// 컴파일은 그 사본 진단을 호출 노드에 "(Patch Formats) (Node InputFormat.Mono) "로 낸다(문서 검사는
// 막지 않는다 — SinglePerDocument는 편집 명령 규칙이다).
TEST(SoundGraphPatch_DuplicateInputFormat) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid first = patch.Add("Sound.InputFormat.Mono");
    const Guid second = patch.Add("Sound.InputFormat.Mono");
    REQUIRE(patch.ready);

    Array<SoundPatchInterfacePin> pins(env.allocator);
    Array<SoundPatchInterfaceProblem> problems(env.allocator);
    REQUIRE(CollectSoundGraphPatchInterface(patch.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    REQUIRE(pins.Size() == 1);
    CHECK(pins[0].node == first && pins[0].key == env.Intern("In 0"));
    REQUIRE(problems.Size() == 2);
    CHECK(problems[0].code == SoundGraphDiagnosticCode::DuplicateInputFormat);
    CHECK(problems[1].code == SoundGraphDiagnosticCode::DuplicateInputFormat);
    CHECK((problems[0].node == first && problems[1].node == second) ||
          (problems[0].node == second && problems[1].node == first));

    AddPatch(patches, PatchId(15), "Formats", patch);
    SoundDocument document(env);
    const Guid call = document.Add("Sound.Patch", CallRecord(env, PatchId(15), Empty(), Empty()));
    (void)document.Add("Sound.Output.Mono");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, &patches, diagnostics));
    CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::DuplicateInputFormat, call,
                      "(Patch Formats) (Node InputFormat.Mono) "));
}

// 없는 핀: 실제 interface에 없는 키의 기본값은 PatchPinMissing(호출 노드·그 핀)이다.
TEST(SoundGraphPatch_PinMissing) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    BuildPassPatch(patch);
    AddPatch(patches, PatchId(16), "Pass", patch);

    constexpr PinSpec inputs[] = {{"Old", SoundPinType::Float}, {"X", SoundPinType::Float}};
    SoundDocument document(env);
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(16), Span<const PinSpec>(inputs),
                                               Span<const PinSpec>(PassOutputs)));
    document.SetValue(call, "Old", FloatValue(env, 1.0f));
    OutputValue(document, call, "Y");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, &patches, diagnostics));
    const nodegraph::GraphDiagnostic* found =
        FindDiagnostic(diagnostics, SoundGraphDiagnosticCode::PatchPinMissing);
    REQUIRE(found != nullptr);
    CHECK(found->node == call && found->pin == env.Intern("Old"));
    CHECK(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::PatchPinMissing) == 1);
}

// 이름 겹침: 입력·출력 전체에서 같은 이름은 그 이름을 쓴 노드 모두의 PatchPinNameClash다.
TEST(SoundGraphPatch_PinNameClash) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid a = patch.AddInput("Sound.Input.Float", "A", 0.0f);
    const Guid out = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "A"));
    patch.Connect(a, "Value", out, "Value");
    REQUIRE(patch.ready);
    Array<SoundPatchInterfacePin> pins(env.allocator);
    Array<SoundPatchInterfaceProblem> problems(env.allocator);
    REQUIRE(CollectSoundGraphPatchInterface(patch.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    REQUIRE(problems.Size() == 2);
    CHECK(problems[0].code == SoundGraphDiagnosticCode::PatchPinNameClash);
    CHECK(problems[0].node == a);
    CHECK(problems[1].code == SoundGraphDiagnosticCode::PatchPinNameClash);
    CHECK(problems[1].node == out);
    AddPatch(patches, PatchId(17), "Clash", patch);

    SoundDocument document(env);
    const Guid call = document.Add("Sound.Patch", CallRecord(env, PatchId(17), Empty(), Empty()));
    (void)document.Add("Sound.Output.Mono");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, &patches, diagnostics));
    REQUIRE(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::PatchPinNameClash) == 2);
    bool inputNamed = false;
    bool outputNamed = false;
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        const StringView text = diagnostic.message.View();
        CHECK(diagnostic.node == call);
        inputNamed = inputNamed || text.StartsWith("(Patch Clash) (Node Input.Float) ");
        outputNamed = outputNamed || text.StartsWith("(Patch Clash) (Node ValueOutput.Float) ");
    }

    CHECK(inputNamed && outputNamed);
}

// 원본 전용 노드: Patch 안 OnPlay는 SourceOnlyNode다. 같은 사본 진단(위치·코드·문구)은 한 번이다
// (Outer가 Source를 두 번 불러도 바깥 호출 노드에 하나).
TEST(SoundGraphPatch_SourceOnlyNode) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument source(env);
    BuildSourceOnlyPatch(source);
    AddPatch(patches, PatchId(18), "Source", source);
    SoundDocument outerPatch(env);
    (void)outerPatch.Add("Sound.Patch", CallRecord(env, PatchId(18), Empty(), Empty()));
    (void)outerPatch.Add("Sound.Patch", CallRecord(env, PatchId(18), Empty(), Empty()));
    AddPatch(patches, PatchId(19), "Outer", outerPatch);

    SoundDocument document(env);
    const Guid call = document.Add("Sound.Patch", CallRecord(env, PatchId(19), Empty(), Empty()));
    (void)document.Add("Sound.Output.Mono");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, &patches, diagnostics));
    CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::SourceOnlyNode, call,
                      "(Patch Outer) (Patch Source) (Node OnPlay) "));
    CHECK(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::SourceOnlyNode) == 1);
}

// Patch 전용 노드: 원본 문서의 Patch 입력(Audio)은 PatchOnlyNode다.
TEST(SoundGraphPatch_PatchOnlyNode) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid input = document.AddInput("Sound.Input.Audio", "X", 0.0f);
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(input, "Value", output, "Out 0");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, nullptr, diagnostics));
    CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::PatchOnlyNode, input, ""));
}

// CheckSoundGraphPatch: 출력 노드 없이도 성공(입력은 각자 기본값), 닿지 않는 노드는 NodePruned
// 경고, 순환은 Cycle, 원본 전용 노드는 그 노드 위치의 SourceOnlyNode다.
TEST(SoundGraphPatch_CheckPatch) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    {
        SoundDocument patch(env);
        BuildPlayerPatch(patch);
        REQUIRE(patch.ready);
        // 표는 Patch 문서에서 모은 id다.
        const Guid clips[] = {ClipAssetId};
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        REQUIRE(CheckPatch(patch, nullptr, diagnostics, Span<const Guid>(clips)));
        CHECK(diagnostics.items.IsEmpty());
    }

    {
        SoundDocument patch(env);
        BuildPassPatch(patch);
        const Guid lonely = patch.Add("Sound.Multiply.Float");
        REQUIRE(patch.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        REQUIRE(CheckPatch(patch, nullptr, diagnostics));
        CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::NodePruned, lonely, ""));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                            nodegraph::GraphDiagnosticSeverity::Warning));
    }

    {
        SoundDocument patch(env);
        const Guid first = patch.Add("Sound.Add.Float");
        const Guid second = patch.Add("Sound.Add.Float");
        const Guid y = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
        patch.Connect(first, "Out", second, "A");
        patch.Connect(second, "Out", first, "A");
        patch.Connect(second, "Out", y, "Value");
        REQUIRE(patch.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto checked = CheckPatch(patch, nullptr, diagnostics);
        CHECK(!checked && checked.Error() == ErrorCode::InvalidArgument);
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::Cycle));
    }

    {
        SoundDocument patch(env);
        const Guid onPlay = patch.Add("Sound.OnPlay");
        REQUIRE(patch.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CheckPatch(patch, nullptr, diagnostics));
        CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::SourceOnlyNode, onPlay, ""));
    }
}

// interface 모으기: 입력 = 입력 형식 In i + 이름 순 입력, 출력 = 출력 노드 Out i + 이름 순 값 출력.
TEST(SoundGraphPatch_CollectInterface) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument patch(env);
    BuildPlayerPatch(patch);
    REQUIRE(patch.ready);
    Array<SoundPatchInterfacePin> pins(env.allocator);
    Array<SoundPatchInterfaceProblem> problems(env.allocator);
    REQUIRE(CollectSoundGraphPatchInterface(patch.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    CHECK(problems.IsEmpty());
    REQUIRE(pins.Size() == 6);
    const PinSpec expected[] = {PlayerInputs[0],  PlayerInputs[1],  PlayerInputs[2],
                                PlayerOutputs[0], PlayerOutputs[1], PlayerOutputs[2]};
    for (usize index = 0; index < pins.Size(); ++index) {
        CHECK(pins[index].key == env.Intern(expected[index].name));
        CHECK(pins[index].type == expected[index].type);
        CHECK(pins[index].output == (index >= 3));
        CHECK(pins[index].named == (index % 3 != 0));
        CHECK(pins[index].name == expected[index].name);
    }
}

// 접힌 하위 그래프가 있는 Patch도 이름이 문서 노드의 글을 가리킨다(평탄화 사본은 모은 뒤 사라진다).
TEST(SoundGraphPatch_CollectInterfaceNamesOutliveFlattening) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument patch(env);
    BuildPassPatch(patch);
    const Guid collapsed = patch.Add(nodegraph::CollapsedNodeTypeName);
    nodegraph::Graph sub(env.allocator);
    sub.id = Guid{0x534750ull, 1};
    sub.role = nodegraph::GraphRole::Collapsed;
    sub.ownerNode = collapsed;
    REQUIRE(patch.document.graphs.TryPushBack(Move(sub)) && patch.ready);
    Array<SoundPatchInterfacePin> pins(env.allocator);
    Array<SoundPatchInterfaceProblem> problems(env.allocator);
    REQUIRE(CollectSoundGraphPatchInterface(patch.document, env.catalog, env.names, env.allocator,
                                            pins, problems));
    REQUIRE(problems.IsEmpty() && !pins.IsEmpty());
    usize borrowed = 0;
    for (const SoundPatchInterfacePin& pin : pins) {
        for (const nodegraph::Graph& graph : patch.document.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                const Span<const uint8> bytes = node.properties.bytes.View();
                const auto* text = reinterpret_cast<const uint8*>(pin.name.Data());
                borrowed += pin.named && node.id == pin.node && text >= bytes.Data() &&
                                    text + pin.name.ByteCount() <= bytes.Data() + bytes.Size()
                                ? 1
                                : 0;
            }
        }
    }

    CHECK(borrowed == pins.Size());
}

// 동적 핀: 호출 노드 핀은 사본에서 만든다(입력 다음 출력, 사본 순서, Audio·Trigger 입력은 값
// 숨김). 속성이 없으면 핀도 없다.
TEST(SoundGraphPatch_DynamicPins) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid call =
        document.Add("Sound.Patch", CallRecord(env, PatchId(20), Span<const PinSpec>(PlayerInputs),
                                               Span<const PinSpec>(PlayerOutputs)));
    const Guid bare = document.Add("Sound.Patch");
    REQUIRE(document.ready);
    const nodegraph::Graph& graph = document.Graph(SoundMainGraphId);
    nodegraph::PinList pins(env.allocator);
    REQUIRE(env.registry.CollectPins(document.document, graph, *document.Find(call), pins));
    REQUIRE(pins.Size() == 6);
    const PinSpec expected[] = {PlayerInputs[0],  PlayerInputs[1],  PlayerInputs[2],
                                PlayerOutputs[0], PlayerOutputs[1], PlayerOutputs[2]};
    for (usize index = 0; index < pins.Size(); ++index) {
        const nodegraph::PinDescriptor& pin = pins.View()[index];
        CHECK(pin.key == env.Intern(expected[index].name));
        CHECK(pin.type == static_cast<nodegraph::PinTypeId>(expected[index].type));
        CHECK(pin.direction ==
              (index < 3 ? nodegraph::PinDirection::Input : nodegraph::PinDirection::Output));
    }

    CHECK(pins.View()[0].valuePolicy == nodegraph::PinValuePolicy::Hidden);
    CHECK(pins.View()[1].valuePolicy == nodegraph::PinValuePolicy::Hidden);
    CHECK(pins.View()[2].valuePolicy == nodegraph::PinValuePolicy::Editable);
    nodegraph::PinList none(env.allocator);
    REQUIRE(env.registry.CollectPins(document.document, graph, *document.Find(bare), none));
    CHECK(none.Size() == 0);
}

// 없는 핀(리뷰 반영): 낡은 출력 키를 두 노드가 받아도, 낡은 입력 키에 간선이 있어도
// PatchPinMissing은 키마다 하나다. 키가 노드의 고아 핀이면 RetainedPinConnected 하나이고
// PatchPinMissing은 없다.
TEST(SoundGraphPatch_PinMissingOncePerKey) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    BuildPassPatch(patch);
    AddPatch(patches, PatchId(30), "Pass", patch);

    {
        constexpr PinSpec outputs[] = {{"Old", SoundPinType::Float}, {"Y", SoundPinType::Float}};
        SoundDocument document(env);
        const Guid call = document.Add("Sound.Patch",
                                       CallRecord(env, PatchId(30), Span<const PinSpec>(PassInputs),
                                                  Span<const PinSpec>(outputs)));
        const Guid sum = document.Add("Sound.Add.Float");
        document.Connect(call, "Old", sum, "A");
        document.Connect(call, "Old", sum, "B");
        OutputValue(document, sum, "Out");
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CompileWith(document, &patches, diagnostics));
        CHECK(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::PatchPinMissing) == 1);
        const nodegraph::GraphDiagnostic* found =
            FindDiagnostic(diagnostics, SoundGraphDiagnosticCode::PatchPinMissing);
        REQUIRE(found != nullptr);
        CHECK(found->node == call && found->pin == env.Intern("Old"));
        // 없는 키를 받는 노드는 호출 노드에서 이어져 남는다(거짓 NodePruned 없음).
        CHECK(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::NodePruned) == 0);
    }

    {
        constexpr PinSpec inputs[] = {{"Old", SoundPinType::Float}, {"X", SoundPinType::Float}};
        SoundDocument document(env);
        const Guid call =
            document.Add("Sound.Patch", CallRecord(env, PatchId(30), Span<const PinSpec>(inputs),
                                                   Span<const PinSpec>(PassOutputs)));
        const Guid source = document.AddInput("Sound.Input.Float", "F", 1.0f);
        document.Connect(source, "Value", call, "Old");
        OutputValue(document, call, "Y");
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CompileWith(document, &patches, diagnostics));
        CHECK(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::PatchPinMissing) == 1);
        CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::PatchPinMissing, call, ""));
    }

    {
        SoundDocument document(env);
        const Guid call = CallPass(document, PatchId(30));
        const Guid source = document.AddInput("Sound.Input.Float", "F", 1.0f);
        nodegraph::RetainedPin retained(env.allocator);
        retained.key = env.Intern("Old");
        retained.direction = nodegraph::PinDirection::Input;
        retained.lastType = static_cast<uint32>(SoundPinType::Float);
        REQUIRE(document.Find(call)->retainedPins.TryPushBack(Move(retained)));
        document.Connect(source, "Value", call, "Old");
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CompileWith(document, &patches, diagnostics));
        CHECK(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::RetainedPinConnected) == 1);
        CHECK(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::PatchPinMissing) == 0);
    }
}

// Patch 출력이 핀 기본값뿐이어도(간선 없음) 호출 노드에 NodePruned가 없고 값은 그 기본값이다.
TEST(SoundGraphPatch_DefaultOnlyOutput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    constexpr float Value = 4.0f;
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid y = patch.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
    patch.SetValue(y, "Value", FloatValue(env, Value));
    AddPatch(patches, PatchId(31), "Constant", patch);

    SoundDocument document(env);
    const Guid call = document.Add(
        "Sound.Patch", CallRecord(env, PatchId(31), Empty(), Span<const PinSpec>(PassOutputs)));
    OutputValue(document, call, "Y");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    CHECK(FirstSample(compiled.Value(), env.allocator) == Value);
}

// Patch 검사의 재귀는 자기 에셋에서 시작한다: 자기를 부르는 Patch를 검사하면 그 호출 노드 위치(접두
// 없음)의 RecursivePatch 하나다.
TEST(SoundGraphPatch_CheckSelfRecursion) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundGraphPatchSources patches(env.allocator);
    SoundDocument patch(env);
    const Guid call = patch.Add("Sound.Patch", CallRecord(env, SoundTestAssetId, Empty(), Empty()));
    AddPatch(patches, SoundTestAssetId, "Self", patch);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CheckPatch(patch, &patches, diagnostics));
    CHECK(CountDiagnostics(diagnostics, SoundGraphDiagnosticCode::RecursivePatch) == 1);
    CHECK(DiagnosedAt(diagnostics, SoundGraphDiagnosticCode::RecursivePatch, call,
                      "The patch calls itself"));
}

// 공유 묶음(AU10f9b1): 같은 Patch "Rand"(Random Get → Y)를 부른 두 호출 노드의 출력 합 → 출력인
// 문서를 컴파일해 공유 묶음 수를 센다. nested면 바깥이 Patch "A"·"B"를 부르고 둘이 저마다 Rand를
// 부른다.
namespace {

// shuffle이면 Random Get 대신 Shuffle(속성 없음 — behavior는 쓰지 않는다)이다.
uint32 SharedGroupsOf(int32 behavior, bool nested, bool shuffle = false) noexcept {
    SoundToolsEnv env;
    if (!env.ready) {
        platform::Fatal("Sound graph shared group test environment was not ready");
    }

    SoundGraphPatchSources patches(env.allocator);
    SoundDocument rand(env);
    SoundArrayRandomProperties properties;
    properties.sharedStateBehavior = behavior;
    const Guid get = shuffle ? rand.Add("Sound.ArrayShuffle.Float")
                             : rand.Add("Sound.ArrayRandomGet.Float", env.Save(properties));
    const Guid y = rand.Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
    rand.Connect(get, "Value", y, "Value");
    AddPatch(patches, PatchId(40), "Rand", rand);
    const auto call = [&](SoundDocument& document, Guid patch) noexcept {
        return document.Add("Sound.Patch",
                            CallRecord(env, patch, Empty(), Span<const PinSpec>(PassOutputs)));
    };

    Guid first = PatchId(40);
    Guid second = PatchId(40);
    if (nested) {
        SoundDocument outerA(env);
        SoundDocument outerB(env);
        SoundDocument* outers[] = {&outerA, &outerB};
        for (SoundDocument* outer : outers) {
            const Guid inner = call(*outer, PatchId(40));
            const Guid out = outer->Add("Sound.ValueOutput.Float", OutputRecord(env, "Y"));
            outer->Connect(inner, "Y", out, "Value");
        }

        AddPatch(patches, PatchId(41), "A", outerA);
        AddPatch(patches, PatchId(42), "B", outerB);
        first = PatchId(41);
        second = PatchId(42);
    }

    SoundDocument document(env);
    const Guid left = call(document, first);
    const Guid right = call(document, second);
    const Guid sum = document.Add("Sound.Add.Float");
    document.Connect(left, "Y", sum, "A");
    document.Connect(right, "Y", sum, "B");
    OutputValue(document, sum, "Out");
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, &patches, diagnostics);
    const StringView runtime = shuffle ? "Sound.ArrayShuffle" : "Sound.ArrayRandomGet";
    if (!compiled || CountRuntimeNodes(*compiled.Value(), runtime) != 2) {
        platform::Fatal("Sound graph shared group test document was not compiled");
    }

    return compiled.Value()->SharedGroupCount();
}

} // namespace

// 공유 묶음 키(AU10f9b1 — 3.57.46절): 같은 Patch를 두 번 부르면
// SameNode·SameNodeInComposition·Shuffle은 한 칸, SameData는 노드마다다. 다른 Patch(A·B)에서 부른
// 같은 Patch는 SameNodeInComposition이면 바깥 사슬이 달라 따로, SameNode면 같은 가장 안쪽 Patch라
// 같이다. 주 그래프의 Random Get 둘은 원래 노드가 달라 따로다.
TEST(SoundGraphPatch_SharedGroups) {
    constexpr int32 SameNode = 0;
    constexpr int32 Composition = 1;
    constexpr int32 SameData = 2;
    CHECK(SharedGroupsOf(SameNode, false) == 1);
    CHECK(SharedGroupsOf(Composition, false) == 1);
    CHECK(SharedGroupsOf(SameData, false) == 2);
    CHECK(SharedGroupsOf(SameNode, true) == 1);
    CHECK(SharedGroupsOf(Composition, true) == 2);
    CHECK(SharedGroupsOf(SameData, true) == 2);
    // Shuffle은 SameNodeInComposition 키다: 같은 바깥 사슬이면 한 칸, 다른 사슬이면 따로.
    CHECK(SharedGroupsOf(SameNode, false, true) == 1);
    CHECK(SharedGroupsOf(SameNode, true, true) == 2);

    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    SoundArrayRandomProperties properties;
    properties.sharedStateBehavior = SameNode;
    const Guid left = document.Add("Sound.ArrayRandomGet.Float", env.Save(properties));
    const Guid right = document.Add("Sound.ArrayRandomGet.Float", env.Save(properties));
    const Guid sum = document.Add("Sound.Add.Float");
    document.Connect(left, "Value", sum, "A");
    document.Connect(right, "Value", sum, "B");
    OutputValue(document, sum, "Out");
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, nullptr, diagnostics);
    REQUIRE(compiled);
    CHECK(compiled.Value()->SharedGroupCount() == 2);
}

} // namespace sound_graph_patch_compile_tests_file
