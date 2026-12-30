#include <Audio/AudioChunkRelay.h>
#include <Audio/AudioDecoder.h>
#include <Audio/AudioStreamService.h>
#include <AudioAssets/SoundStreamData.h>
#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <SoundGraph/SoundGraphClipStreams.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <TestSupport/Test.h>

// AU10h1b sidecar clip 재생 시험이다(Docs/Design/AudioSystem 3.60.4a절): 청크 0만 상주하는 clip을
// 쓰는 Clip Player가 청크를 기다리는 동안 무음이고 위치를 멈췄다가 한 frame도 빠뜨리지 않고 이어
// 내는지, Maintain Audio Sync(3.65.2절)가 늦은 만큼 건너뛰어 제자리를 지키는지, loop 이음매·재생 중
// loop 변경·중간 시작·청크 실패·Stop 뒤 청크 놓기, 호스트가 없을 때의 오류를 본다. 청크는 시험이
// 문을 열어 내보낸다(시간 대기 없음).
namespace sound_graph_sidecar_clip_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 SidecarFrames = 20000;
constexpr uint32 SidecarChunkBytes = 4096;
constexpr uint32 SidecarChunkFrames = SidecarChunkBytes / sizeof(int16);
constexpr uint32 SidecarMaxChunks = 16;
// 표본 값이 되풀이하는 길이다. 0인 표본이 없어 무음과 구분한다.
constexpr uint32 SignalPeriod = 1000;
constexpr float SignalStep = 0.9e-3f;
constexpr float SidecarTolerance = 1.0f / 16384.0f;
constexpr uint32 MaxSidecarBlocks = 200;

float SidecarSignal(uint32 frame) noexcept {
    return static_cast<float>(frame % SignalPeriod + 1) * SignalStep;
}

// payload 크기만 아는 읽기 경계다(청크는 호스트의 소스가 준다).
class SizedPayload final : public SoundStreamedPayload {
public:
    explicit SizedPayload(uint64 bytes) noexcept : bytes_(bytes) {
    }

    uint64 Bytes() const noexcept override {
        return bytes_;
    }

    Result<SoundPayloadRead> Read(uint64, Span<uint8>, SoundReadPriority, SoundReadCallback,
                                  void*) noexcept override {
        return Result<SoundPayloadRead>::Failure(ErrorCode::Unsupported);
    }

private:
    uint64 bytes_ = 0;
};

// 청크 문과 쥔 수다.
struct ChunkGate {
    bool closed = false;
    uint32 failing = SidecarMaxChunks;
    // 문이 열려도 끝내 오지 않는 청크다.
    uint32 stuck = SidecarMaxChunks;
    int32 pins = 0;
    uint32 acquires = 0;
    // 청크마다 청한 적이 있는지다.
    bool asked[SidecarMaxChunks] = {};
};

class GatedSidecarSource final : public audio::AudioChunkSource {
public:
    GatedSidecarSource(const audio::AudioPlatformDataView& view, ChunkGate& gate) noexcept
        : resident_(view), gate_(gate) {
    }

    audio::AudioChunkAcquire TryAcquire(uint32 index,
                                        audio::AudioChunkUrgency urgency) noexcept override {
        audio::AudioChunkAcquire got;
        if (index == gate_.failing) {
            got.error = ErrorCode::CorruptData;
            return got;
        }

        ++gate_.acquires;
        gate_.asked[index] = true;
        if (!held_[index]) {
            held_[index] = true;
            ++gate_.pins;
        }

        if (gate_.closed || index == gate_.stuck) {
            got.status = audio::AudioChunkStatus::Pending;
            return got;
        }

        return resident_.TryAcquire(index, urgency);
    }

    void Release(uint32 index) noexcept override {
        if (held_[index]) {
            held_[index] = false;
            --gate_.pins;
        }
    }

    void Prefetch(uint32) noexcept override {
    }

    void CancelPrefetch(uint32) noexcept override {
    }

private:
    audio::ResidentAudioChunkSource resident_;
    ChunkGate& gate_;
    bool held_[SidecarMaxChunks] = {};
};

