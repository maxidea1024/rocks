#include <AudioAssets/SoundPcm.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f7a1 이름 붙은 값 출력 시험이다(Docs/Design/AudioSystem 3.57.44절): 빌더 값 출력 칸을
// 인스턴스가 블록 뒤 읽게 한다, 이름 빈·Audio·중복·연결 누락·형식 다름은 빌드 오류, 직렬화 왕복이
// 이름·형식·칸을 지킨다. f7a1b 감시 칸: 켜진 칸에만 값·trigger 수·블록 수를 쓴다.
namespace sound_graph_value_output_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

// 오실레이터 → mono 출력, Float 더하기(1.5 + 2) → 값 출력 "Sum"이다.
SharedPtr<const SoundGraphProgram> SumGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    const uint32 add = builder.AddNode("Sound.Add.Float", SoundNodeSettings{}).Value();
    const uint32 output = builder.AddValueOutput("Sum", SoundPinType::Float).Value();
    const bool ok = builder.SetDefault(add, 0, SoundValue::Float(1.5f)).IsOk() &&
                    builder.SetDefault(add, 1, SoundValue::Float(2.0f)).IsOk() &&
                    builder.ConnectValueOutput(output, add, 0).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator, 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph value output test graph was not built");
    }

    return built.Value();
}

// Float 출력 "Sum"(3.5)과 OnPlay에서 64 frame 간격으로 세 번 내는 Trigger 출력 "Beat"다.
SharedPtr<const SoundGraphProgram> WatchGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    const uint32 add = builder.AddNode("Sound.Add.Float", SoundNodeSettings{}).Value();
    const uint32 repeat = builder.AddNode("Sound.TriggerRepeat", SoundNodeSettings{}).Value();
    const uint32 sum = builder.AddValueOutput("Sum", SoundPinType::Float).Value();
    const uint32 beat = builder.AddValueOutput("Beat", SoundPinType::Trigger).Value();
    constexpr double PeriodSeconds = 64.0 / static_cast<double>(audio::DefaultMixSampleRate);
    constexpr int32 Repeats = 3;
    const bool ok = builder.SetDefault(add, 0, SoundValue::Float(1.5f)).IsOk() &&
                    builder.SetDefault(add, 1, SoundValue::Float(2.0f)).IsOk() &&
                    builder.SetDefault(repeat, 2, SoundValue::Time(PeriodSeconds)).IsOk() &&
                    builder.SetDefault(repeat, 3, SoundValue::Int(Repeats)).IsOk() &&
                    builder.ConnectInput(SoundGraphOnPlayInput, repeat, 0).IsOk() &&
                    builder.ConnectValueOutput(sum, add, 0).IsOk() &&
                    builder.ConnectValueOutput(beat, repeat, 0).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator, 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph watch test graph was not built");
    }

    return built.Value();
}

float FirstValue(const SharedPtr<const SoundGraphProgram>& program, Allocator& allocator) noexcept {
    auto instance = SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator);
    if (!instance) {
        platform::Fatal("Sound graph value output test instance was not created");
    }

    instance.Value()->RenderBlock();
    return *static_cast<const float*>(instance.Value()->ValueOutput(0));
}

} // namespace

// 값 출력은 이름으로 찾고 블록 뒤 그 칸에 노드 출력 값이 있다.
TEST(SoundGraph_ValueOutputReadsSlot) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = SumGraph(allocator);
    REQUIRE(program->ValueOutputs().Size() == 1);
    CHECK(program->FindValueOutput("Sum") == 0);
    CHECK(program->FindValueOutput("Other") == NoSoundSlot);
    CHECK(program->ValueOutputs()[0].type == SoundPinType::Float);
    CHECK(FirstValue(program, allocator) == 3.5f);
}

