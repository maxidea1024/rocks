#include "AudioEngineTestSupport.h"

#include <Audio/Decibels.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/BusConvolutionReverbPreset.generated.h>
#include <AudioAssets/BusEffectPreset.generated.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Module/ModuleEntry.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10e2 convolution 에셋·엔진 시험이다(Docs/Design/AudioSystem 3.56.4·3.56.5·3.56.7절).
// - 에셋: IR 표본 검사, 스냅숏 공유(복사 없음·같은 설정이면 같은 주소)·NotReady·true stereo 규칙,
//   bulk 올리기(왕복·손상·같은 bulk 재사용), 프리셋 값(기본값·IR 없음·NotReady·범위 밖·위상 반전).
// - 엔진(Inline 제어 + Manual 렌더): 임펄스 IR 버스는 지연 없는 복사, blockSize·IR만 바꾼 프리셋
// 갱신은
//   다시 만들고 wet만 바꾸면 값 게시, 같은 IR을 두 버스가 공유(분할 메모리 한 벌), 통계.
using namespace rocks;
namespace audio_convolution_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float LevelTolerance = 1.0e-4f;
constexpr uint32 StartFrames = 6;
constexpr uint32 MaxWaitFrames = 200;
constexpr float SourceValue = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr uint64 FirstBusKey = 0xC001;
constexpr uint64 SecondBusKey = 0xC002;
constexpr uint64 ConvolutionPresetKey = 0xC101;
constexpr uint32 IrFrames = 300;

bool Near(float actual, float expected, float tolerance = LevelTolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

struct AssetRig {
    explicit AssetRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x434f4e5654535431ull, 1}) {
    }

    template <class T>
    ObjectHandle Make() noexcept {
        auto made = objects.NewObject<T>(objects.OwnerAccess(), TypeIdOf<T>());
        return made ? made.Value().Handle() : ObjectHandle{};
    }

    TypeRegistry types;
    ModuleRegistration registration;
    bool registered = false;
    ObjectRegistry objects;
};

// channels채널 delta IR(frame 0에 1)이다.
SharedPtr<const ImpulseResponseSamples> DeltaSamples(Allocator& allocator, uint32 channels,
                                                     uint32 frames = IrFrames) noexcept {
    Array<float> planar(allocator);
    if (!planar.TryResize(static_cast<usize>(channels) * frames)) {
        return {};
    }

    platform::MemoryZero(planar.Data(), planar.Size() * sizeof(float));
    for (uint32 channel = 0; channel < channels; ++channel) {
        planar[static_cast<usize>(channel) * frames] = 1.0f;
    }

    auto made = ImpulseResponseSamples::TryCreate(allocator, channels, TestRate, frames,
                                                  Span<const float>(planar.Data(), planar.Size()));
    return made ? made.Value() : SharedPtr<const ImpulseResponseSamples>{};
}

ImpulseResponseRef Snapshot(Allocator& allocator, SharedPtr<const ImpulseResponseSamples> samples,
                            float normalizationDb = 0.0f) noexcept {
    auto made = SharedPtr<ImpulseResponseData>::TryMake(allocator);
    if (!made) {
        return {};
    }

    made.Value()->samples = Move(samples);
    made.Value()->normalizationVolumeDb = normalizationDb;
    return ImpulseResponseRef(made.Value());
}

BusEffectValue Convolution(const ImpulseResponseRef& impulse, uint32 partitionFrames = 256,
                           float wet = 1.0f) noexcept {
    BusEffectValue value;
    value.presetKey = ConvolutionPresetKey;
    value.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Convolution);
    value.params.convolution.wetLevel = wet;
    value.params.convolution.normalizationGain = impulse ? impulse->NormalizationGain() : 1.0f;
    value.convolutionLayout.partitionFrames = partitionFrames;
    value.impulse = impulse;
    return value;
}

BusEffectChainRef Chain(Allocator& allocator, const BusEffectValue& effect) noexcept {
    auto made = SharedPtr<BusEffectChainValue>::TryMake(allocator);
    if (!made) {
        return {};
    }

    BusEffectChainValue& chain = *made.Value().Get();
    chain.serial = NextMixBusSerial();
    chain.entries[chain.count++] = effect;
    return BusEffectChainRef(made.Value());
}

MixBusRef EffectBus(Allocator& allocator, uint64 key, BusEffectChainRef effects) noexcept {
    auto made = SharedPtr<MixBusChain>::TryMake(allocator);
    if (!made) {
        return {};
    }

    MixBusChain& chain = *made.Value().Get();
    chain.links[0].key = key;
    chain.links[0].effects = Move(effects);
    chain.depth = 1;
    chain.serial = NextMixBusSerial();
    return made.Value();
}