// 그래프 인스턴스가 쓰는 스트리밍 호스트와 sidecar clip 한 벌이다.
class SidecarScene final : public SoundGraphClipStreamingHost {
public:
    SidecarScene() noexcept : platform_(allocator) {
        audio::AudioStreamServiceConfig config;
        config.maxStreams = 1;
        config.wideStreams = 0;
        config.mode = audio::AudioStreamServiceMode::Inline;
        auto service = audio::AudioStreamService::TryCreate(allocator, config);
        ready_ = service && Author();
        if (service) {
            service_ = Move(service.Value());
        }
    }

    Result<UniquePtr<audio::AudioChunkSource>>
    OpenClipChunks(Allocator& sourceAllocator,
                   const SharedPtr<const SoundStreamData>&) noexcept override {
        using Opened = Result<UniquePtr<audio::AudioChunkSource>>;
        auto made = UniquePtr<GatedSidecarSource>::TryMake(sourceAllocator, view_, gate);
        return made ? Opened::Success(UniquePtr<audio::AudioChunkSource>(Move(made.Value())))
                    : Opened::Failure(made.Error());
    }

    audio::AudioStreamService* ClipStreamService() noexcept override {
        return service_.Get();
    }

    SoundGraphClipStreamCounters& ClipStreamCounters() noexcept override {
        return counters;
    }

    // OnPlay → Clip Player(시작 시각 startSeconds, loop 구간 loopStart·loopSeconds) → mono
    // 출력이다. 입력 "Loop"·"Stop"·"Play"를 둔다. sync·pitch·cueFrame·finishedPin·playsOnInput은
    // 부르기 전에 정한다.
    bool Start(bool loop, double startSeconds = 0.0, double loopStart = 0.0,
               double loopSeconds = -1.0) noexcept {
        SoundGraphBuilder builder(allocator);
        SoundNodeSettings mono;
        mono.ints[0] = 1;
        mono.ints[1] = sync ? 1 : 0;
        auto player = builder.AddNode("Sound.ClipPlayer", mono);
        auto slot = builder.AddClipSlot();
        auto loopInput = builder.AddInput("Loop", SoundPinType::Bool, SoundValue::Bool(loop));
        auto stopInput =
            builder.AddInput("Stop", SoundPinType::Trigger, SoundValue::Of(SoundPinType::Trigger));
        auto playInput =
            builder.AddInput("Play", SoundPinType::Trigger, SoundValue::Of(SoundPinType::Trigger));
        if (!ready_ || !player || !slot || !loopInput || !stopInput || !playInput) {
            return false;
        }

        SoundValue clip = SoundValue::Of(SoundPinType::Clip);
        clip.intValue = static_cast<int32>(slot.Value());
        const uint32 node = player.Value();
        const uint32 playFrom = playsOnInput ? playInput.Value() : SoundGraphOnPlayInput;
        const bool ok = builder.ConnectInput(playFrom, node, 0).IsOk() &&
                        builder.ConnectInput(stopInput.Value(), node, 1).IsOk() &&
                        builder.SetDefault(node, 2, clip).IsOk() &&
                        builder.SetDefault(node, 3, SoundValue::Time(startSeconds)).IsOk() &&
                        builder.SetDefault(node, 4, SoundValue::Float(pitch)).IsOk() &&
                        builder.ConnectInput(loopInput.Value(), node, 5).IsOk() &&
                        builder.SetDefault(node, 6, SoundValue::Time(loopStart)).IsOk() &&
                        builder.SetDefault(node, 7, SoundValue::Time(loopSeconds)).IsOk() &&
                        builder.SetNodeKey(node, Guid{1, 1}).IsOk() &&
                        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                        builder.ConnectOutput(0, node, 10).IsOk() &&
                        builder.ConnectFinished(node, finishedPin).IsOk();
        SoundGraphBuildError error;
        auto built = builder.Build(allocator, error);
        Array<uint8> bytes(allocator);
        if (!ok || !built || !WriteSoundGraphProgram(*built.Value(), bytes)) {
            return false;
        }

        SharedPtr<const SoundGraphClipInfo> info;
        if (cueFrame != 0) {
            auto cues = SharedPtr<SoundGraphClipInfo>::TryMake(allocator, allocator);
            SoundGraphClipCue cue;
            cue.frame = cueFrame;
            if (!cues || !cues.Value()->cues.TryPushBack(cue)) {
                return false;
            }

            info = SharedPtr<const SoundGraphClipInfo>(Move(cues.Value()));
        }

        const SoundGraphClip table[] = {
            SoundGraphClip{SharedPtr<const SoundPcm>(), Move(info), stream_}};
        auto read =
            ReadSoundGraphProgram(bytes.View(), Span<const SoundGraphClip>(table), allocator);
        if (!read) {
            return false;
        }

        program_ = read.Value();
        return MakeInstance(instance);
    }

