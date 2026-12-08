#include <Audio/AudioSignalPatchRing.h>
#include <AudioAssets/SoundPcm.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f7d 신호 버스 Read·Write 노드 시험이다(Docs/Design/AudioSystem 3.57.44절): 빌더 버스 칸(한도
// 초과 TooManySignalBuses)과 직렬화 왕복, 노드 자원이 생성 때 patcher에서 링을 받고 소멸 때 놓음,
// Read(링 → 출력, 모자라면 마지막 표본에서 0으로 선형 fade·underruns), Write(입력 → 링, 가득 차면
// dropped), patcher·칸이 없으면 Read 무음·Write 버림, 링을 못 받으면 무음(Warning), 할당 실패는
// 생성 실패다.
namespace sound_graph_signal_bus_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr uint32 RingFrames = 4 * Block;
constexpr float BusValue = 0.5f;
constexpr int32 NoSlot = -1;
constexpr uint32 MonoChannels = 1;

// 시험 patcher다. 방향마다 링 하나를 만들어 주고 부른 인자·놓은 수를 남긴다. failWith가 None이
// 아니면 그 오류로 거절한다.
class TestPatcher final : public SoundGraphSignalPatcher {
public:
    explicit TestPatcher(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<audio::AudioSignalPatchRing*> Acquire(uint32 busSlot,
                                                 audio::AudioSignalPatchDirection direction,
                                                 uint32 channels) noexcept override {
        using Acquired = Result<audio::AudioSignalPatchRing*>;
        ++acquires;
        lastSlot = busSlot;
        lastChannels = channels;
        if (failWith != ErrorCode::None) {
            return Acquired::Failure(failWith);
        }

        UniquePtr<audio::AudioSignalPatchRing>& ring =
            direction == audio::AudioSignalPatchDirection::Read ? read : write;
        auto made = audio::AudioSignalPatchRing::TryCreate(allocator_, channels, RingFrames);
        if (!made) {
            return Acquired::Failure(made.Error());
        }

        ring = Move(made.Value());
        return Acquired::Success(ring.Get());
    }

    void Release(audio::AudioSignalPatchRing* ring) noexcept override {
        released += ring == read.Get() || ring == write.Get() ? 1u : 0u;
    }

    UniquePtr<audio::AudioSignalPatchRing> read;
    UniquePtr<audio::AudioSignalPatchRing> write;
    ErrorCode failWith = ErrorCode::None;
    uint32 acquires = 0;
    uint32 released = 0;
    uint32 lastSlot = 0;
    uint32 lastChannels = 0;

private:
    Allocator& allocator_;
};

SoundNodeSettings BusSettings(int32 slot) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(MonoChannels);
    settings.ints[1] = slot;
    return settings;
}

// 버스 칸 둘, Read(slot) → mono 출력이다.
SharedPtr<const SoundGraphProgram> ReadGraph(Allocator& allocator, int32 slot) noexcept {
    SoundGraphBuilder builder(allocator);
    auto read = builder.AddNode("Sound.SignalBusRead", BusSettings(slot));
    const bool ok = builder.AddSignalBusSlot().IsOk() && builder.AddSignalBusSlot().IsOk() &&
                    read && builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, read.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph signal bus read graph was not built");
    }

    return built.Value();
}

// 버스 칸 둘, 오실레이터 → mono 출력과 Write(slot 1)다.
SharedPtr<const SoundGraphProgram> WriteGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    auto oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{});
    auto write = builder.AddNode("Sound.SignalBusWrite", BusSettings(1));
    const bool ok = builder.AddSignalBusSlot().IsOk() && builder.AddSignalBusSlot().IsOk() &&
                    oscillator && write &&
                    builder.Connect(oscillator.Value(), 0, write.Value(), 0).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph signal bus write graph was not built");
    }

    return built.Value();
}

void WriteValue(audio::AudioSignalPatchRing& ring, float value, uint32 frames) noexcept {
    float samples[Block];
    for (float& sample : samples) {
        sample = value;
    }

    const float* sources[] = {samples};
    for (uint32 written = 0; written < frames; written += Block) {
        const uint32 count = frames - written < Block ? frames - written : Block;
        if (!ring.Write(sources, 1, count)) {
            platform::Fatal("Sound graph signal bus test ring was full");
        }
    }
}

} // namespace

// 칸은 번호 순서로 늘고 한도를 넘으면 TooManySignalBuses다. 직렬화 왕복이 칸 수를 지킨다.
TEST(SoundGraph_SignalBusSlots) {
    SystemAllocator allocator;
    {
        SoundGraphBuilder builder(allocator);
        for (uint32 index = 0; index < MaxSoundGraphSignalBuses; ++index) {
            auto added = builder.AddSignalBusSlot();
            REQUIRE(added);
            CHECK(added.Value() == index);
        }

        CHECK(!builder.AddSignalBusSlot());
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TooManySignalBuses);
    }

    const SharedPtr<const SoundGraphProgram> original = ReadGraph(allocator, 0);
    CHECK(original->SignalBusSlots() == 2);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*original, bytes));
    auto read =
        ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), allocator);
    REQUIRE(read);
    CHECK(read.Value()->SignalBusSlots() == 2);
}

