#include "SoundGraphToolsTestEnv.h"

#include <Core/Math/MathUtility.h>
#include <SoundGraph/SoundGraphInstance.h>

// AU10f5c2 그래프 변수 시험이다(Docs/Design/AudioSystem 3.57.28절 — UE 5.8 의미): Get은 같은 블록의
// Set 값(별칭), Get Delayed는 직전 블록 값(첫 블록·Reset 뒤 처음 값)이라 되먹임이 된다, Set 없는
// Get은 처음 값, Set 기본값, Audio 변수의 한 블록 지연, 이름 묶음 진단(빈 이름·타입/처음 값 다름·
// Set 둘·자기 순환·출력에 고정 값).
namespace sound_graph_variable_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr uint32 CounterBlocks = 4;
constexpr float InitialValue = 0.25f;
constexpr float SetDefaultValue = 0.75f;

Array<uint8> VariableRecord(SoundToolsEnv& env, StringView name, float value = 0.0f,
                            int32 intValue = 0) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph variable test name was not assigned");
    }

    properties.floatValue = value;
    properties.intValue = intValue;
    return env.Save(properties);
}

UniquePtr<SoundGraphInstance> Instantiate(SharedPtr<const SoundGraphProgram> program,
                                          Allocator& allocator) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), SoundNodeEnvironment{}, allocator);
    if (!made) {
        platform::Fatal("Sound graph variable test instance was not created");
    }

    return Move(made.Value());
}

// 값 → Gain(Float → Audio 자동 변환) → mono 출력이다(출력 표본 = 블록 값).
void OutputValue(SoundDocument& document, Guid from, StringView pin) noexcept {
    const Guid gain = document.Add("Sound.Gain");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(from, pin, gain, "In");
    document.Connect(gain, "Out", output, "Out 0");
}

} // namespace

// 되먹임 계수기: Get Delayed(acc, 0) + 1 → Set(acc), Get(acc) → 출력. Get은 같은 블록의 Set 값이라
// 블록 k의 출력은 k + 1이다. Reset은 처음 값으로 돌아간다(UE Set Reset).
TEST(SoundGraphTools_VariableFeedbackCounter) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid delayed = document.Add("Sound.VariableGetDelayed.Float", VariableRecord(env, "acc"));
    const Guid add = document.Add("Sound.Add.Float");
    const Guid set = document.Add("Sound.VariableSet.Float", VariableRecord(env, "acc"));
    const Guid get = document.Add("Sound.VariableGet.Float", VariableRecord(env, "acc"));
    SoundPinValue one(env.objects.ObjectAllocator());
    one.floatValue = 1.0f;
    document.SetValue(add, "B", one);
    document.Connect(delayed, "Value", add, "A");
    document.Connect(add, "Out", set, "Value");
    OutputValue(document, get, "Value");
    REQUIRE(document.ready);

    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    UniquePtr<SoundGraphInstance> instance = Instantiate(compiled.Value(), env.allocator);
    for (uint32 block = 0; block < CounterBlocks; ++block) {
        instance->RenderBlock();
        CHECK(instance->Output(0)[0] == static_cast<float>(block + 1));
        CHECK(instance->Output(0)[Block - 1] == static_cast<float>(block + 1));
    }

    instance->Reset();
    instance->RenderBlock();
    CHECK(instance->Output(0)[0] == 1.0f);
}

// Set 없는 Get은 처음 값, 연결 없는 Set은 그 핀 기본값이다(UE Set Value 기본값).
TEST(SoundGraphTools_VariableLiteralValues) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument initial(env);
    OutputValue(initial,
                initial.Add("Sound.VariableGet.Float", VariableRecord(env, "x", InitialValue)),
                "Value");
    REQUIRE(initial.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = initial.Compile(diagnostics, {});
    REQUIRE(compiled);
    UniquePtr<SoundGraphInstance> first = Instantiate(compiled.Value(), env.allocator);
    first->RenderBlock();
    CHECK(first->Output(0)[0] == InitialValue);

    SoundDocument setDefault(env);
    const Guid set =
        setDefault.Add("Sound.VariableSet.Float", VariableRecord(env, "y", InitialValue));
    SoundPinValue value(env.objects.ObjectAllocator());
    value.floatValue = SetDefaultValue;
    setDefault.SetValue(set, "Value", value);
    OutputValue(setDefault,
                setDefault.Add("Sound.VariableGet.Float", VariableRecord(env, "y", InitialValue)),
                "Value");
    REQUIRE(setDefault.ready);
    nodegraph::GraphDiagnosticList setDiagnostics(env.allocator);
    auto setCompiled = setDefault.Compile(setDiagnostics, {});
    REQUIRE(setCompiled);
    UniquePtr<SoundGraphInstance> second = Instantiate(setCompiled.Value(), env.allocator);
    second->RenderBlock();
    CHECK(second->Output(0)[0] == SetDefaultValue);
}