    // Start가 만든 프로그램의 새 인스턴스다.
    bool MakeInstance(UniquePtr<SoundGraphInstance>& out) noexcept {
        auto made = SoundGraphInstance::TryCreate(program_, SoundNodeEnvironment{}, allocator);
        if (!made) {
            return false;
        }

        out = Move(made.Value());
        return true;
    }

    // 재생 중인 인스턴스를 같은 프로그램의 새 인스턴스로 바꾼다(실시간 편집 — 3.60b절).
    bool Replace() noexcept {
        UniquePtr<SoundGraphInstance> next;
        if (!MakeInstance(next)) {
            return false;
        }

        UniquePtr<SoundGraphInstance> old = Move(instance);
        instance = Move(next);
        if (!PrepareClip(this) || !instance->PrepareCarry(*old)) {
            return false;
        }

        // 넘겨받은 디코더는 옛 인스턴스의 테이블에 있다. 놓기 전에 옮긴다.
        instance->CarryFrom(*old);
        instance->AdoptPrevious(*old);
        return true;
    }

    Result<void> PrepareClip(SoundGraphClipStreamingHost* host) noexcept {
        audio::AudioDecoderTable decoders;
        if (auto builtIn = audio::RegisterBuiltInAudioDecoders(decoders); !builtIn) {
            return builtIn;
        }

        return instance->PrepareClipStream(instance->Program().Clips()[0], decoders, host);
    }

    // 블록 하나를 내고 소리가 난 표본이 position부터 이어지는지 본다. 무음 표본 수를 더한다.
    // sync면 무음인 동안에도 position이 간다. 그 뒤 서비스를 한 번 돌린다.
    void Block() noexcept {
        instance->RenderBlock();
        const uint32 end = instance->FinishedFrame() != NoSoundSlot ? instance->FinishedFrame()
                                                                    : SoundGraphBlockFrames;
        for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
            const float sample = instance->Output(0)[frame];
            if (sample == 0.0f) {
                silent += frame < end ? 1u : 0u;
                Advance(sync && frame < end);
                continue;
            }

            wrong += math::Abs(sample - SidecarSignal(position)) <= SidecarTolerance ? 0u : 1u;
            ++heard;
            Advance(true);
        }

        finished = finished || instance->FinishedFrame() != NoSoundSlot;
        service_->PumpAll();
    }

    void Blocks(uint32 count) noexcept {
        for (uint32 block = 0; block < count && !finished; ++block) {
            Block();
        }
    }

    // service_·instance는 allocator보다 먼저 사라진다(선언 순서).
    SystemAllocator allocator;
    ChunkGate gate;
    SoundGraphClipStreamCounters counters;
    // 다음에 들려야 할 clip frame과 loop 구간(끝 0이면 loop 아님)이다.
    uint32 position = 0;
    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    uint32 heard = 0;
    uint32 silent = 0;
    uint32 wrong = 0;
    bool finished = false;
    // Start가 쓰는 그래프 설정이다. finishedPin은 그래프의 On Finished에 이을 노드 출력이다.
    bool sync = false;
    float pitch = 0.0f;
    uint32 cueFrame = 0;
    uint32 finishedPin = 1;
    // OnPlay 대신 입력 "Play"가 재생을 시작한다.
    bool playsOnInput = false;