PlaybackHandle PlayTo(AudioEngine& fixture, const MixBusRef& bus) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceValue, TestRate);
    playable.looping = true;
    playable.bus = bus;
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    if (!sound) {
        return {};
    }

    auto played = fixture.audio->Play2D(sound.Value());
    return played ? played.Value() : PlaybackHandle{};
}

float Peak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

template <class Condition>
bool RunUntil(AudioEngine& fixture, Condition condition) noexcept {
    for (uint32 frame = 0; frame < MaxWaitFrames; ++frame) {
        if (condition(fixture.audio->ControlStats())) {
            return true;
        }

        if (!fixture.Frame()) {
            return false;
        }
    }

    return false;
}

// samples bulk 읽기 시험 reader다(context = 바이트 배열).
Result<Span<const uint8>> ReadTestBulk(void* context, const BulkDataRef& ref) noexcept {
    (void)ref;
    const Array<uint8>& bytes = *static_cast<const Array<uint8>*>(context);
    return Result<Span<const uint8>>::Success(Span<const uint8>(bytes.Data(), bytes.Size()));
}

void AppendFloat(Array<uint8>& bytes, float value) noexcept {
    uint32 raw = 0;
    platform::MemoryCopy(&raw, &value, sizeof(raw));
    for (uint32 shift = 0; shift < 32; shift += 8) {
        CHECK(bytes.TryPushBack(static_cast<uint8>(raw >> shift)));
    }
}

} // namespace

// IR 표본·스냅숏: 채널 3 Unsupported, 길이 불일치·비유한 InvalidArgument, 표본 없음 NotReady. 같은
// 설정이면 같은 스냅숏(같은 주소), 설정을 바꾸면 새 스냅숏, 표본은 복사하지 않고 공유한다. true
// stereo는 2·4·8채널만, normalization은 [−60, 15] dB다.
TEST(EngineAudio_ImpulseResponseSnapshot) {
    SystemAllocator allocator;
    const float three[] = {0.0f, 0.0f, 0.0f};
    CHECK(ImpulseResponseSamples::TryCreate(allocator, 3, TestRate, 1, Span<const float>(three))
              .Error() == ErrorCode::Unsupported);
    CHECK(ImpulseResponseSamples::TryCreate(allocator, 2, TestRate, 2, Span<const float>(three))
              .Error() == ErrorCode::InvalidArgument);
    const float bad[] = {0.0f, platform::PlatformMath::QuietNaN<float>()};
    CHECK(ImpulseResponseSamples::TryCreate(allocator, 1, TestRate, 2, Span<const float>(bad))
              .Error() == ErrorCode::InvalidArgument);

    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle handle = rig.Make<ImpulseResponse>();
    REQUIRE(!handle.IsNull());
    auto borrow = rig.objects.Resolve<ImpulseResponse>(access, handle);
    REQUIRE(borrow);
    ImpulseResponse& impulse = *borrow.Value().Get().Value();
    CHECK(impulse.MakeRef().Error() == ErrorCode::NotReady);
    impulse.SetSamples(DeltaSamples(allocator, 2));
    CHECK(impulse.channelCount == 2 && impulse.sampleRate == TestRate &&
          impulse.frameCount == IrFrames);
    auto first = impulse.MakeRef();
    REQUIRE(first);
    auto second = impulse.MakeRef();
    REQUIRE(second);
    CHECK(first.Value().Get() == second.Value().Get());
    CHECK(first.Value()->samples.Get() == impulse.Samples().Get());
    CHECK(Near(first.Value()->NormalizationGain(),
               audio::DecibelsToLinear(DefaultImpulseNormalizationDb)));
    impulse.normalizationVolumeDb = -6.0f;
    auto changed = impulse.MakeRef();
    REQUIRE(changed);
    CHECK(changed.Value().Get() != first.Value().Get());
    CHECK(changed.Value()->samples.Get() == first.Value()->samples.Get());
    impulse.normalizationVolumeDb = 16.0f;
    CHECK(impulse.MakeRef().Error() == ErrorCode::InvalidArgument);
    impulse.normalizationVolumeDb = 0.0f;
    impulse.trueStereo = true;
    CHECK(impulse.MakeRef());
    impulse.SetSamples(DeltaSamples(allocator, 6));
    CHECK(impulse.MakeRef().Error() == ErrorCode::InvalidArgument);
    impulse.SetSamples({});
    CHECK(impulse.channelCount == 0);
    CHECK(impulse.MakeRef().Error() == ErrorCode::NotReady);
}

