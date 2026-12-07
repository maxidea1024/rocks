#include "SoundGraphToolsTestEnv.h"

// AU10f7a2 Debug Log 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.44절): 편집 컴파일은 Debug
// Log와 그 출처를 남기고, 쿠킹 컴파일(stripEditorOnly)은 Debug Log와 그 노드로만 가던 출처를 진단
// 없이 지운다.
namespace sound_graph_debug_log_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

// 사인 → mono 출력, OnPlay → Debug Log(Float) Trigger, Add(Float) → Value To Log다(Add는 Debug
// Log로만 간다).
void DebugLogDocument(SoundDocument& document) noexcept {
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid output = document.Add("Sound.Output.Mono");
    const Guid onPlay = document.Add("Sound.OnPlay");
    const Guid add = document.Add("Sound.Add.Float");
    const Guid log = document.Add("Sound.DebugLog.Float");
    document.Connect(sine, "Audio", output, "Out 0");
    document.Connect(onPlay, "On Play", log, "Trigger");
    document.Connect(add, "Out", log, "Value To Log");
}

bool HasNode(const SoundGraphProgram& program, StringView id) noexcept {
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        if (node.type->id == id) {
            return true;
        }
    }

    return false;
}

} // namespace

// 편집 컴파일은 Debug Log·Add를 남기고 가지치기 경고가 없다.
TEST(SoundGraphTools_DebugLogKeptInEditor) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    DebugLogDocument(document);
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    CHECK(HasNode(*compiled.Value(), "Sound.DebugLog"));
    CHECK(HasNode(*compiled.Value(), "Sound.Add.Float"));
    CHECK(!HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                         nodegraph::GraphDiagnosticSeverity::Warning));
}

// 쿠킹 컴파일은 Debug Log와 그 노드로만 가던 Add를 진단 없이 지운다.
TEST(SoundGraphTools_DebugLogStrippedInCook) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    DebugLogDocument(document);
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {}, true);
    REQUIRE(compiled);
    CHECK(!HasNode(*compiled.Value(), "Sound.DebugLog"));
    CHECK(!HasNode(*compiled.Value(), "Sound.Add.Float"));
    CHECK(HasNode(*compiled.Value(), "Sound.Oscillator"));
    CHECK(!HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                         nodegraph::GraphDiagnosticSeverity::Warning));
}

} // namespace sound_graph_debug_log_compile_tests_file