private:
    void Advance(bool moves) noexcept {
        position += moves ? 1u : 0u;
        position = loopEnd != 0 && position == loopEnd ? loopBegin : position;
    }

    bool Author() noexcept {
        Array<float> samples(allocator);
        if (!samples.TryResize(SidecarFrames)) {
            return false;
        }

        for (uint32 frame = 0; frame < SidecarFrames; ++frame) {
            samples[frame] = SidecarSignal(frame);
        }

        audio::PlanarConstView pcm;
        pcm.channelCount = 1;
        pcm.frameCount = SidecarFrames;
        pcm.channels[0] = samples.Data();
        audio::AudioPlatformDataOptions options;
        options.targetChunkBytes = SidecarChunkBytes;
        audio::Pcm16AudioEncoder encoder;
        audio::EncodedAudio encoded(allocator);
        if (!encoder.Encode(pcm, audio::DefaultMixSampleRate, audio::DefaultAudioChannelMask(1), {},
                            encoded) ||
            !audio::WriteAudioPlatformData(encoded, options, platform_)) {
            return false;
        }

        auto view = audio::AudioPlatformDataView::Parse(platform_.View());
        if (!view || view.Value().Header().chunkCount > SidecarMaxChunks) {
            return false;
        }

        view_ = view.Value();
        const usize meta = view_.MetaBytes();
        const audio::AudioChunkEntry first = view_.Chunk(0);
        auto payload = SharedPtr<SizedPayload>::TryMake(allocator, uint64{platform_.Size() - meta});
        if (!payload) {
            return false;
        }

        auto stream = SoundStreamData::TryCreateStreamed(
            allocator,
            platform_.View().Slice(0, meta + static_cast<usize>(first.payloadOffset) +
                                          first.payloadBytes),
            SharedPtr<SoundStreamedPayload>(Move(payload.Value())));
        if (!stream) {
            return false;
        }

        stream_ = SharedPtr<const SoundStreamData>(Move(stream.Value()));
        return true;
    }

    bool ready_ = false;
    Array<uint8> platform_;
    audio::AudioPlatformDataView view_;
    SharedPtr<const SoundStreamData> stream_;
    UniquePtr<audio::AudioStreamService> service_;
    SharedPtr<const SoundGraphProgram> program_;

public:
    // 서비스보다 먼저 부서진다(전달기를 서비스에서 뺀다).
    UniquePtr<SoundGraphInstance> instance;
};

} // namespace

// 청크 0은 바로 나고, 다음 청크를 기다리는 동안은 무음이며 끝나지 않는다. 문을 열면 멈춘 frame부터
// 이어져 clip 전체가 한 frame도 빠지지 않는다.
TEST(SoundGraph_SidecarClipWaitsForChunks) {
    SidecarScene scene;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(20);
    CHECK(!scene.finished && scene.wrong == 0);
    CHECK(scene.heard > 0 && scene.heard <= SidecarChunkFrames);
    CHECK(scene.silent == 20 * SoundGraphBlockFrames - scene.heard);
    CHECK(scene.counters.starvedFrames == scene.silent);

    scene.gate.closed = false;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard == SidecarFrames);
    CHECK(scene.counters.starvedFrames == scene.silent && scene.counters.failures == 0);
    // 끝난 뒤 서비스가 한 번 돌면 청크를 하나도 쥐지 않는다.
    CHECK(scene.gate.pins == 0);
}

// 청크가 제때 오면 처음부터 끝까지 끊기지 않는다(링이 다음 청크를 앞서 청한다).
TEST(SoundGraph_SidecarClipPlaysWithoutGap) {
    SidecarScene scene;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard == SidecarFrames && scene.silent == 0);
    CHECK(scene.counters.starvedFrames == 0 && scene.counters.failures == 0);
}

// 청크 경계와 어긋난 loop 구간도 끊기지 않고 감긴다. 재생 중 loop를 끄면 지금 위치에서 clip 끝까지
// 간다(다시 받을 청크를 기다리는 무음은 있을 수 있다).
TEST(SoundGraph_SidecarClipLoops) {
    constexpr uint32 Begin = 3000;
    constexpr uint32 Length = 5000;
    SidecarScene scene;
    const double rate = static_cast<double>(audio::DefaultMixSampleRate);
    REQUIRE(scene.Start(true, 0.0, Begin / rate, Length / rate));
    REQUIRE(scene.PrepareClip(&scene));
    scene.loopBegin = Begin;
    scene.loopEnd = Begin + Length;
    scene.Blocks(100);
    CHECK(!scene.finished && scene.wrong == 0 && scene.silent == 0);

    const uint32 loopInput = scene.instance->Program().FindInput("Loop");
    REQUIRE(scene.instance->SetValue(loopInput, SoundValue::Bool(false)));
    const uint32 before = scene.heard;
    const uint32 from = scene.position;
    scene.loopEnd = 0;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard - before == SidecarFrames - from);
    CHECK(scene.gate.pins == 0);
}