// samples bulk 올리기: float32 planar LE 왕복, 같은 bulk면 다시 올리지 않음, byte 수 불일치
// CorruptData, bulk·reader 없음 NotReady.
TEST(EngineAudio_ImpulseResponseLoadSamples) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle handle = rig.Make<ImpulseResponse>();
    auto borrow = rig.objects.Resolve<ImpulseResponse>(access, handle);
    REQUIRE(borrow);
    ImpulseResponse& impulse = *borrow.Value().Get().Value();
    Array<uint8> bytes(allocator);
    const float planar[] = {0.5f, -0.25f, 0.125f, 1.0f};
    for (const float value : planar) {
        AppendFloat(bytes, value);
    }

    CHECK(impulse.LoadSamples(allocator, &ReadTestBulk, &bytes).Error() == ErrorCode::NotReady);
    impulse.channelCount = 2;
    impulse.sampleRate = TestRate;
    impulse.frameCount = 2;
    impulse.samples.bulkId = 1;
    impulse.samples.rawBytes = bytes.Size();
    CHECK(impulse.LoadSamples(allocator, nullptr, &bytes).Error() == ErrorCode::NotReady);
    REQUIRE(impulse.LoadSamples(allocator, &ReadTestBulk, &bytes));
    REQUIRE(impulse.Samples());
    const ImpulseResponseSamples* loaded = impulse.Samples().Get();
    CHECK(loaded->Channel(0)[0] == 0.5f && loaded->Channel(0)[1] == -0.25f &&
          loaded->Channel(1)[0] == 0.125f && loaded->Channel(1)[1] == 1.0f);
    REQUIRE(impulse.LoadSamples(allocator, &ReadTestBulk, &bytes));
    CHECK(impulse.Samples().Get() == loaded);
    impulse.frameCount = 3;
    CHECK(impulse.LoadSamples(allocator, &ReadTestBulk, &bytes).Error() == ErrorCode::CorruptData);
    CHECK(impulse.Samples().Get() == loaded);
}

// 채널을 차례로 byte로 바꿔 붙이면 표본을 푸는 쪽이 같은 값을 읽는다. 앞의 byte는 그대로이고 빈
// 채널은 아무것도 더하지 않는다.
TEST(EngineAudio_ImpulseResponseAppendBytes) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    const float left[] = {0.5f, -0.25f};
    const float right[] = {0.125f, 1.0f};
    REQUIRE(ImpulseResponseSamples::AppendBytes(left, bytes));
    REQUIRE(ImpulseResponseSamples::AppendBytes({}, bytes));
    REQUIRE(ImpulseResponseSamples::AppendBytes(right, bytes));
    Array<uint8> expected(allocator);
    for (const float value : left) {
        AppendFloat(expected, value);
    }

    for (const float value : right) {
        AppendFloat(expected, value);
    }

    REQUIRE(bytes.Size() == expected.Size());
    CHECK(platform::MemoryCompare(bytes.Data(), expected.Data(), bytes.Size()) == 0);
    auto samples = ImpulseResponseSamples::TryDecode(allocator, 2, TestRate, 2, bytes.View());
    REQUIRE(samples);
    CHECK(samples.Value()->Channel(0)[1] == -0.25f && samples.Value()->Channel(1)[0] == 0.125f);
}

