#include "SoundGraphToolsTestEnv.h"

#include <SoundGraph/SoundGraphInstance.h>

// AU10f7a1 그래프 값 출력 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.44절):
// Sound.ValueOutput.* 노드가 이름 붙은 값 출력이 되고(가지치기에서 살아남음), 이름 빈·중복·연결
// 없음·형식 다름은 진단이다.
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

} // namespace sound_graph_value_output_compile_tests_file