// 중간에서 시작하면 그 청크가 올 때까지 무음이고, 온 뒤에는 시작 위치부터 난다.
TEST(SoundGraph_SidecarClipStartsInMiddle) {
    constexpr uint32 From = 10000;
    SidecarScene scene;
    REQUIRE(scene.Start(false, From / static_cast<double>(audio::DefaultMixSampleRate)));
    REQUIRE(scene.PrepareClip(&scene));
    scene.position = From;
    scene.Block();
    CHECK(scene.heard == 0 && !scene.finished);
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard == SidecarFrames - From);
}

// 청크를 읽지 못하면 그 앞까지 모두 내고 On Finished로 끝난다. 실패로 세고 청크를 쥐지 않는다.
TEST(SoundGraph_SidecarClipFailure) {
    constexpr uint32 Failing = 6;
    SidecarScene scene;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.failing = Failing;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard > (Failing - 1) * SidecarChunkFrames);
    CHECK(scene.heard <= Failing * SidecarChunkFrames);
    CHECK(scene.counters.failures == 1);
    CHECK(scene.gate.pins == 0);
}

// 기다리는 중에 Stop하면 끝나고 청크를 놓는다. 인스턴스를 부수면 서비스에 전달기가 남지 않는다.
TEST(SoundGraph_SidecarClipStopReleasesChunks) {
    SidecarScene scene;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(20);
    CHECK(!scene.finished && scene.gate.pins > 0);
    REQUIRE(scene.instance->Trigger(scene.instance->Program().FindInput("Stop")));
    scene.Block();
    CHECK(scene.finished);
    CHECK(scene.gate.pins == 0);
    CHECK(scene.ClipStreamService()->RelayCount() == 1);
    scene.instance.Reset();
    CHECK(scene.ClipStreamService()->RelayCount() == 0);
}

// 재생 중에 인스턴스를 처음으로 되돌리면 쓰던 청크를 놓고, 처음부터 다시 온전히 난다.
TEST(SoundGraph_SidecarClipResetReleasesChunks) {
    SidecarScene scene;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.Blocks(20);
    CHECK(!scene.finished && scene.gate.pins > 0);
    scene.instance->Reset();
    scene.ClipStreamService()->PumpAll();
    CHECK(scene.gate.pins == 0);

    scene.position = 0;
    scene.heard = 0;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0 && scene.silent == 0);
    CHECK(scene.heard == SidecarFrames);
    CHECK(scene.gate.pins == 0);
}

// 호스트가 없으면 준비가 Unsupported이고 재생은 시작하지 못한다.
TEST(SoundGraph_SidecarClipNeedsHost) {
    SidecarScene scene;
    REQUIRE(scene.Start(false));
    CHECK(scene.PrepareClip(nullptr).Error() == ErrorCode::Unsupported);
    scene.Block();
    CHECK(scene.finished && scene.heard == 0);
}

// Maintain Audio Sync면 기다리는 동안에도 위치가 간다. 링(8192 frame)보다 오래 기다려도 온 뒤의
// 소리는 처음부터 끊기지 않은 재생과 같은 자리이고, 끝나는 시각도 같다.
TEST(SoundGraph_SidecarClipSyncSkipsLateFrames) {
    constexpr uint32 LateBlocks = 12000 / SoundGraphBlockFrames;
    SidecarScene scene;
    scene.sync = true;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(LateBlocks);
    CHECK(!scene.finished && scene.wrong == 0);
    const uint32 before = scene.heard;
    CHECK(before > 0 && before <= SidecarChunkFrames);
    CHECK(scene.position == LateBlocks * SoundGraphBlockFrames);

    scene.gate.closed = false;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard > before);
    CHECK(scene.heard + scene.silent == SidecarFrames);
    CHECK(scene.counters.starvedFrames == scene.silent && scene.counters.failures == 0);
    CHECK(scene.gate.pins == 0);
}

// 끝까지 오지 않아도 clip 길이에서 끝난다. 실패가 아니다.
TEST(SoundGraph_SidecarClipSyncEndsOnTime) {
    SidecarScene scene;
    scene.sync = true;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard + scene.silent == SidecarFrames);
    CHECK(scene.counters.failures == 0);
    CHECK(scene.gate.pins == 0);
}

