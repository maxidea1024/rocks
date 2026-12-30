#include "SoundGraphToolsTestEnv.h"

#include <SoundGraphTools/SoundGraphAssetTools.h>

// AU10f7d 신호 버스 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.44절): Read·Write 노드의 버스
// 에셋 id가 신호 버스 표 번호(settings.ints[1])가 되고 채널은 ints[0]이다, Write는 출력과 이어지지
// 않아도 남는다(sink), 프로그램은 표 순서의 칸을 갖는다, 문서가 쓰는 id 모음, 표에 없는 id는
// UnresolvedSignalBus, 칸 한도 초과는 TooManySignalBuses다.
namespace sound_graph_signal_bus_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr uint64 BusIdHigh = 0x534e44425553ull;
constexpr Guid ReadBus{BusIdHigh, 1};
constexpr Guid WriteBus{BusIdHigh, 2};
constexpr Guid UnknownBus{BusIdHigh, 9};
constexpr int32 StereoChannels = 2;
constexpr int32 MonoChannels = 1;

Array<uint8> Bus(SoundToolsEnv& env, Guid asset) noexcept {
    SoundSignalBusProperties properties;
    properties.busAsset = AssetId{asset};
    return env.Save(properties);
}

const SoundGraphNodeRecord* FindNode(const SoundGraphProgram& program, StringView id) noexcept {
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        if (node.type->id == id) {
            return &node;
        }
    }

    return nullptr;
}

// Read(2ch, readAsset) → stereo 출력, 사인 → Write(1ch, WriteBus)다(Write는 출력에 잇지 않는다).
void BusDocument(SoundToolsEnv& env, SoundDocument& document, Guid readAsset) noexcept {
    const Guid read = document.Add("Sound.SignalBusRead.2", Bus(env, readAsset));
    const Guid output = document.Add("Sound.Output.Stereo");
    document.Connect(read, "Out 0", output, "Out 0");
    document.Connect(read, "Out 1", output, "Out 1");
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid write = document.Add("Sound.SignalBusWrite.1", Bus(env, WriteBus));
    document.Connect(sine, "Audio", write, "In 0");
}

} // namespace

// 속성 id → 표 번호, 채널 설정, Write는 sink로 남고 프로그램 칸 수는 표 수다. 버스가 없는 노드는
// −1이다.
TEST(SoundGraphTools_SignalBusCompiles) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    BusDocument(env, document, ReadBus);
    REQUIRE(document.ready);
    const Guid buses[] = {WriteBus, ReadBus};
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {}, false, {}, {}, Span<const Guid>(buses, 2));
    REQUIRE(compiled);
    CHECK(compiled.Value()->SignalBusSlots() == 2);
    const SoundGraphNodeRecord* read = FindNode(*compiled.Value(), "Sound.SignalBusRead");
    const SoundGraphNodeRecord* write = FindNode(*compiled.Value(), "Sound.SignalBusWrite");
    REQUIRE(read != nullptr);
    REQUIRE(write != nullptr);
    CHECK(read->settings.ints[0] == StereoChannels);
    CHECK(read->settings.ints[1] == 1);
    CHECK(write->settings.ints[0] == MonoChannels);
    CHECK(write->settings.ints[1] == 0);

    SoundDocument empty(env);
    BusDocument(env, empty, Guid{});
    REQUIRE(empty.ready);
    nodegraph::GraphDiagnosticList emptyDiagnostics(env.allocator);
    auto none = empty.Compile(emptyDiagnostics, {}, false, {}, {}, Span<const Guid>(buses, 2));
    REQUIRE(none);
    const SoundGraphNodeRecord* silent = FindNode(*none.Value(), "Sound.SignalBusRead");
    REQUIRE(silent != nullptr);
    CHECK(silent->settings.ints[1] == -1);
}

// 문서가 쓰는 버스 id 모음(id 순, 중복·0 없음)이다.
TEST(SoundGraphTools_SignalBusIds) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    BusDocument(env, document, ReadBus);
    (void)document.Add("Sound.SignalBusRead.8", Bus(env, WriteBus));
    (void)document.Add("Sound.SignalBusWrite.4", Bus(env, Guid{}));
    REQUIRE(document.ready);
    Array<Guid> buses(env.allocator);
    REQUIRE(CollectSoundGraphSignalBusIds(document.document, env.allocator, buses));
    REQUIRE(buses.Size() == 2);
    CHECK(buses[0] == ReadBus);
    CHECK(buses[1] == WriteBus);
}

// 표에 없는 id는 UnresolvedSignalBus, 칸 한도를 넘는 표는 TooManySignalBuses 오류다.
TEST(SoundGraphTools_SignalBusErrors) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    {
        SoundDocument document(env);
        BusDocument(env, document, UnknownBus);
        REQUIRE(document.ready);
        const Guid buses[] = {WriteBus, ReadBus};
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!document.Compile(diagnostics, {}, false, {}, {}, Span<const Guid>(buses, 2)));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::UnresolvedSignalBus,
                            nodegraph::GraphDiagnosticSeverity::Error));
    }

    {
        SoundDocument document(env);
        BusDocument(env, document, ReadBus);
        REQUIRE(document.ready);
        Guid buses[MaxSoundGraphSignalBuses + 1];
        for (uint32 index = 0; index <= MaxSoundGraphSignalBuses; ++index) {
            buses[index] = Guid{BusIdHigh, 100 + index};
        }

        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!document.Compile(diagnostics, {}, false, {}, {},
                                Span<const Guid>(buses, MaxSoundGraphSignalBuses + 1)));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::TooManySignalBuses,
                            nodegraph::GraphDiagnosticSeverity::Error));
    }
}

} // namespace sound_graph_signal_bus_compile_tests_file
