#include "SoundGraphToolsTestEnv.h"

// AU10f7f Wave Writer 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.44절): 변형 채널이
// settings.ints[0]이 되고 출력과 이어지지 않아도 남으며(sink) 그 출처도 남는다, 쿠킹 컴파일
// (stripEditorOnly)은 Wave Writer와 그 노드로만 가던 출처를 진단 없이 지운다.
namespace sound_graph_wave_writer_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr int32 StereoChannels = 2;

// 사인 → mono 출력, 사인·톱니 → Wave Writer(2ch) In 0·In 1, OnPlay 없음이다(톱니는 Wave Writer로만
// 간다).
void WriterDocument(SoundDocument& document) noexcept {
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid saw = document.Add("Sound.Oscillator.Saw");
    const Guid output = document.Add("Sound.Output.Mono");
    const Guid writer = document.Add("Sound.WaveWriter.2");
    document.Connect(sine, "Audio", output, "Out 0");
    document.Connect(sine, "Audio", writer, "In 0");
    document.Connect(saw, "Audio", writer, "In 1");
}

uint32 CountNodes(const SoundGraphProgram& program, StringView id) noexcept {
    uint32 count = 0;
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        count += node.type->id == id ? 1u : 0u;
    }

    return count;
}

const SoundGraphNodeRecord* FindNode(const SoundGraphProgram& program, StringView id) noexcept {
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        if (node.type->id == id) {
            return &node;
        }
    }

    return nullptr;
}

} // namespace

// 편집 컴파일은 Wave Writer(ints[0] 2)와 톱니를 남기고 가지치기 경고가 없다.
TEST(SoundGraphTools_WaveWriterKeptInEditor) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    WriterDocument(document);
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    const SoundGraphNodeRecord* writer = FindNode(*compiled.Value(), "Sound.WaveWriter");
    REQUIRE(writer != nullptr);
    CHECK(writer->settings.ints[0] == StereoChannels);
    CHECK(CountNodes(*compiled.Value(), "Sound.Oscillator") == 2);
    CHECK(!HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                         nodegraph::GraphDiagnosticSeverity::Warning));
}

// 쿠킹 컴파일은 Wave Writer와 그 노드로만 가던 톱니를 진단 없이 지운다.
TEST(SoundGraphTools_WaveWriterStrippedInCook) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    WriterDocument(document);
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {}, true);
    REQUIRE(compiled);
    CHECK(FindNode(*compiled.Value(), "Sound.WaveWriter") == nullptr);
    CHECK(CountNodes(*compiled.Value(), "Sound.Oscillator") == 1);
    CHECK(!HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                         nodegraph::GraphDiagnosticSeverity::Warning));
}

} // namespace sound_graph_wave_writer_compile_tests_file
