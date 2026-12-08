#include <Audio/AudioSignalPatchRing.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f7f Wave Writer 노드 시험이다(Docs/Design/AudioSystem 3.57.44절): 생성 때 공급자에서 노드
// 채널·mix rate의 쓰기 칸을 받고 소멸 때 놓음, 켜짐 가장자리 Open(prefix 사본·표지)·꺼짐 Close,
// 켜진 동안만 블록이 링에 들어감(출력과 같은 표본), 사건 링이 가득 차면 그 블록은 표본 없이 다음
// 블록에 다시 시도, Reset 뒤 켜져 있으면 새 Open·꺼져 있는데 열려 있으면 Close, 공급자 없음·못
// 받음은 아무것도 하지 않음, 할당 실패는 생성 실패다.
namespace sound_graph_wave_writer_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr uint32 RingFrames = 64 * Block;
constexpr StringView Prefix = "Take";

// 시험 공급자다. 칸 하나를 만들어 주고 부른 인자·놓은 수를 남긴다. failWith가 None이 아니면 그
// 오류로 거절한다.
class TestHost final : public SoundGraphWaveWriterHost {
public:
    explicit TestHost(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<SoundGraphWaveWriterLink*> Acquire(uint32 channels,
                                              uint32 sampleRate) noexcept override {
        using Acquired = Result<SoundGraphWaveWriterLink*>;
        ++acquires;
        lastChannels = channels;
        lastRate = sampleRate;
        if (failWith != ErrorCode::None) {
            return Acquired::Failure(failWith);
        }

        auto made = audio::AudioSignalPatchRing::TryCreate(allocator_, channels, RingFrames);
        auto link = UniquePtr<SoundGraphWaveWriterLink>::TryMake(allocator_);
        if (!made || !link) {
            return Acquired::Failure(ErrorCode::OutOfMemory);
        }

        ring = Move(made.Value());
        this->link = Move(link.Value());
        this->link->ring = ring.Get();
        return Acquired::Success(this->link.Get());
    }

    void Release(SoundGraphWaveWriterLink* released) noexcept override {
        this->released += released == link.Get() ? 1u : 0u;
    }

    UniquePtr<audio::AudioSignalPatchRing> ring;
    UniquePtr<SoundGraphWaveWriterLink> link;
    ErrorCode failWith = ErrorCode::None;
    uint32 acquires = 0;
    uint32 released = 0;
    uint32 lastChannels = 0;
    uint32 lastRate = 0;

private:
    Allocator& allocator_;
};

// 입력 Enabled(Bool, 기본 true) → Wave Writer(1ch, prefix Prefix), 오실레이터 → 출력·In 0이다.
SharedPtr<const SoundGraphProgram> WriterGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    auto oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{});
    SoundNodeSettings settings;
    settings.ints[0] = 1;
    auto writer = builder.AddNode("Sound.WaveWriter", settings);
    auto enabled = builder.AddInput("Enabled", SoundPinType::Bool, SoundValue::Bool(true));
    auto prefix = builder.AddString(Prefix);
    SoundValue text = SoundValue::Of(SoundPinType::String);
    text.intValue = prefix ? static_cast<int32>(prefix.Value()) : 0;
    const bool ok = oscillator && writer && enabled && prefix &&
                    builder.SetDefault(writer.Value(), 0, text).IsOk() &&
                    builder.ConnectInput(enabled.Value(), writer.Value(), 1).IsOk() &&
                    builder.Connect(oscillator.Value(), 0, writer.Value(), 2).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph wave writer test graph was not built");
    }

    return built.Value();
}

uint32 EnabledInput(const SoundGraphInstance& instance) noexcept {
    return instance.Program().FindInput("Enabled");
}

struct HostFixture {
    explicit HostFixture(Allocator& allocator) noexcept {
        auto made = SharedPtr<TestHost>::TryMake(allocator, allocator);
        if (!made) {
            platform::Fatal("Wave writer test host was not allocated");
        }

        host = made.Value();
        services.waveWriters = host;
        environment.services = &services;
    }

    SharedPtr<TestHost> host;
    SoundGraphServices services;
    SoundNodeEnvironment environment;
};

bool Pop(TestHost& host, SoundGraphWaveEvent& event) noexcept {
    return TryPopSoundGraphWaveEvent(*host.link, event);
}

} // namespace

