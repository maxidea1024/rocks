#include "SoundGraphToolsTestEnv.h"

// AU10f7b Send·Receive 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.44절): 주소 속성이
// 프로그램 주소 표 번호(settings.ints[1])가 되고 같은 (이름, 형식)은 한 칸이다, Send는 출력이
// 없어도 가지치기되지 않는다(출처도 남는다), 빈 주소는 EmptyAddress다.
namespace sound_graph_transmit_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

Array<uint8> Address(SoundToolsEnv& env, StringView address) noexcept {
    SoundTransmitProperties properties(env.objects.ObjectAllocator());
    if (!properties.address.TryAssign(address)) {
        platform::Fatal("Sound graph transmit test address was not assigned");
    }

    return env.Save(properties);
}

Array<uint8> OutputName(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphOutputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph transmit test output name was not assigned");
    }

    return env.Save(properties);
}

// 사인 → mono 출력이다(시험 바탕).
void AudioOutput(SoundDocument& document) noexcept {
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(sine, "Audio", output, "Out 0");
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

// Add(Float) → Send.Float "Level", Receive.Float "Level" → 값 출력: 주소 하나, 두 노드 모두
// 그 번호, Send·Add는 가지치기되지 않는다.
TEST(SoundGraphTools_TransmitCompiles) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    AudioOutput(document);
    const Guid add = document.Add("Sound.Add.Float");
    const Guid send = document.Add("Sound.Send.Float", Address(env, "Level"));
    const Guid receive = document.Add("Sound.Receive.Float", Address(env, "Level"));
    const Guid output = document.Add("Sound.ValueOutput.Float", OutputName(env, "Got"));
    document.Connect(add, "Out", send, "Value");
    document.Connect(receive, "Value", output, "Value");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    const Span<const SoundGraphAddress> addresses = compiled.Value()->Addresses();
    REQUIRE(addresses.Size() == 1);
    CHECK(addresses[0].name.View() == "Level");
    CHECK(addresses[0].type == SoundPinType::Float);
    const SoundGraphNodeRecord* sent = FindNode(*compiled.Value(), "Sound.Send");
    const SoundGraphNodeRecord* received = FindNode(*compiled.Value(), "Sound.Receive");
    REQUIRE(sent != nullptr);
    REQUIRE(received != nullptr);
    CHECK(sent->settings.ints[0] == static_cast<int32>(SoundPinType::Float));
    CHECK(sent->settings.ints[1] == 0);
    CHECK(received->settings.ints[1] == 0);
    CHECK(FindNode(*compiled.Value(), "Sound.Add.Float") != nullptr);
    CHECK(!HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                         nodegraph::GraphDiagnosticSeverity::Warning));
}

// 이름이 같아도 형식이 다르면 다른 주소다. 어디에도 닿지 않는 Receive는 가지치기되고 표에 없다.
TEST(SoundGraphTools_TransmitAddressPerType) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    AudioOutput(document);
    const Guid sendFloat = document.Add("Sound.Send.Float", Address(env, "Level"));
    const Guid sendInt = document.Add("Sound.Send.Int", Address(env, "Level"));
    (void)document.Add("Sound.Receive.Bool", Address(env, "Unused"));
    (void)sendFloat;
    (void)sendInt;
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    const Span<const SoundGraphAddress> addresses = compiled.Value()->Addresses();
    REQUIRE(addresses.Size() == 2);
    CHECK(addresses[0].type != addresses[1].type);
    CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::NodePruned,
                        nodegraph::GraphDiagnosticSeverity::Warning));
}

// 빈 주소는 EmptyAddress 오류다.
TEST(SoundGraphTools_TransmitEmptyAddress) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    AudioOutput(document);
    (void)document.Add("Sound.Send.Trigger", Address(env, ""));
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!document.Compile(diagnostics, {}));
    CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::EmptyAddress,
                        nodegraph::GraphDiagnosticSeverity::Error));
}

} // namespace sound_graph_transmit_compile_tests_file
