#include <Audio/AudioDecoder.h>
#include <Audio/AudioSignalPatchRing.h>
#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AU10h4a 재생 중 교체의 상태 잇기 시험이다(Docs/Design/AudioSystem 3.60b절): 바뀌지 않은 노드는
// 이어지고 새 노드는 처음부터, On Play·trigger, 키 없는 프로그램 거부, 옛 소유자 수가 늘지 않음,
// 신호 버스·파일 쓰기·압축 clip 디코더를 페이드 동안 한 번만 쓰기, 상태 크기 상한, AudioRT 무할당.
// 노드 종류마다의 규칙은 SoundGraphTools의 SoundGraphCarry_EveryTypeContinues가 본다.
namespace sound_graph_carry_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr float Tolerance = 1.0e-5f;
constexpr float RampStep = 1.0e-4f;
constexpr uint32 ClipFrames = 8000;
constexpr uint32 PlayerAudioPin = 10;
// Wave Writer의 첫 Audio 입력이다.
constexpr uint32 WaveWriterAudioPin = 2;
// 두 그래프의 이득이다(다르게 두어 섞는 이득이 뒤바뀌면 드러난다).
constexpr float OldLevel = 1.0f;
constexpr float NewLevel = 0.25f;
constexpr uint32 FadeBlocks = 4;
constexpr uint32 FadeFrames = FadeBlocks * Block;
constexpr Guid SourceKey{7, 1};
constexpr Guid MiddleKey{7, 2};
constexpr Guid SinkKey{7, 3};

bool Near(float actual, float expected, float tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

SoundNodeSettings Ints(int32 first, int32 second = 0) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = first;
    settings.ints[1] = second;
    return settings;
}

SharedPtr<const SoundPcm> RampClip(Allocator& allocator) noexcept {
    auto made = SoundPcm::TryAllocate(allocator, 1, ClipFrames, audio::DefaultMixSampleRate);
    if (!made) {
        platform::Fatal("Carry test clip was not allocated");
    }

    Span<float> samples = made.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < ClipFrames; ++frame) {
        samples[frame] = static_cast<float>(frame) * RampStep;
    }

    return SharedPtr<const SoundPcm>(Move(made.Value()));
}

SharedPtr<const SoundGraphProgram> Finish(SoundGraphBuilder& builder, bool ok,
                                          Allocator& allocator) noexcept {
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Carry test program was not built");
    }

    return built.Value();
}

// OnPlay → Clip Player → Gain(gain) → 출력이다. keys면 노드 키를 단다.
SharedPtr<const SoundGraphProgram> PlayerGraph(Allocator& allocator,
                                               const SharedPtr<const SoundPcm>& clip, float gain,
                                               bool keys = true) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 player = builder.AddNode("Sound.ClipPlayer", Ints(1)).Value();
    const uint32 volume = builder.AddNode("Sound.Gain", SoundNodeSettings{}).Value();
    SoundValue value = SoundValue::Of(SoundPinType::Clip);
    value.intValue = static_cast<int32>(builder.AddClip(clip).Value());
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
                    builder.SetDefault(player, 2, value).IsOk() &&
                    builder.Connect(player, PlayerAudioPin, volume, 0).IsOk() &&
                    builder.SetDefault(volume, 1, SoundValue::Float(gain)).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, volume, 0).IsOk() &&
                    (!keys || (builder.SetNodeKey(player, SourceKey).IsOk() &&
                               builder.SetNodeKey(volume, MiddleKey).IsOk()));
    return Finish(builder, ok, allocator);
}

UniquePtr<SoundGraphInstance> MakeInstance(SharedPtr<const SoundGraphProgram> program,
                                           Allocator& allocator,
                                           const SoundNodeEnvironment& environment = {}) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), environment, allocator);
    if (!made) {
        platform::Fatal("Carry test instance was not created");
    }

    return Move(made.Value());
}

// 생성기에서 mono 블록 하나를 받는다.
void Render(SoundGraphGenerator& generator, float (&out)[Block]) noexcept {
    audio::PlanarView view;
    view.channelCount = 1;
    view.frameCount = Block;
    view.channels[0] = out;
    generator.Generate(view);
}

void Skip(SoundGraphGenerator& generator, uint32 blocks) noexcept {
    float samples[Block];
    for (uint32 block = 0; block < blocks; ++block) {
        Render(generator, samples);
    }
}

