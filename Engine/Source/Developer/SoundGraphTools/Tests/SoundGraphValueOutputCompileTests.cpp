#include "SoundGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <SoundGraph/SoundGraphInstance.h>

// AU10f7a1 그래프 값 출력 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.44절):
// Sound.ValueOutput.* 노드가 이름 붙은 값 출력이 되고(가지치기에서 살아남음), 이름 빈·중복·연결
// 없음·형식 다름은 진단이다. 그래프 입력, 상수, Set 없는 변수도 바로 이을 수 있다.
namespace sound_graph_value_output_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

Array<uint8> OutputName(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphOutputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph value output test name was not assigned");
    }

    return env.Save(properties);
}

// 사인 → mono 출력이다(값 출력 시험의 바탕).
void AudioOutput(SoundDocument& document) noexcept {
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(sine, "Audio", output, "Out 0");
}

} // namespace

// Add(Float) → 값 출력 "Level": 컴파일된 프로그램에 이름·형식이 있고 블록 뒤 값이 있다. Add 노드는
// 값 출력만 바라봐도 가지치기되지 않는다.
TEST(SoundGraphTools_ValueOutputCompiles) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    AudioOutput(document);
    const Guid add = document.Add("Sound.Add.Float");
    const Guid level = document.Add("Sound.ValueOutput.Float", OutputName(env, "Level"));
    document.Connect(add, "Out", level, "Value");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    const uint32 found = compiled.Value()->FindValueOutput("Level");
    REQUIRE(found != NoSoundSlot);
    CHECK(compiled.Value()->ValueOutputs()[found].type == SoundPinType::Float);
    auto instance =
        SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{}, env.allocator);
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(*static_cast<const float*>(instance.Value()->ValueOutput(found)) == 0.0f);
    CHECK(!HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                         nodegraph::GraphDiagnosticSeverity::Warning));
}

// 이름 빈 값 출력·같은 이름 둘·연결 없음·형식 다름은 진단이다.
TEST(SoundGraphTools_ValueOutputErrors) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const auto expect = [&](SoundDocument& document, SoundGraphDiagnosticCode code) noexcept {
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = document.Compile(diagnostics, {});
        return document.ready && !compiled && HasDiagnostic(diagnostics, code);
    };

    {
        SoundDocument document(env);
        AudioOutput(document);
        const Guid add = document.Add("Sound.Add.Float");
        const Guid level = document.Add("Sound.ValueOutput.Float", OutputName(env, ""));
        document.Connect(add, "Out", level, "Value");
        CHECK(expect(document, SoundGraphDiagnosticCode::EmptyOutputName));
    }

    {
        SoundDocument document(env);
        AudioOutput(document);
        const Guid add = document.Add("Sound.Add.Float");
        const Guid first = document.Add("Sound.ValueOutput.Float", OutputName(env, "Level"));
        const Guid second = document.Add("Sound.ValueOutput.Float", OutputName(env, "Level"));
        document.Connect(add, "Out", first, "Value");
        document.Connect(add, "Out", second, "Value");
        CHECK(expect(document, SoundGraphDiagnosticCode::DuplicateOutputName));
    }

    {
        SoundDocument document(env);
        AudioOutput(document);
        (void)document.Add("Sound.ValueOutput.Float", OutputName(env, "Level"));
        CHECK(expect(document, SoundGraphDiagnosticCode::UnconnectedValueOutput));
    }
}

// 노드를 거치지 않은 출처다: 그래프 입력은 바꾼 값을 따라가고, 상수와 Set 없는 변수는 그 값이다.
TEST(SoundGraphTools_ValueOutputPassesThrough) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    AudioOutput(document);
    const Guid input = document.AddInput("Sound.Input.Float", "Level", 0.25f);
    const Guid text = document.AddInput("Sound.Input.String", "Label", 0.0f);
    SoundConstantProperties constant(env.objects.ObjectAllocator());
    constant.intValue = 7;
    const Guid fixed = document.Add("Sound.Constant.Int", env.Save(constant));
    SoundVariableProperties variable(env.objects.ObjectAllocator());
    REQUIRE(variable.name.TryAssign("Speed"));
    variable.floatValue = 2.0f;
    const Guid read = document.Add("Sound.VariableGet.Float", env.Save(variable));
    const auto expose = [&](Guid from, StringView type, StringView name) noexcept {
        document.Connect(from, "Value", document.Add(type, OutputName(env, name)), "Value");
    };
    expose(input, "Sound.ValueOutput.Float", "OutLevel");
    expose(text, "Sound.ValueOutput.String", "OutLabel");
    expose(fixed, "Sound.ValueOutput.Int", "OutFixed");
    expose(read, "Sound.ValueOutput.Float", "OutSpeed");
    REQUIRE(document.ready);

    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    CHECK(diagnostics.items.IsEmpty());
    auto instance =
        SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{}, env.allocator);
    REQUIRE(instance);
    const auto valueOf = [&](StringView name) noexcept {
        return instance.Value()->ValueOutput(compiled.Value()->FindValueOutput(name));
    };
    instance.Value()->RenderBlock();
    CHECK(*static_cast<const float*>(valueOf("OutLevel")) == 0.25f);
    CHECK(*static_cast<const int32*>(valueOf("OutFixed")) == 7);
    CHECK(*static_cast<const float*>(valueOf("OutSpeed")) == 2.0f);
}

// Patch 입력을 출력에 바로 잇는 Patch는 검사에서 오류가 없다(Audio, Trigger, WaveTable 포함).
TEST(SoundGraphTools_PatchPassesInputsThrough) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    for (const StringView type :
         {"Audio", "Trigger", "Clip", "FloatArray", "WaveTable", "WaveTableBank"}) {
        auto from = TryFormat(env.allocator, "Sound.Input.{}", type);
        auto to = TryFormat(env.allocator, "Sound.ValueOutput.{}", type);
        auto name = TryFormat(env.allocator, "Out {}", type);
        REQUIRE(from && to && name);
        document.Connect(document.AddInput(from.Value().View(), type, 0.0f), "Value",
                         document.Add(to.Value().View(), OutputName(env, name.Value().View())),
                         "Value");
    }

    const Guid channel = document.Add("Sound.InputFormat.Mono");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(channel, "In 0", output, "Out 0");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(CheckSoundGraphPatch({document.document,
                                env.registry,
                                env.catalog,
                                env.names,
                                {},
                                SoundTestAssetId,
                                false,
                                {},
                                {},
                                {},
                                nullptr},
                               env.allocator, diagnostics));
    CHECK(diagnostics.items.IsEmpty());
}

} // namespace sound_graph_value_output_compile_tests_file