// Read: 생성 때 칸·채널로 링을 받고, 링 값을 내며, 모자란 블록은 마지막 표본에서 0으로 선형 fade
// 하고 underruns를 센다. 소멸 때 그 링을 놓는다.
TEST(SoundGraph_SignalBusRead) {
    SystemAllocator allocator;
    auto patcher = SharedPtr<TestPatcher>::TryMake(allocator, allocator);
    REQUIRE(patcher);
    TestPatcher& test = *patcher.Value();
    SoundGraphServices services;
    services.patcher = patcher.Value();
    SoundNodeEnvironment environment;
    environment.services = &services;
    {
        auto instance =
            SoundGraphInstance::TryCreate(ReadGraph(allocator, 1), environment, allocator);
        REQUIRE(instance);
        CHECK(test.acquires == 1);
        CHECK(test.lastSlot == 1);
        CHECK(test.lastChannels == MonoChannels);
        REQUIRE(test.read);
        WriteValue(*test.read, BusValue, Block + Block / 2);

        instance.Value()->RenderBlock();
        const float* out = instance.Value()->Output(0);
        CHECK(out[0] == BusValue);
        CHECK(out[Block - 1] == BusValue);
        CHECK(test.read->Underruns() == 0);

        instance.Value()->RenderBlock();
        out = instance.Value()->Output(0);
        CHECK(out[Block / 2 - 1] == BusValue);
        const float firstFade = BusValue * (1.0f - 1.0f / static_cast<float>(Block / 2));
        CHECK(out[Block / 2] == firstFade);
        CHECK(out[Block - 1] == 0.0f);
        CHECK(test.read->Underruns() == 1);

        // 빈 링: 마지막 표본(0)에서 fade 하니 무음이다.
        instance.Value()->RenderBlock();
        CHECK(instance.Value()->Output(0)[0] == 0.0f);
        CHECK(test.read->Underruns() == 2);
        CHECK(test.released == 0);
    }

    CHECK(test.released == 1);
}

// Write: 블록 입력을 링에 넣고(출력과 같은 표본), 자리가 없으면 버리고 dropped를 센다.
TEST(SoundGraph_SignalBusWrite) {
    SystemAllocator allocator;
    auto patcher = SharedPtr<TestPatcher>::TryMake(allocator, allocator);
    REQUIRE(patcher);
    TestPatcher& test = *patcher.Value();
    SoundGraphServices services;
    services.patcher = patcher.Value();
    SoundNodeEnvironment environment;
    environment.services = &services;
    {
        auto instance =
            SoundGraphInstance::TryCreate(WriteGraph(allocator), environment, allocator);
        REQUIRE(instance);
        REQUIRE(test.write);
        instance.Value()->RenderBlock();
        REQUIRE(test.write->AvailableFrames() == Block);
        float written[Block] = {};
        float* targets[] = {written};
        REQUIRE(test.write->Read(targets, 1, Block) == Block);
        const float* out = instance.Value()->Output(0);
        bool same = true;
        bool sounding = false;
        for (uint32 frame = 0; frame < Block; ++frame) {
            same = same && written[frame] == out[frame];
            sounding = sounding || written[frame] != 0.0f;
        }

        CHECK(same);
        CHECK(sounding);
        for (uint32 block = 0; block < RingFrames / Block + 1; ++block) {
            instance.Value()->RenderBlock();
        }

        CHECK(test.write->AvailableFrames() == RingFrames);
        CHECK(test.write->Dropped() == 1);
    }

    CHECK(test.released == 1);
}

// patcher가 없거나 칸이 −1이면 링을 받지 않는다 — Read 무음, Write 버림. 링을 못 받으면(버스 칸
// 없음) 무음으로 만들어지고, 할당 실패는 생성 실패다.
TEST(SoundGraph_SignalBusWithoutPatch) {
    SystemAllocator allocator;
    {
        auto instance = SoundGraphInstance::TryCreate(ReadGraph(allocator, 0),
                                                      SoundNodeEnvironment{}, allocator);
        REQUIRE(instance);
        instance.Value()->RenderBlock();
        CHECK(instance.Value()->Output(0)[0] == 0.0f);
        auto writer =
            SoundGraphInstance::TryCreate(WriteGraph(allocator), SoundNodeEnvironment{}, allocator);
        REQUIRE(writer);
        writer.Value()->RenderBlock();
    }

    auto patcher = SharedPtr<TestPatcher>::TryMake(allocator, allocator);
    REQUIRE(patcher);
    TestPatcher& test = *patcher.Value();
    SoundGraphServices services;
    services.patcher = patcher.Value();
    SoundNodeEnvironment environment;
    environment.services = &services;
    {
        auto instance =
            SoundGraphInstance::TryCreate(ReadGraph(allocator, NoSlot), environment, allocator);
        REQUIRE(instance);
        CHECK(test.acquires == 0);
    }

    test.failWith = ErrorCode::CapacityExceeded;
    {
        auto instance =
            SoundGraphInstance::TryCreate(ReadGraph(allocator, 0), environment, allocator);
        REQUIRE(instance);
        CHECK(test.acquires == 1);
        instance.Value()->RenderBlock();
        CHECK(instance.Value()->Output(0)[0] == 0.0f);
    }

    CHECK(test.released == 0);
    test.failWith = ErrorCode::OutOfMemory;
    CHECK(SoundGraphInstance::TryCreate(ReadGraph(allocator, 0), environment, allocator).Error() ==
          ErrorCode::OutOfMemory);
}

} // namespace sound_graph_signal_bus_tests_file