// Acquire마다 새 링을 만들어 모두 쥐는 patcher다.
class RingPatcher final : public SoundGraphSignalPatcher {
public:
    explicit RingPatcher(Allocator& allocator) noexcept : rings(allocator), allocator_(allocator) {
    }

    Result<audio::AudioSignalPatchRing*> Acquire(uint32, audio::AudioSignalPatchDirection,
                                                 uint32 channels) noexcept override {
        auto made = audio::AudioSignalPatchRing::TryCreate(allocator_, channels, 64 * Block);
        if (!made || !rings.TryPushBack(Move(made.Value()))) {
            return Result<audio::AudioSignalPatchRing*>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<audio::AudioSignalPatchRing*>::Success(rings[rings.Size() - 1].Get());
    }

    void Release(audio::AudioSignalPatchRing*) noexcept override {
        ++released;
    }

    Array<UniquePtr<audio::AudioSignalPatchRing>> rings;
    uint32 released = 0;

private:
    Allocator& allocator_;
};

// Acquire마다 새 쓰기 칸을 만드는 파일 쓰기 공급자다.
class LinkHost final : public SoundGraphWaveWriterHost {
public:
    explicit LinkHost(Allocator& allocator) noexcept
        : links(allocator), rings(allocator), allocator_(allocator) {
    }

    Result<SoundGraphWaveWriterLink*> Acquire(uint32 channels, uint32) noexcept override {
        auto ring = audio::AudioSignalPatchRing::TryCreate(allocator_, channels, 64 * Block);
        auto link = UniquePtr<SoundGraphWaveWriterLink>::TryMake(allocator_);
        if (!ring || !link) {
            return Result<SoundGraphWaveWriterLink*>::Failure(ErrorCode::OutOfMemory);
        }

        link.Value()->ring = ring.Value().Get();
        if (!rings.TryPushBack(Move(ring.Value())) || !links.TryPushBack(Move(link.Value()))) {
            return Result<SoundGraphWaveWriterLink*>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<SoundGraphWaveWriterLink*>::Success(links[links.Size() - 1].Get());
    }

    void Release(SoundGraphWaveWriterLink*) noexcept override {
        ++released;
    }

    Array<UniquePtr<SoundGraphWaveWriterLink>> links;
    Array<UniquePtr<audio::AudioSignalPatchRing>> rings;
    uint32 released = 0;

private:
    Allocator& allocator_;
};

// 두 블록 뒤에 시작한 페이드의 재생 frame별 새 그래프 이득이다(생성기와 같은 식 — 스펙 3.57.10절).
float FadeGain(uint32 frame) noexcept {
    constexpr uint32 FadeStart = 2 * Block;
    if (frame < FadeStart) {
        return 0.0f;
    }

    const uint32 done = frame - FadeStart + 1;
    return done >= FadeFrames ? 1.0f : static_cast<float>(done) / static_cast<float>(FadeFrames);
}

// ring에 firstBlock부터 blocks 블록의 clip 표본(재생 frame × RampStep)이 levelAt(frame)배로 끊김
// 없이 한 번씩 있고 그 밖에는 없는가.
template <class LevelAt>
bool RingHolds(audio::AudioSignalPatchRing& ring, uint32 firstBlock, uint32 blocks,
               const LevelAt& levelAt) noexcept {
    float samples[Block] = {};
    float* targets[] = {samples};
    for (uint32 block = firstBlock; block < firstBlock + blocks; ++block) {
        if (ring.Read(targets, 1, Block) != Block) {
            return false;
        }

        for (uint32 offset = 0; offset < Block; ++offset) {
            const uint32 frame = block * Block + offset;
            if (!Near(samples[offset], static_cast<float>(frame) * RampStep * levelAt(frame))) {
                return false;
            }
        }
    }

    return ring.Read(targets, 1, Block) == 0;
}

// OnPlay → Clip Player → Gain(level) → 받는 노드 둘이다. 첫째 받는 노드는 두 그래프에서 짝이고
// 둘째와 Gain은 level마다 키가 달라 짝이 없다(Gain은 이득을 보간하지 않고 새로 시작한다).
SharedPtr<const SoundGraphProgram> SinkGraph(SoundGraphBuilder& builder, Allocator& allocator,
                                             const SharedPtr<const SoundPcm>& clip, float level,
                                             uint32 paired, uint32 single,
                                             uint32 audioPin) noexcept {
    const uint32 player = builder.AddNode("Sound.ClipPlayer", Ints(1)).Value();
    const uint32 volume = builder.AddNode("Sound.Gain", SoundNodeSettings{}).Value();
    SoundValue value = SoundValue::Of(SoundPinType::Clip);
    value.intValue = static_cast<int32>(builder.AddClip(clip).Value());
    const uint64 variant = level == OldLevel ? 1 : 2;
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
                    builder.SetDefault(player, 2, value).IsOk() &&
                    builder.Connect(player, PlayerAudioPin, volume, 0).IsOk() &&
                    builder.SetDefault(volume, 1, SoundValue::Float(level)).IsOk() &&
                    builder.Connect(volume, 0, paired, audioPin).IsOk() &&
                    builder.Connect(volume, 0, single, audioPin).IsOk() &&
                    builder.SetNodeKey(player, SourceKey).IsOk() &&
                    builder.SetNodeKey(paired, SinkKey).IsOk() &&
                    builder.SetNodeKey(volume, Guid{8, variant}).IsOk() &&
                    builder.SetNodeKey(single, Guid{9, variant}).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, player, PlayerAudioPin).IsOk();
    return Finish(builder, ok, allocator);
}

SharedPtr<const SoundGraphProgram>
BusSinkGraph(Allocator& allocator, const SharedPtr<const SoundPcm>& clip, float level) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 paired = builder.AddNode("Sound.SignalBusWrite", Ints(1, 0)).Value();
    const uint32 single = builder.AddNode("Sound.SignalBusWrite", Ints(1, 1)).Value();
    if (!builder.AddSignalBusSlot() || !builder.AddSignalBusSlot()) {
        platform::Fatal("Carry test signal bus slots were not added");
    }