// 기다리는 사이 loop를 여러 번 감아도 온 뒤의 자리가 맞다.
TEST(SoundGraph_SidecarClipSyncLoops) {
    constexpr uint32 Begin = 3000;
    constexpr uint32 Length = 5000;
    constexpr uint32 LateBlocks = (Begin + Length * 3) / SoundGraphBlockFrames;
    SidecarScene scene;
    scene.sync = true;
    const double rate = static_cast<double>(audio::DefaultMixSampleRate);
    REQUIRE(scene.Start(true, 0.0, Begin / rate, Length / rate));
    REQUIRE(scene.PrepareClip(&scene));
    scene.loopBegin = Begin;
    scene.loopEnd = Begin + Length;
    scene.gate.closed = true;
    scene.Blocks(LateBlocks);
    const uint32 before = scene.heard;
    scene.gate.closed = false;
    scene.Blocks(100);
    CHECK(!scene.finished && scene.wrong == 0);
    CHECK(scene.heard > before + Length);
}

// 오래 늦으면 지나간 청크를 기다리지 않고 지금 자리의 청크를 청한다. 문이 열리면 바로 이어진다.
TEST(SoundGraph_SidecarClipSyncSkipsPassedChunks) {
    constexpr uint32 LateBlocks = 19000 / SoundGraphBlockFrames;
    constexpr uint32 LateChunk = LateBlocks * SoundGraphBlockFrames / SidecarChunkFrames;
    SidecarScene scene;
    scene.sync = true;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(LateBlocks);
    const uint32 before = scene.heard;
    scene.gate.closed = false;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard > before);
    CHECK(scene.heard + scene.silent == SidecarFrames);
    CHECK(scene.gate.asked[LateChunk]);
    // 다음 블록과 전달에 한 블록씩이다. 지나간 청크를 푸느라 늦지 않는다.
    CHECK(scene.silent <= (LateBlocks + 2) * SoundGraphBlockFrames - before);
    CHECK(scene.gate.pins == 0);
}

// 청크 하나가 끝내 오지 않아도 그 자리만 무음이고 다음 청크부터 제자리에서 이어진다.
TEST(SoundGraph_SidecarClipSyncPassesStuckChunk) {
    constexpr uint32 Stuck = 3;
    SidecarScene scene;
    scene.sync = true;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.stuck = Stuck;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard + scene.silent == SidecarFrames);
    CHECK(scene.silent >= SidecarChunkFrames);
    CHECK(scene.silent <= SidecarChunkFrames + 3 * SoundGraphBlockFrames);
    CHECK(scene.counters.failures == 0);
    CHECK(scene.gate.pins == 0);
}

// 기다리는 중에 다시 Play하면 앞 재생이 버리려던 수가 남지 않는다.
TEST(SoundGraph_SidecarClipSyncReplays) {
    constexpr uint32 WaitBlocks = 20;
    SidecarScene scene;
    scene.sync = true;
    scene.playsOnInput = true;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    const uint32 play = scene.instance->Program().FindInput("Play");
    REQUIRE(scene.instance->Trigger(play));
    scene.gate.closed = true;
    scene.Blocks(WaitBlocks);
    CHECK(!scene.finished && scene.heard > 0 && scene.silent > 0);

    REQUIRE(scene.instance->Trigger(play));
    scene.gate.closed = false;
    scene.position = 0;
    scene.heard = 0;
    scene.silent = 0;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    // 청크 1은 이미 청해 두었으므로 처음부터 끊기지 않는다.
    CHECK(scene.heard == SidecarFrames && scene.silent == 0);
}

// 기다리는 중에 loop 설정이 바뀌면 지금 자리에서 다시 디코드하므로 버릴 수가 남지 않는다.
TEST(SoundGraph_SidecarClipSyncLoopChanges) {
    SidecarScene scene;
    scene.sync = true;
    REQUIRE(scene.Start(true));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(20);
    REQUIRE(scene.instance
                ->SetValue(scene.instance->Program().FindInput("Loop"), SoundValue::Bool(false))
                .IsOk());
    scene.Blocks(5);
    const uint32 before = scene.heard;
    scene.gate.closed = false;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard > before);
    CHECK(scene.heard + scene.silent == SidecarFrames);
}