// Audio 변수: Clip → Set(sig), Get Delayed(sig) → 출력은 정확히 한 블록 늦다(첫 블록 무음).
TEST(SoundGraphTools_VariableAudioDelay) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    constexpr Guid ClipAsset{0x534e44434c495031ull, 1};
    SoundDocument document(env);
    const Guid onPlay = document.Add("Sound.OnPlay");
    const Guid player = document.Add("Sound.ClipPlayer.Mono");
    const Guid set = document.Add("Sound.VariableSet.Audio", VariableRecord(env, "sig"));
    const Guid delayed = document.Add("Sound.VariableGetDelayed.Audio", VariableRecord(env, "sig"));
    const Guid output = document.Add("Sound.Output.Mono");
    SoundPinValue clip(env.objects.ObjectAllocator());
    clip.clipAsset = AssetId{ClipAsset};
    document.SetValue(player, "Clip", clip);
    document.Connect(onPlay, "On Play", player, "Play");
    document.Connect(player, "Out 0", set, "Value");
    document.Connect(delayed, "Value", output, "Out 0");
    REQUIRE(document.ready);

    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    const Guid clips[] = {ClipAsset};
    auto compiled = document.Compile(diagnostics, Span<const Guid>(clips));
    REQUIRE(compiled);
    UniquePtr<SoundGraphInstance> instance = Instantiate(
        Runnable(*compiled.Value(), RampClip(env.allocator), env.allocator), env.allocator);
    instance->RenderBlock();
    CHECK(instance->Output(0)[Block - 1] == 0.0f);
    instance->RenderBlock();
    CHECK(math::Abs(instance->Output(0)[1] - SoundRampStep) < 1.0e-7f);
    CHECK(math::Abs(instance->Output(0)[Block - 1] -
                    static_cast<float>(Block - 1) * SoundRampStep) < 1.0e-6f);
}

// 진단: 빈 이름, 같은 이름의 타입·처음 값 다름, Set 둘, Set이 자기 Get에 닿음(되먹임은 Get
// Delayed로만), Set 없는 Audio 변수 → 출력(고정 값).
TEST(SoundGraphTools_VariableDiagnostics) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const auto compileFails = [&](SoundDocument& document, SoundGraphDiagnosticCode code) noexcept {
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = document.Compile(diagnostics, {});
        return !compiled && HasDiagnostic(diagnostics, code);
    };

    SoundDocument empty(env);
    OutputValue(empty, empty.Add("Sound.VariableGet.Float", VariableRecord(env, "")), "Value");
    CHECK(compileFails(empty, SoundGraphDiagnosticCode::VariableEmptyName));

    SoundDocument types(env);
    OutputValue(types, types.Add("Sound.VariableGet.Float", VariableRecord(env, "v")), "Value");
    (void)types.Add("Sound.VariableSet.Int", VariableRecord(env, "v"));
    CHECK(compileFails(types, SoundGraphDiagnosticCode::VariableMismatch));

    SoundDocument initials(env);
    OutputValue(initials, initials.Add("Sound.VariableGet.Float", VariableRecord(env, "v", 1.0f)),
                "Value");
    (void)initials.Add("Sound.VariableSet.Float", VariableRecord(env, "v", 2.0f));
    CHECK(compileFails(initials, SoundGraphDiagnosticCode::VariableMismatch));

    SoundDocument sets(env);
    OutputValue(sets, sets.Add("Sound.VariableGet.Float", VariableRecord(env, "v")), "Value");
    (void)sets.Add("Sound.VariableSet.Float", VariableRecord(env, "v"));
    (void)sets.Add("Sound.VariableSet.Float", VariableRecord(env, "v"));
    CHECK(compileFails(sets, SoundGraphDiagnosticCode::VariableMultipleSet));

    SoundDocument cycle(env);
    const Guid get = cycle.Add("Sound.VariableGet.Float", VariableRecord(env, "v"));
    const Guid set = cycle.Add("Sound.VariableSet.Float", VariableRecord(env, "v"));
    cycle.Connect(get, "Value", set, "Value");
    OutputValue(cycle, cycle.Add("Sound.VariableGet.Float", VariableRecord(env, "v")), "Value");
    CHECK(compileFails(cycle, SoundGraphDiagnosticCode::Cycle));
}

// Set이 없는 Audio 변수를 출력에 바로 이으면 무음이다.
TEST(SoundGraphTools_VariableSilentOutput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid silent = document.Add("Sound.VariableGet.Audio", VariableRecord(env, "a"));
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(silent, "Value", output, "Out 0");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    UniquePtr<SoundGraphInstance> instance = Instantiate(compiled.Value(), env.allocator);
    instance->RenderBlock();
    CHECK(instance->Output(0)[0] == 0.0f && instance->Output(0)[Block - 1] == 0.0f);
}

// Int Set 입력에 Float를 이으면 Set에서 바뀐다(Get Float는 잘린 값 — UE Set 값은 변수 타입).
TEST(SoundGraphTools_VariableSetConverts) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid value = document.Add("Sound.VariableGet.Float", VariableRecord(env, "f", 2.75f));
    const Guid set = document.Add("Sound.VariableSet.Int", VariableRecord(env, "i"));
    const Guid get = document.Add("Sound.VariableGet.Int", VariableRecord(env, "i"));
    document.Connect(value, "Value", set, "Value");
    const Guid toFloat = document.Add("Sound.Add.Float");
    document.Connect(get, "Value", toFloat, "A");
    OutputValue(document, toFloat, "Out");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    UniquePtr<SoundGraphInstance> instance = Instantiate(compiled.Value(), env.allocator);
    instance->RenderBlock();
    CHECK(instance->Output(0)[0] == 2.0f);
}

} // namespace sound_graph_variable_tests_file