    return SinkGraph(builder, allocator, clip, level, paired, single, 0);
}

SharedPtr<const SoundGraphProgram>
FileSinkGraph(Allocator& allocator, const SharedPtr<const SoundPcm>& clip, float level) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 paired = builder.AddNode("Sound.WaveWriter", Ints(1)).Value();
    const uint32 single = builder.AddNode("Sound.WaveWriter", Ints(1)).Value();
    return SinkGraph(builder, allocator, clip, level, paired, single, WaveWriterAudioPin);
}

// 압축(PCM16) clip 하나를 트는 인스턴스를 만든다. 편집마다 새 프로그램이고 압축 데이터는 같다.
class StreamInstances {
public:
    explicit StreamInstances(Allocator& allocator) noexcept : allocator_(allocator) {
        Array<float> samples(allocator);
        audio::PlanarConstView view;
        audio::Pcm16AudioEncoder encoder;
        audio::EncodedAudio encoded(allocator);
        Array<uint8> bytes(allocator);
        bool ok = samples.TryResize(ClipFrames).IsOk();
        for (uint32 frame = 0; ok && frame < ClipFrames; ++frame) {
            samples[frame] = static_cast<float>(frame) * RampStep;
        }

        view.channelCount = 1;
        view.frameCount = ClipFrames;
        view.channels[0] = samples.Data();
        ok = ok &&
             encoder
                 .Encode(view, audio::DefaultMixSampleRate, audio::DefaultAudioChannelMask(1), {},
                         encoded)
                 .IsOk() &&
             audio::WriteAudioPlatformData(encoded, audio::AudioPlatformDataOptions{}, bytes)
                 .IsOk() &&
             audio::RegisterBuiltInAudioDecoders(decoders_).IsOk();
        auto data = SoundStreamData::TryCreate(allocator, bytes.View());
        if (!ok || !data) {
            platform::Fatal("Carry stream clip was not encoded");
        }

        stream_ = SharedPtr<const SoundStreamData>(Move(data.Value()));
    }