// 지금 자리의 청크가 실패하면 sync여도 거기서 끝난다.
TEST(SoundGraph_SidecarClipSyncFails) {
    SidecarScene scene;
    scene.sync = true;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(20);
    CHECK(!scene.finished);
    scene.gate.failing = scene.position / SidecarChunkFrames;
    scene.Blocks(5);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.counters.failures == 1);
    CHECK(scene.gate.pins == 0);
}

// 기다리는 중에 그래프를 바꿔도 버릴 수를 이어받아 자리가 맞다.
TEST(SoundGraph_SidecarClipSyncCarries) {
    SidecarScene scene;
    scene.sync = true;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(20);
    REQUIRE(scene.Replace());
    scene.Blocks(5);
    const uint32 before = scene.heard;
    scene.gate.closed = false;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard > before);
    CHECK(scene.heard + scene.silent == SidecarFrames);
}

// 기다리는 중에 처음으로 되돌리면 앞 재생이 버리려던 수가 남지 않는다.
TEST(SoundGraph_SidecarClipSyncResets) {
    SidecarScene scene;
    scene.sync = true;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(20);
    scene.gate.closed = false;
    scene.instance->Reset();
    scene.ClipStreamService()->PumpAll();
    scene.position = 0;
    scene.heard = 0;
    scene.silent = 0;
    scene.Blocks(MaxSidecarBlocks);
    CHECK(scene.finished && scene.wrong == 0);
    CHECK(scene.heard + scene.silent == SidecarFrames);
}

// 소리가 나지 않는 자리의 cue도 제시각에 난다.
TEST(SoundGraph_SidecarClipSyncCues) {
    constexpr uint32 CueFrame = 5000;
    SidecarScene scene;
    scene.sync = true;
    scene.cueFrame = CueFrame;
    scene.finishedPin = 4;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.PrepareClip(&scene));
    scene.gate.closed = true;
    scene.Blocks(CueFrame / SoundGraphBlockFrames);
    CHECK(!scene.finished);
    scene.Block();
    CHECK(scene.finished);
    CHECK(scene.instance->FinishedFrame() == CueFrame % SoundGraphBlockFrames);
}

// 음높이를 올려도 온 뒤의 표본이 끊기지 않은 재생과 같다. 무음과 맞닿은 표본은 0과 섞이므로 뺀다.
TEST(SoundGraph_SidecarClipSyncPitched) {
    constexpr uint32 Blocks = 45;
    constexpr uint32 LateBlocks = 20;
    constexpr usize Total = usize{Blocks} * SoundGraphBlockFrames;
    SystemAllocator allocator;
    Array<float> outputs[2] = {Array<float>(allocator), Array<float>(allocator)};
    for (uint32 run = 0; run < 2; ++run) {
        SidecarScene scene;
        scene.sync = true;
        scene.pitch = 7.0f;
        REQUIRE(scene.Start(false));
        REQUIRE(scene.PrepareClip(&scene));
        REQUIRE(outputs[run].TryReserve(Total));
        scene.gate.closed = run == 1;
        for (uint32 block = 0; block < Blocks; ++block) {
            scene.gate.closed = scene.gate.closed && block < LateBlocks;
            scene.Block();
            REQUIRE(outputs[run].TryAppend(
                Span<const float>(scene.instance->Output(0), SoundGraphBlockFrames)));
        }
    }

    const Array<float>& steady = outputs[0];
    const Array<float>& late = outputs[1];
    usize silent = 0;
    usize compared = 0;
    usize wrong = 0;
    for (usize frame = 1; frame + 1 < Total; ++frame) {
        silent += late[frame] == 0.0f ? 1u : 0u;
        if (late[frame - 1] == 0.0f || late[frame] == 0.0f || late[frame + 1] == 0.0f) {
            continue;
        }

        ++compared;
        wrong += math::Abs(late[frame] - steady[frame]) <= SidecarTolerance ? 0u : 1u;
    }

    CHECK(silent > 0 && wrong == 0);
    // 온 뒤에도 견준 표본이 있다(청크 0만으로는 이만큼 나오지 않는다).
    CHECK(compared > SidecarChunkFrames);
}

} // namespace sound_graph_sidecar_clip_tests_file