// 프리셋 값: 기본값(UE — wet 0 dB·dry −96 dB·bleed −60 dB, Rocks 블록 256), IR 없음은 wet 무음
// 효과 값, IR 표본이 없으면 NotReady, 있으면 IR 스냅숏·normalization 이득, 위상 반전은 bleed 부호,
// 범위 밖 InvalidArgument. 값 검사는 분할 크기·kind 밖 IR을 거부한다.
TEST(EngineAudio_ConvolutionPresetValue) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle presetHandle = rig.Make<BusConvolutionReverbPreset>();
    const ObjectHandle impulseHandle = rig.Make<ImpulseResponse>();
    REQUIRE(!presetHandle.IsNull() && !impulseHandle.IsNull());
    auto presetBorrow = rig.objects.Resolve<BusConvolutionReverbPreset>(access, presetHandle);
    REQUIRE(presetBorrow);
    BusConvolutionReverbPreset& preset = *presetBorrow.Value().Get().Value();
    BusEffectValue value;
    REQUIRE(preset.MakeEffectValue(value, rig.objects, access));
    CHECK(value.presetKey == AudioObjectKey(presetHandle));
    CHECK(value.params.kind == audio::AudioEffectKind::Convolution);
    CHECK(value.params.convolution.wetLevel == 1.0f);
    CHECK(Near(value.params.convolution.dryLevel, audio::DecibelsToLinear(-96.0f), 1.0e-7f));
    CHECK(Near(value.params.convolution.rearBleed, audio::DecibelsToLinear(-60.0f), 1.0e-7f));
    CHECK(value.convolutionLayout.partitionFrames == 256);
    CHECK(value.convolutionLayout.mixInputToImpulse && value.convolutionLayout.mixOutputToOutput);
    CHECK(!value.impulse);
    CHECK(ValidateBusEffectValue(value));

    REQUIRE(rig.objects.SetReference(access, presetHandle, preset.impulseResponse, impulseHandle));
    CHECK(preset.MakeEffectValue(value, rig.objects, access).Error() == ErrorCode::NotReady);
    {
        auto impulseBorrow = rig.objects.Resolve<ImpulseResponse>(access, impulseHandle);
        REQUIRE(impulseBorrow);
        impulseBorrow.Value().Get().Value()->SetSamples(DeltaSamples(allocator, 2));
    }

    preset.blockSize = ConvolutionBlockSize::Frames1024;
    preset.invertRearBleedPhase = true;
    REQUIRE(preset.MakeEffectValue(value, rig.objects, access));
    REQUIRE(value.impulse);
    CHECK(value.impulse->samples->ChannelCount() == 2);
    CHECK(Near(value.params.convolution.normalizationGain,
               audio::DecibelsToLinear(DefaultImpulseNormalizationDb)));
    CHECK(value.params.convolution.rearBleed < 0.0f);
    CHECK(value.convolutionLayout.partitionFrames == 1024);
    CHECK(ValidateBusEffectValue(value));
    preset.wetVolumeDb = 1.0f;
    CHECK(preset.MakeEffectValue(value, rig.objects, access).Error() == ErrorCode::InvalidArgument);

    BusEffectValue odd = Convolution({}, 128);
    CHECK(ValidateBusEffectValue(odd).Error() == ErrorCode::InvalidArgument);
    BusEffectValue reverb;
    reverb.presetKey = ConvolutionPresetKey;
    reverb.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Reverb);
    reverb.impulse = Snapshot(allocator, DeltaSamples(allocator, 2));
    CHECK(ValidateBusEffectValue(reverb).Error() == ErrorCode::InvalidArgument);
}

// 엔진: 임펄스 IR(0 dB) 버스는 지연 없는 복사다(P = 블록이라 지연 0). wet만 바꾼 갱신은 값 게시,
// blockSize·IR을 바꾼 갱신은 다시 만든다. 같은 IR을 두 버스가 쓰면 분할 메모리는 한 벌이다.
TEST(EngineAudio_ConvolutionBusEffect) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ImpulseResponseRef impulse =
        Snapshot(fixture.allocator, DeltaSamples(fixture.allocator, 2));
    REQUIRE(impulse);
    const MixBusRef first =
        EffectBus(fixture.allocator, FirstBusKey, Chain(fixture.allocator, Convolution(impulse)));
    REQUIRE(PlayTo(fixture, first).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
    AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.convolutionEffects == 1);
    CHECK(stats.convolutionPartitions == (IrFrames + 255) / 256);
    const uint64 oneImpulse = stats.convolutionImpulseBytes;
    CHECK(oneImpulse != 0);

    // 같은 IR의 둘째 버스: 분할 메모리는 그대로다.
    const MixBusRef second =
        EffectBus(fixture.allocator, SecondBusKey, Chain(fixture.allocator, Convolution(impulse)));
    REQUIRE(PlayTo(fixture, second).IsValid());
    REQUIRE(fixture.Frames(2));
    stats = fixture.audio->ControlStats();
    CHECK(stats.convolutionEffects == 2);
    CHECK(stats.convolutionImpulseBytes == oneImpulse);

    // wet만 바꾸면 값 게시(재생성 없음).
    REQUIRE(fixture.audio->UpdateBusEffectPreset(Convolution(impulse, 256, 0.5f)));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().effectRebuilds == 0);

    // blockSize를 바꾸면 다시 만든다(두 버스 모두).
    REQUIRE(fixture.audio->UpdateBusEffectPreset(Convolution(impulse, 512, 0.5f)));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().effectRebuilds == 2);

    // IR 스냅숏만 바꿔도 다시 만든다.
    const ImpulseResponseRef other =
        Snapshot(fixture.allocator, DeltaSamples(fixture.allocator, 2), -6.0f);
    REQUIRE(fixture.audio->UpdateBusEffectPreset(Convolution(other, 512, 0.5f)));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().effectRebuilds == 4);
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& value) noexcept {
        return value.liveEffects == 2 && value.convolutionEffects == 2;
    }));
    CHECK(fixture.audio->ControlStats().convolutionBuildMaxMicroseconds >=
          fixture.audio->ControlStats().convolutionBuildMicroseconds);
}

} // namespace audio_convolution_engine_tests_file