    UniquePtr<SoundGraphInstance> Make() noexcept {
        SoundGraphBuilder builder(allocator_);
        const uint32 player = builder.AddNode("Sound.ClipPlayer", Ints(1)).Value();
        SoundValue value = SoundValue::Of(SoundPinType::Clip);
        value.intValue = static_cast<int32>(builder.AddClipSlot().Value());
        const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
                        builder.SetDefault(player, 2, value).IsOk() &&
                        builder.SetNodeKey(player, SourceKey).IsOk() &&
                        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                        builder.ConnectOutput(0, player, PlayerAudioPin).IsOk();
        Array<uint8> bytes(allocator_);
        const SoundGraphClip table[] = {SoundGraphClip{
            SharedPtr<const SoundPcm>(), SharedPtr<const SoundGraphClipInfo>(), stream_}};
        auto read =
            WriteSoundGraphProgram(*Finish(builder, ok, allocator_), bytes)
                ? ReadSoundGraphProgram(bytes.View(), Span<const SoundGraphClip>(table), allocator_)
                : Result<SharedPtr<const SoundGraphProgram>>::Failure(ErrorCode::OutOfMemory);
        if (!read) {
            platform::Fatal("Carry stream program was not read");
        }

        UniquePtr<SoundGraphInstance> instance = MakeInstance(read.Value(), allocator_);
        if (!instance->PrepareClipStream(instance->Program().Clips()[0], decoders_)) {
            platform::Fatal("Carry stream decoder was not prepared");
        }

        return instance;
    }

private:
    Allocator& allocator_;
    audio::AudioDecoderTable decoders_;
    SharedPtr<const SoundStreamData> stream_;
};

// 다음 blocks 블록이 clip의 position부터 이어지는가(position을 옮긴다).
bool ContinuesFrom(SoundGraphGenerator& generator, uint32& position, uint32 blocks) noexcept {
    constexpr float Pcm16Tolerance = 1.0f / 16384.0f;
    bool same = true;
    for (uint32 block = 0; block < blocks; ++block) {
        float out[Block];
        Render(generator, out);
        for (uint32 frame = 0; frame < Block; ++frame) {
            same = same && Near(out[frame], static_cast<float>(position + frame) * RampStep,
                                Pcm16Tolerance);
        }

        position += Block;
    }

    return same;
}

} // namespace

// 게인만 바꾼 교체: 재생 위치가 이어지고(처음부터 다시 내지 않는다) 페이드가 끝나면 새 게인이다.
// Restart는 처음부터 다시 낸다.
TEST(SoundGraphCarry_PlayerKeepsPosition) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    for (const bool keep : {true, false}) {
        SoundGraphGenerator generator(MakeInstance(PlayerGraph(allocator, clip, 1.0f), allocator));
        Skip(generator, 5);
        REQUIRE(generator.OfferReplacement(
            MakeInstance(PlayerGraph(allocator, clip, 0.5f), allocator), FadeFrames,
            keep ? SoundGraphReplaceMode::KeepState : SoundGraphReplaceMode::Restart));
        Skip(generator, FadeBlocks);
        float samples[Block];
        // 게인 노드의 이득 보간이 끝난 뒤를 본다.
        Render(generator, samples);
        Render(generator, samples);
        const uint32 position = (keep ? 5 + FadeBlocks + 1 : FadeBlocks + 1) * Block;
        CHECK(Near(samples[10], static_cast<float>(position + 10) * RampStep * 0.5f));
        generator.CollectRetired();
        CHECK(generator.LiveInstances() == 1);
    }
}

// 같은 그래프로 바꾸면 페이드 동안에도 소리가 그대로다.
TEST(SoundGraphCarry_SameGraphIsSeamless) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    SoundGraphGenerator generator(MakeInstance(PlayerGraph(allocator, clip, 1.0f), allocator));
    Skip(generator, 3);
    REQUIRE(generator.OfferReplacement(MakeInstance(PlayerGraph(allocator, clip, 1.0f), allocator),
                                       FadeFrames, SoundGraphReplaceMode::KeepState));
    bool same = true;
    float samples[Block];
    for (uint32 block = 3; block < 3 + 2 * FadeBlocks; ++block) {
        Render(generator, samples);
        for (uint32 frame = 0; frame < Block; ++frame) {
            same =
                same && Near(samples[frame], static_cast<float>(block * Block + frame) * RampStep);
        }
    }

    CHECK(same);
}

