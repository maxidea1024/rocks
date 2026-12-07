#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f7a2 Debug Log 시험이다(Docs/Design/AudioSystem 3.57.44절): trigger가 있는 블록마다 기록
// 하나를 서비스 로그 링에 넣고(노드 번호·형식·값), 서비스가 없으면 아무것도 하지 않으며, 링이
// 가득 차면 버리고 센다.
namespace sound_graph_debug_log_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr float LoggedValue = 1.5f;

// 오실레이터 → mono 출력, OnPlay → Debug Log(Float, Value To Log 1.5)다.
SharedPtr<const SoundGraphProgram> DebugLogGraph(Allocator& allocator, uint32& logNode) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(SoundPinType::Float);
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    logNode = builder.AddNode("Sound.DebugLog", settings).Value();
    const bool ok = builder.SetDefault(logNode, 2, SoundValue::Float(LoggedValue)).IsOk() &&
                    builder.ConnectInput(SoundGraphOnPlayInput, logNode, 0).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator, 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph debug log test graph was not built");
    }

    return built.Value();
}

} // namespace

// OnPlay 블록에 기록 하나(노드 번호·Float 값), 다음 블록은 없다. 서비스가 없으면 그냥 지나간다.
TEST(SoundGraph_DebugLogRecords) {
    SystemAllocator allocator;
    uint32 logNode = 0;
    const SharedPtr<const SoundGraphProgram> program = DebugLogGraph(allocator, logNode);
    SoundGraphServices services;
    SoundNodeEnvironment environment;
    environment.services = &services;
    auto instance = SoundGraphInstance::TryCreate(program, environment, allocator);
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    instance.Value()->RenderBlock();
    SoundGraphLogRecord record;
    REQUIRE(TryPopSoundGraphLog(services, record));
    CHECK(record.node == logNode);
    CHECK(record.type == SoundPinType::Float);
    CHECK(record.label == nullptr);
    float value = 0.0f;
    platform::MemoryCopy(&value, &record.bits, sizeof(value));
    CHECK(value == LoggedValue);
    CHECK(!TryPopSoundGraphLog(services, record));
    CHECK(services.logDropped == 0);

    auto silent = SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator);
    REQUIRE(silent);
    silent.Value()->RenderBlock();
}

// 링은 SoundGraphLogCapacity칸이다: 넘치면 버리고 logDropped를 세며, 꺼내면 다시 넣을 수 있다.
TEST(SoundGraph_DebugLogRingOverflow) {
    SoundGraphServices services;
    SoundGraphLogRecord record;
    for (uint32 index = 0; index < SoundGraphLogCapacity; ++index) {
        record.node = index;
        CHECK(TryPushSoundGraphLog(services, record));
    }

    CHECK(!TryPushSoundGraphLog(services, record));
    CHECK(services.logDropped == 1);
    SoundGraphLogRecord out;
    REQUIRE(TryPopSoundGraphLog(services, out));
    CHECK(out.node == 0);
    CHECK(TryPushSoundGraphLog(services, record));
    uint32 count = 0;
    while (TryPopSoundGraphLog(services, out)) {
        ++count;
    }

    CHECK(count == SoundGraphLogCapacity);
}

} // namespace sound_graph_debug_log_tests_file
