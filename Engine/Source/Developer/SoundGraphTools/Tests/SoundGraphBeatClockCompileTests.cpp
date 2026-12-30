#include "SoundGraphToolsTestEnv.h"

// AU10f7e BeatClock 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.44절): 속성의 시계 이름이
// 프로그램 시계 이름 표 번호(settings.ints[0])가 되고 같은 이름은 같은 번호, 빈 이름은 −1이다.
// 이름 표가 한도를 넘으면 TooManyBeatClocks다.
namespace sound_graph_beat_clock_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr int32 NoClock = -1;

Array<uint8> Clock(SoundToolsEnv& env, StringView name) noexcept {
    SoundBeatClockProperties properties(env.objects.ObjectAllocator());
    if (!properties.clock.TryAssign(name)) {
        platform::Fatal("Sound graph beat clock test name was not assigned");
    }

    return env.Save(properties);
}

Array<uint8> OutputName(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphOutputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph beat clock test output name was not assigned");
    }

    return env.Save(properties);
}

// 사인 → mono 출력이다.
void AudioOutput(SoundDocument& document) noexcept {
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(sine, "Audio", output, "Out 0");
}

// BeatClock(name)의 Beat를 Int 값 출력 output에 잇는다(값 출력이 노드를 살린다).
void AddClock(SoundToolsEnv& env, SoundDocument& document, StringView name,
              StringView output) noexcept {
    const Guid clock = document.Add("Sound.BeatClock", Clock(env, name));
    const Guid value = document.Add("Sound.ValueOutput.Int", OutputName(env, output));
    document.Connect(clock, "Beat", value, "Value");
}

} // namespace

// "Main"·"Alt"·"Main"·빈 이름: 이름 표는 둘, Main 노드 둘은 같은 번호, 빈 이름은 −1이다.
TEST(SoundGraphTools_BeatClockCompiles) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    AudioOutput(document);
    AddClock(env, document, "Main", "B0");
    AddClock(env, document, "Alt", "B1");
    AddClock(env, document, "Main", "B2");
    AddClock(env, document, "", "B3");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    const Span<const String> clocks = compiled.Value()->BeatClocks();
    REQUIRE(clocks.Size() == 2);
    uint32 main = 0;
    uint32 alt = 0;
    uint32 none = 0;
    for (const SoundGraphNodeRecord& node : compiled.Value()->Nodes()) {
        if (node.type->id != StringView("Sound.BeatClock")) {
            continue;
        }

        const int32 index = node.settings.ints[0];
        if (index == NoClock) {
            ++none;
            continue;
        }

        REQUIRE(index >= 0 && static_cast<uint32>(index) < clocks.Size());
        main += clocks[index].View() == StringView("Main") ? 1u : 0u;
        alt += clocks[index].View() == StringView("Alt") ? 1u : 0u;
    }

    CHECK(main == 2);
    CHECK(alt == 1);
    CHECK(none == 1);
}

// 서로 다른 이름이 한도보다 하나 많으면 TooManyBeatClocks 오류다.
TEST(SoundGraphTools_BeatClockTooMany) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    AudioOutput(document);
    char name[2] = {'A', 0};
    char output[3] = {'B', 'A', 0};
    for (uint32 index = 0; index <= MaxSoundGraphBeatClocks; ++index) {
        name[0] = static_cast<char>('A' + index);
        output[1] = name[0];
        AddClock(env, document, StringView(name, 1), StringView(output, 2));
    }

    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!document.Compile(diagnostics, {}));
    CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::TooManyBeatClocks,
                        nodegraph::GraphDiagnosticSeverity::Error));
}

} // namespace sound_graph_beat_clock_compile_tests_file