// 첫 블록을 만들기 전에 바꾸면 On Play가 새 인스턴스에서 난다. 노드 키가 없으면 거부하고 옛
// 인스턴스는 그대로다.
TEST(SoundGraphCarry_PlayPendingAndKeys) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    SoundGraphGenerator generator(MakeInstance(PlayerGraph(allocator, clip, 1.0f), allocator));
    CHECK(generator
              .OfferReplacement(MakeInstance(PlayerGraph(allocator, clip, 1.0f, false), allocator),
                                0, SoundGraphReplaceMode::KeepState)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(generator.LiveInstances() == 1);
    REQUIRE(generator.OfferReplacement(MakeInstance(PlayerGraph(allocator, clip, 1.0f), allocator),
                                       0, SoundGraphReplaceMode::KeepState));
    float samples[Block];
    Render(generator, samples);
    CHECK(Near(samples[100], 100.0f * RampStep));
}

// 아직 내지 않은 trigger는 이름으로 이어지고, 이미 낸 것은 다시 나지 않는다.
TEST(SoundGraphCarry_PendingTriggers) {
    SystemAllocator allocator;
    const auto graph = [&]() noexcept {
        SoundGraphBuilder builder(allocator);
        const uint32 counter = builder.AddNode("Sound.TriggerCounter", SoundNodeSettings{}).Value();
        const uint32 hit =
            builder.AddInput("Hit", SoundPinType::Trigger, SoundValue::Of(SoundPinType::Trigger))
                .Value();
        const uint32 count = builder.AddValueOutput("Count", SoundPinType::Int).Value();
        uint32 countPin = 0;
        SoundNodeLayout layout;
        (void)FindSoundNodeType("Sound.TriggerCounter")->describe(SoundNodeSettings{}, layout);
        while (layout.outputs[countPin].type != SoundPinType::Int) {
            ++countPin;
        }

        const bool ok = builder.ConnectInput(hit, counter, 0).IsOk() &&
                        builder.ConnectValueOutput(count, counter, countPin).IsOk() &&
                        builder.SetNodeKey(counter, SourceKey).IsOk() &&
                        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk();
        return Finish(builder, ok, allocator);
    };

    const auto countOf = [](const SoundGraphInstance& instance) noexcept {
        return *static_cast<const int32*>(instance.ValueOutput(0));
    };

    UniquePtr<SoundGraphInstance> steady = MakeInstance(graph(), allocator);
    UniquePtr<SoundGraphInstance> next = MakeInstance(graph(), allocator);
    const uint32 hit = steady->Program().FindInput("Hit");
    REQUIRE(steady->Trigger(hit) && steady->Trigger(hit));
    steady->RenderBlock();
    const int32 before = countOf(*steady);
    REQUIRE(steady->Trigger(hit));
    REQUIRE(next->PrepareCarry(*steady));
    REQUIRE(next->Trigger(hit));
    next->CarryFrom(*steady);
    next->RenderBlock();
    CHECK(countOf(*next) == before + 2);
    next->RenderBlock();
    CHECK(countOf(*next) == before + 2);
}

// 편집을 100번 해도 쥔 앞 소유자가 늘지 않는다. 처음 프로그램의 글을 계속 쥔 Value 노드는 그
// 프로그램 하나만 살린다.
TEST(SoundGraphCarry_OwnersDoNotGrow) {
    SystemAllocator allocator;
    const auto graph = [&](StringView initial, float gain) noexcept {
        SoundGraphBuilder builder(allocator);
        const uint32 value =
            builder.AddNode("Sound.Value", Ints(static_cast<int32>(SoundPinType::String))).Value();
        const uint32 volume = builder.AddNode("Sound.Gain", SoundNodeSettings{}).Value();
        SoundValue text = SoundValue::Of(SoundPinType::String);
        text.intValue = static_cast<int32>(builder.AddString(initial).Value());
        const uint32 output = builder.AddValueOutput("Text", SoundPinType::String).Value();
        const bool ok = builder.SetDefault(value, 2, text).IsOk() &&
                        builder.SetDefault(volume, 1, SoundValue::Float(gain)).IsOk() &&
                        builder.ConnectValueOutput(output, value, 2).IsOk() &&
                        builder.SetNodeKey(value, SourceKey).IsOk() &&
                        builder.SetNodeKey(volume, MiddleKey).IsOk() &&
                        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                        builder.ConnectOutput(0, volume, 0).IsOk();
        return Finish(builder, ok, allocator);
    };

    SoundGraphGenerator generator(MakeInstance(graph("first", 1.0f), allocator));
    Skip(generator, 1);
    constexpr uint32 Edits = 100;
    for (uint32 edit = 0; edit < Edits; ++edit) {
        REQUIRE(generator.OfferReplacement(
            MakeInstance(graph("later", static_cast<float>(edit)), allocator), Block,
            SoundGraphReplaceMode::KeepState));
        Skip(generator, 2);
        generator.CollectRetired();
        REQUIRE(generator.Instance().PreviousOwners() == 1);
    }

    const SoundGraphString* held =
        *static_cast<const SoundGraphString* const*>(generator.Instance().ValueOutput(0));
    REQUIRE(held != nullptr);
    CHECK(held->text.View() == StringView("first"));
}