// 빈 이름·Audio 형식·이름 중복·형식 다른 연결·연결 누락은 오류다.
TEST(SoundGraph_ValueOutputErrors) {
    SystemAllocator allocator;
    {
        SoundGraphBuilder builder(allocator);
        CHECK(!builder.AddValueOutput("", SoundPinType::Float));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TypeMismatch);
    }

    {
        SoundGraphBuilder builder(allocator);
        CHECK(!builder.AddValueOutput("Level", SoundPinType::Audio));
    }

    {
        SoundGraphBuilder builder(allocator);
        CHECK(builder.AddValueOutput("Level", SoundPinType::Float));
        CHECK(!builder.AddValueOutput("Level", SoundPinType::Int));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::DuplicateOutputName);
    }

    {
        SoundGraphBuilder builder(allocator);
        const uint32 add = builder.AddNode("Sound.Add.Float", SoundNodeSettings{}).Value();
        const uint32 output = builder.AddValueOutput("Count", SoundPinType::Int).Value();
        CHECK(!builder.ConnectValueOutput(output, add, 0));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TypeMismatch);
    }

    {
        SoundGraphBuilder builder(allocator);
        const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
        CHECK(builder.AddValueOutput("Loose", SoundPinType::Float));
        CHECK(builder.SetOutputFormat(audio::ChannelLayout::Mono));
        CHECK(builder.ConnectOutput(0, oscillator, 0));
        SoundGraphBuildError error;
        CHECK(!builder.Build(allocator, error));
        CHECK(error.code == SoundGraphBuildCode::MissingValueOutput);
        CHECK(error.pin == 0);
    }
}

// 직렬화 왕복이 값 출력(이름·형식·칸)을 지키고 다시 읽은 프로그램도 같은 값을 낸다.
TEST(SoundGraph_ValueOutputFormatRoundTrip) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> original = SumGraph(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*original, bytes));
    auto read =
        ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), allocator);
    REQUIRE(read);
    REQUIRE(read.Value()->ValueOutputs().Size() == 1);
    CHECK(read.Value()->ValueOutputs()[0].name.View() == "Sum");
    CHECK(read.Value()->ValueOutputs()[0].slot == original->ValueOutputs()[0].slot);
    CHECK(FirstValue(read.Value(), allocator) == 3.5f);
}

// 감시 칸(f7a1b): program이 이 프로그램인 칸만 블록마다 값·trigger 수·블록 수를 받는다.
TEST(SoundGraph_ValueOutputWatchCells) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = WatchGraph(allocator);
    REQUIRE(program->ValueOutputs().Size() == 2);
    const uint32 sum = program->FindValueOutput("Sum");
    const uint32 beat = program->FindValueOutput("Beat");
    REQUIRE(sum != NoSoundSlot);
    REQUIRE(beat != NoSoundSlot);

    SoundGraphServices services;
    services.watches[sum].program = program.Get();
    services.watches[beat].program = program.Get();
    SoundNodeEnvironment environment;
    environment.services = &services;
    auto instance = SoundGraphInstance::TryCreate(program, environment, allocator);
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    instance.Value()->RenderBlock();
    CHECK(services.watches[sum].blocks == 2);
    float value = 0.0f;
    platform::MemoryCopy(&value, &services.watches[sum].bits, sizeof(value));
    CHECK(value == 3.5f);
    CHECK(services.watches[beat].blocks == 2);
    CHECK(services.watches[beat].triggers == 3);

    // 다른 프로그램을 가리키는 칸·꺼진 칸은 쓰지 않는다(교체 페이드 중 옛 인스턴스).
    const SharedPtr<const SoundGraphProgram> other = WatchGraph(allocator);
    SoundGraphServices stale;
    stale.watches[sum].program = other.Get();
    SoundNodeEnvironment staleEnvironment;
    staleEnvironment.services = &stale;
    auto staleInstance = SoundGraphInstance::TryCreate(program, staleEnvironment, allocator);
    REQUIRE(staleInstance);
    staleInstance.Value()->RenderBlock();
    CHECK(stale.watches[sum].blocks == 0);
    CHECK(stale.watches[beat].blocks == 0);
    CHECK(stale.watches[beat].triggers == 0);
}

} // namespace sound_graph_value_output_tests_file