// Open(prefix·표지 0) → 켜진 블록만 링에(출력과 같은 표본) → Close(표지 = 넣은 frame) → 다시
// 켜면 Open(표지 이어짐). 소멸 때 칸을 놓는다.
TEST(SoundGraph_WaveWriterEvents) {
    SystemAllocator allocator;
    HostFixture fixture(allocator);
    TestHost& host = *fixture.host;
    {
        auto instance =
            SoundGraphInstance::TryCreate(WriterGraph(allocator), fixture.environment, allocator);
        REQUIRE(instance);
        SoundGraphInstance& graph = *instance.Value();
        CHECK(host.acquires == 1);
        CHECK(host.lastChannels == 1);
        CHECK(host.lastRate == fixture.environment.mixRate);
        const uint32 enabled = EnabledInput(graph);
        REQUIRE(enabled != NoSoundSlot);

        graph.RenderBlock();
        SoundGraphWaveEvent event;
        REQUIRE(Pop(host, event));
        CHECK(event.kind == SoundGraphWaveEventKind::Open);
        CHECK(event.frameMark == 0);
        CHECK(StringView(event.prefix, event.prefixBytes) == Prefix);
        CHECK(!Pop(host, event));
        REQUIRE(host.ring->AvailableFrames() == Block);
        float written[Block] = {};
        float* targets[] = {written};
        REQUIRE(host.ring->Read(targets, 1, Block) == Block);
        const float* out = graph.Output(0);
        bool same = true;
        bool sounding = false;
        for (uint32 frame = 0; frame < Block; ++frame) {
            same = same && written[frame] == out[frame];
            sounding = sounding || written[frame] != 0.0f;
        }

        CHECK(same);
        CHECK(sounding);

        graph.RenderBlock();
        REQUIRE(graph.SetValue(enabled, SoundValue::Bool(false)));
        graph.RenderBlock();
        REQUIRE(Pop(host, event));
        CHECK(event.kind == SoundGraphWaveEventKind::Close);
        CHECK(event.frameMark == 2 * Block);
        graph.RenderBlock();
        CHECK(!Pop(host, event));
        CHECK(host.ring->AvailableFrames() == Block);

        REQUIRE(graph.SetValue(enabled, SoundValue::Bool(true)));
        graph.RenderBlock();
        REQUIRE(Pop(host, event));
        CHECK(event.kind == SoundGraphWaveEventKind::Open);
        CHECK(event.frameMark == 2 * Block);
        CHECK(host.ring->AvailableFrames() == 2 * Block);
        CHECK(host.released == 0);
    }

    CHECK(host.released == 1);
}

// 사건 링이 가득 차면 그 블록은 표본 없이 넘어가고, 자리가 나면 다음 블록에 그 사건을 넣는다.
TEST(SoundGraph_WaveWriterEventRetry) {
    SystemAllocator allocator;
    HostFixture fixture(allocator);
    TestHost& host = *fixture.host;
    auto instance =
        SoundGraphInstance::TryCreate(WriterGraph(allocator), fixture.environment, allocator);
    REQUIRE(instance);
    SoundGraphInstance& graph = *instance.Value();
    const uint32 enabled = EnabledInput(graph);
    // 켬·끔을 번갈아 사건 16개(Open 8·Close 8)를 채운다 — 켜진 블록마다 표본이 들어간다.
    for (uint32 block = 0; block < SoundGraphWaveEventCapacity; ++block) {
        REQUIRE(graph.SetValue(enabled, SoundValue::Bool(block % 2 == 0)));
        graph.RenderBlock();
    }

    CHECK(host.link->eventWrite == SoundGraphWaveEventCapacity);
    const uint64 frames = host.link->framesWritten;
    CHECK(frames == SoundGraphWaveEventCapacity / 2 * Block);
    REQUIRE(graph.SetValue(enabled, SoundValue::Bool(true)));
    graph.RenderBlock();
    CHECK(host.link->eventWrite == SoundGraphWaveEventCapacity);
    CHECK(host.link->framesWritten == frames);

    SoundGraphWaveEvent event;
    REQUIRE(Pop(host, event));
    graph.RenderBlock();
    CHECK(host.link->eventWrite == SoundGraphWaveEventCapacity + 1);
    CHECK(host.link->events[SoundGraphWaveEventCapacity % SoundGraphWaveEventCapacity].kind ==
          SoundGraphWaveEventKind::Open);
    CHECK(host.link->framesWritten == frames + Block);
}

// Reset: 켜져 있으면 다음 블록이 새 Open(앞 파일은 제어 쪽이 닫는다), 꺼진 채 열려 있으면 Close다.
TEST(SoundGraph_WaveWriterReset) {
    SystemAllocator allocator;
    HostFixture fixture(allocator);
    TestHost& host = *fixture.host;
    auto instance =
        SoundGraphInstance::TryCreate(WriterGraph(allocator), fixture.environment, allocator);
    REQUIRE(instance);
    SoundGraphInstance& graph = *instance.Value();
    graph.RenderBlock();
    SoundGraphWaveEvent event;
    REQUIRE(Pop(host, event));
    graph.Reset();
    graph.RenderBlock();
    REQUIRE(Pop(host, event));
    CHECK(event.kind == SoundGraphWaveEventKind::Open);
    CHECK(event.frameMark == Block);

    REQUIRE(graph.SetValue(EnabledInput(graph), SoundValue::Bool(false)));
    graph.Reset();
    graph.RenderBlock();
    REQUIRE(Pop(host, event));
    CHECK(event.kind == SoundGraphWaveEventKind::Close);
    CHECK(event.frameMark == 2 * Block);
    graph.RenderBlock();
    CHECK(!Pop(host, event));
}

// 공급자가 없거나 칸을 못 받으면 아무것도 하지 않는다(생성은 된다). 할당 실패는 생성 실패다.
TEST(SoundGraph_WaveWriterWithoutHost) {
    SystemAllocator allocator;
    {
        auto bare = SoundGraphInstance::TryCreate(WriterGraph(allocator), SoundNodeEnvironment{},
                                                  allocator);
        REQUIRE(bare);
        bare.Value()->RenderBlock();
    }

    HostFixture fixture(allocator);
    TestHost& host = *fixture.host;
    host.failWith = ErrorCode::ShuttingDown;
    {
        auto refused =
            SoundGraphInstance::TryCreate(WriterGraph(allocator), fixture.environment, allocator);
        REQUIRE(refused);
        CHECK(host.acquires == 1);
        refused.Value()->RenderBlock();
    }

    CHECK(host.released == 0);
    host.failWith = ErrorCode::OutOfMemory;
    CHECK(SoundGraphInstance::TryCreate(WriterGraph(allocator), fixture.environment, allocator)
              .Error() == ErrorCode::OutOfMemory);
}

} // namespace sound_graph_wave_writer_tests_file