// 신호 버스 쓰기: 짝인 노드는 같은 링에 블록마다 한 번만 쓰고, 페이드 동안 두 그래프의 입력을
// 이득으로 섞는다. 짝이 없는 노드는 자기 링에 이득을 곱해 쓴다. 새로 받은 링은 비어 있고 옛
// 인스턴스와 함께 놓인다.
TEST(SoundGraphCarry_SignalBusMixesOnce) {
    SystemAllocator allocator;
    auto patcher = SharedPtr<RingPatcher>::TryMake(allocator, allocator);
    REQUIRE(patcher);
    SoundGraphServices services;
    services.patcher = patcher.Value();
    SoundNodeEnvironment environment;
    environment.services = &services;
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    SoundGraphGenerator generator(
        MakeInstance(BusSinkGraph(allocator, clip, OldLevel), allocator, environment));
    Skip(generator, 2);
    REQUIRE(generator.OfferReplacement(
        MakeInstance(BusSinkGraph(allocator, clip, NewLevel), allocator, environment), FadeFrames,
        SoundGraphReplaceMode::KeepState));
    Skip(generator, FadeBlocks + 2);
    generator.CollectRetired();

    // 링: 옛 짝 노드, 옛 짝 없는 노드, 새 짝 노드, 새 짝 없는 노드 순이다.
    const Array<UniquePtr<audio::AudioSignalPatchRing>>& rings = patcher.Value()->rings;
    REQUIRE(rings.Size() == 4);
    CHECK(RingHolds(*rings[0], 0, FadeBlocks + 4, [](uint32 frame) noexcept {
        const float gain = FadeGain(frame);
        return OldLevel * (1.0f - gain) + NewLevel * gain;
    }));
    CHECK(RingHolds(*rings[1], 0, FadeBlocks + 2,
                    [](uint32 frame) noexcept { return OldLevel * (1.0f - FadeGain(frame)); }));
    CHECK(RingHolds(*rings[2], 0, 0, [](uint32) noexcept { return 0.0f; }));
    CHECK(RingHolds(*rings[3], 2, FadeBlocks + 2,
                    [](uint32 frame) noexcept { return NewLevel * FadeGain(frame); }));
    CHECK(patcher.Value()->released == 2);
}

// 신호 버스 읽기: 링을 이어 읽어 표본을 빠뜨리거나 두 번 읽지 않는다.
TEST(SoundGraphCarry_SignalBusReadsOnce) {
    SystemAllocator allocator;
    auto patcher = SharedPtr<RingPatcher>::TryMake(allocator, allocator);
    REQUIRE(patcher);
    SoundGraphServices services;
    services.patcher = patcher.Value();
    SoundNodeEnvironment environment;
    environment.services = &services;
    const auto graph = [&]() noexcept {
        SoundGraphBuilder builder(allocator);
        const uint32 read = builder.AddNode("Sound.SignalBusRead", Ints(1, 0)).Value();
        const bool ok = builder.AddSignalBusSlot().IsOk() &&
                        builder.SetNodeKey(read, SourceKey).IsOk() &&
                        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                        builder.ConnectOutput(0, read, 0).IsOk();
        return Finish(builder, ok, allocator);
    };

    SoundGraphGenerator generator(MakeInstance(graph(), allocator, environment));
    constexpr uint32 Blocks = FadeBlocks + 4;
    for (uint32 block = 0; block < Blocks; ++block) {
        float samples[Block];
        for (uint32 frame = 0; frame < Block; ++frame) {
            samples[frame] = static_cast<float>(block * Block + frame) * RampStep;
        }

        const float* sources[] = {samples};
        REQUIRE(patcher.Value()->rings[0]->Write(sources, 1, Block));
    }

    Skip(generator, 2);
    REQUIRE(generator.OfferReplacement(MakeInstance(graph(), allocator, environment), FadeFrames,
                                       SoundGraphReplaceMode::KeepState));
    bool same = true;
    for (uint32 block = 2; block < Blocks; ++block) {
        float samples[Block];
        Render(generator, samples);
        for (uint32 frame = 0; frame < Block; ++frame) {
            same =
                same && Near(samples[frame], static_cast<float>(block * Block + frame) * RampStep);
        }
    }

    CHECK(same);
}

// 파일 쓰기: 짝인 노드는 같은 쓰기 칸에 이어 쓰고 파일을 다시 여닫지 않는다. 페이드 동안 두
// 그래프의 입력을 이득으로 섞는다. 짝이 없는 노드의 파일은 기록이라 이득을 곱하지 않는다.
TEST(SoundGraphCarry_WaveWriterKeepsFile) {
    SystemAllocator allocator;
    auto host = SharedPtr<LinkHost>::TryMake(allocator, allocator);
    REQUIRE(host);
    SoundGraphServices services;
    services.waveWriters = host.Value();
    SoundNodeEnvironment environment;
    environment.services = &services;
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    SoundGraphGenerator generator(
        MakeInstance(FileSinkGraph(allocator, clip, OldLevel), allocator, environment));
    Skip(generator, 2);
    REQUIRE(generator.OfferReplacement(
        MakeInstance(FileSinkGraph(allocator, clip, NewLevel), allocator, environment), FadeFrames,
        SoundGraphReplaceMode::KeepState));
    Skip(generator, FadeBlocks + 2);
    generator.CollectRetired();

    // 칸: 옛 짝 노드, 옛 짝 없는 노드, 새 짝 노드, 새 짝 없는 노드 순이다.
    const Array<UniquePtr<SoundGraphWaveWriterLink>>& links = host.Value()->links;
    REQUIRE(links.Size() == 4);
    constexpr uint32 Blocks[] = {FadeBlocks + 4, FadeBlocks + 2, 0, FadeBlocks + 2};
    for (uint32 index = 0; index < 4; ++index) {
        SoundGraphWaveEvent event;
        CHECK(links[index]->framesWritten == Blocks[index] * Block);
        if (Blocks[index] != 0) {
            REQUIRE(TryPopSoundGraphWaveEvent(*links[index], event));
            CHECK(event.kind == SoundGraphWaveEventKind::Open);
        }

        CHECK(!TryPopSoundGraphWaveEvent(*links[index], event));
    }

    CHECK(RingHolds(*links[0]->ring, 0, Blocks[0], [](uint32 frame) noexcept {
        const float gain = FadeGain(frame);
        return OldLevel * (1.0f - gain) + NewLevel * gain;
    }));
    CHECK(RingHolds(*links[1]->ring, 0, Blocks[1], [](uint32) noexcept { return OldLevel; }));
    CHECK(RingHolds(*links[3]->ring, 2, Blocks[3], [](uint32) noexcept { return NewLevel; }));
    CHECK(host.Value()->released == 2);
}

// 압축 clip: 디코더를 넘겨받아 표본이 끊기지 않는다. 디코더 테이블은 옛 소유자가 쥐고, Reset(가상화
// 뒤 다시 시작)도 안전하다.
TEST(SoundGraphCarry_ClipStreamContinues) {
    SystemAllocator allocator;
    StreamInstances streams(allocator);
    SoundGraphGenerator generator(streams.Make());
    uint32 position = 0;
    CHECK(ContinuesFrom(generator, position, 3));
    // 두 번 잇는다 — 디코더는 처음 인스턴스의 테이블에 있다.
    for (uint32 edit = 0; edit < 2; ++edit) {
        REQUIRE(generator.OfferReplacement(streams.Make(), FadeFrames,
                                           SoundGraphReplaceMode::KeepState));
        CHECK(ContinuesFrom(generator, position, FadeBlocks + 1));
        generator.CollectRetired();
        CHECK(generator.Instance().PreviousOwners() == 1);
    }

    generator.Reset();
    position = 0;
    CHECK(ContinuesFrom(generator, position, 2));
}

// 페이드 중 Reset은 페이드를 끝내고 새 인스턴스를 처음부터 돌린다. 디코더를 넘겨받은 뒤여도 같다.
TEST(SoundGraphCarry_ResetEndsFade) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    StreamInstances streams(allocator);
    for (const bool stream : {false, true}) {
        const auto make = [&]() noexcept {
            return stream ? streams.Make()
                          : MakeInstance(PlayerGraph(allocator, clip, 1.0f), allocator);
        };

        SoundGraphGenerator generator(make());
        Skip(generator, 3);
        REQUIRE(generator.OfferReplacement(make(), FadeFrames, SoundGraphReplaceMode::KeepState));
        Skip(generator, 1);
        generator.Reset();
        uint32 position = 0;
        CHECK(ContinuesFrom(generator, position, 2));
        generator.CollectRetired();
        CHECK(generator.LiveInstances() == 1);
        CHECK(ContinuesFrom(generator, position, 2));
    }
}

// 두 프로그램이 나누는 PCM clip은 새 프로그램이 쥐므로 앞 프로그램을 쥐지 않는다.
TEST(SoundGraphCarry_SharedClipKeepsNoOwner) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    SoundGraphGenerator generator(MakeInstance(PlayerGraph(allocator, clip, 1.0f), allocator));
    uint32 position = 0;
    CHECK(ContinuesFrom(generator, position, 2));
    for (uint32 edit = 0; edit < 3; ++edit) {
        REQUIRE(
            generator.OfferReplacement(MakeInstance(PlayerGraph(allocator, clip, 1.0f), allocator),
                                       Block, SoundGraphReplaceMode::KeepState));
        CHECK(ContinuesFrom(generator, position, 2));
        generator.CollectRetired();
        CHECK(generator.Instance().PreviousOwners() == 0);
    }
}

// 상태가 상한을 넘는 노드는 처음 상태로 시작한다(나머지는 잇는다).
TEST(SoundGraphCarry_StateLimit) {
    SystemAllocator allocator;
    constexpr uint32 Delays = 6;
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings settings = Ints(static_cast<int32>(SoundPinType::Time));
    settings.floats[0] = 5.0f;
    bool ok = builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk();
    for (uint32 index = 0; index < Delays; ++index) {
        auto delay = builder.AddNode("Sound.Delay", settings);
        ok = delay && builder.SetNodeKey(delay.Value(), Guid{9, index + 1}).IsOk() && ok;
    }

    const SharedPtr<const SoundGraphProgram> program = Finish(builder, ok, allocator);
    UniquePtr<SoundGraphInstance> first = MakeInstance(program, allocator);
    UniquePtr<SoundGraphInstance> second = MakeInstance(program, allocator);
    const usize each = program->Nodes()[0].type->stateBytes(settings, first->Environment());
    REQUIRE(each * Delays > MaxSoundGraphCarryBytes);
    REQUIRE(second->PrepareCarry(*first));
    CHECK(second->CarriedNodes() == MaxSoundGraphCarryBytes / each);
}

// 실시간 계약: 받기·페이드는 할당하지 않는다. 밖의 자원(신호 버스 링·쓰기 칸·디코더)을 넘겨받을
// 때도 같다.
TEST(SoundGraphCarry_DoesNotAllocateWhileRendering) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    auto patcher = SharedPtr<RingPatcher>::TryMake(allocator, allocator);
    auto host = SharedPtr<LinkHost>::TryMake(allocator, allocator);
    REQUIRE(patcher && host);
    SoundGraphServices services;
    services.patcher = patcher.Value();
    services.waveWriters = host.Value();
    SoundNodeEnvironment environment;
    environment.services = &services;
    StreamInstances streams(allocator);
    for (uint32 graph = 0; graph < 4; ++graph) {
        const auto make = [&](float level) noexcept {
            switch (graph) {
            case 0:
                return MakeInstance(PlayerGraph(allocator, clip, level), allocator);
            case 1:
                return MakeInstance(BusSinkGraph(allocator, clip, level), allocator, environment);
            case 2:
                return MakeInstance(FileSinkGraph(allocator, clip, level), allocator, environment);
            default:
                return streams.Make();
            }
        };

        SoundGraphGenerator generator(make(OldLevel));
        Skip(generator, 2);
        REQUIRE(generator.OfferReplacement(make(NewLevel), FadeFrames,
                                           SoundGraphReplaceMode::KeepState));
        const uint64 offered = allocator.Attempts();
        Skip(generator, FadeBlocks + 2);
        CHECK(allocator.Attempts() == offered);
    }
}

} // namespace sound_graph_carry_tests_file
