#include "AudioEngineTestSupport.h"

#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Module/ModuleEntry.h>
#include <EngineAudio/ReverbZone.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// AU10e3 장치 리버브 convolution 시험이다(Docs/Design/AudioSystem 3.56.6·3.56.7절).
// - 에셋: ReverbPreset Convolution 값(IR 참조·분할 크기·NotReady), 값 검사.
// - 엔진(Inline 제어 + Manual 렌더): 리버브 존 알고리즘 ↔ convolution 전환, convolution 장치
// 리버브(임펄스 IR이면 return = send 복사), 같은
//   IR의 volume 변화는 값 보간(새 효과 없음), 알고리즘 → convolution·IR 변경·convolution →
//   알고리즘은 ReverbReturn 체인 교차 페이드로 전환(옛 체인은 fade 뒤 놓인다), 엔진 효과는
//   liveEffects에 없다.
// 재생은 mono 상수 0.2의 Direct(0.5배) = 0.1이고 분류 2D send 양 1로 리버브에 보낸다.
using namespace rocks;
namespace audio_reverb_convolution_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float LevelTolerance = 1.0e-3f;
constexpr uint32 StartFrames = 6;
constexpr uint32 MaxWaitFrames = 400;
constexpr float SourceValue = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr float FadeSeconds = 0.5f;
constexpr uint64 CategoryKey = 0xC201;
constexpr uint64 ConvolutionPresetKey = 0xA201;
constexpr uint64 OtherConvolutionPresetKey = 0xA202;
constexpr uint64 RoomPresetKey = 0xA203;
constexpr uint64 FirstTag = 1;
constexpr uint32 IrFrames = 64;

bool Near(float actual, float expected, float tolerance = LevelTolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

struct AssetRig {
    explicit AssetRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x5256434f4e543031ull, 1}) {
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

// stereo delta IR(frame 0에 1, 0 dB 정규화) 스냅숏이다.
ImpulseResponseRef DeltaImpulse(Allocator& allocator) noexcept {
    Array<float> planar(allocator);
    if (!planar.TryResize(static_cast<usize>(2) * IrFrames)) {
        return {};
    }

    platform::MemoryZero(planar.Data(), planar.Size() * sizeof(float));
    planar[0] = 1.0f;
    planar[IrFrames] = 1.0f;
    auto samples = ImpulseResponseSamples::TryCreate(
        allocator, 2, TestRate, IrFrames, Span<const float>(planar.Data(), planar.Size()));
    auto made = SharedPtr<ImpulseResponseData>::TryMake(allocator);
    if (!samples || !made) {
        return {};
    }

    made.Value()->samples = Move(samples.Value());
    made.Value()->normalizationVolumeDb = 0.0f;
    return ImpulseResponseRef(made.Value());
}

ReverbPresetValue ConvolutionPreset(uint64 key, const ImpulseResponseRef& impulse) noexcept {
    ReverbPresetValue value;
    value.presetKey = key;
    value.params = DefaultReverbPresetParams();
    value.kind = ReverbPresetKind::Convolution;
    value.impulse = impulse;
    return value;
}

ReverbPresetValue RoomPreset() noexcept {
    ReverbPresetValue value;
    value.presetKey = RoomPresetKey;
    value.params = DefaultReverbPresetParams();
    return value;
}

SoundCategoryChainRef Category(Allocator& allocator) noexcept {
    auto made = SharedPtr<SoundCategoryChain>::TryMake(allocator);
    if (!made) {
        return {};
    }

    SoundCategoryChain& chain = *made.Value().Get();
    chain.links[0].key = CategoryKey;
    chain.links[0].properties.default2DReverbSendAmount = 1.0f;
    chain.depth = 1;
    return made.Value();
}

PlaybackHandle Play(AudioEngine& fixture) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceValue, TestRate);
    playable.looping = true;
    playable.category = Category(fixture.allocator);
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

} // namespace

// ReverbPreset Convolution 값: IR 참조를 풀어 스냅숏을 싣고(분할 크기 enum → frame), IR 표본이
// 없으면 NotReady, 값 검사는 분할 크기 밖·알고리즘의 IR을 거부한다.
TEST(EngineAudio_ReverbPresetConvolutionValue) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle presetHandle = rig.Make<ReverbPreset>();
    const ObjectHandle impulseHandle = rig.Make<ImpulseResponse>();
    REQUIRE(!presetHandle.IsNull() && !impulseHandle.IsNull());
    auto borrow = rig.objects.Resolve<ReverbPreset>(access, presetHandle);
    REQUIRE(borrow);
    ReverbPreset& preset = *borrow.Value().Get().Value();
    preset.kind = ReverbPresetKind::Convolution;
    preset.convolutionBlockSize = ConvolutionBlockSize::Frames512;
    REQUIRE(rig.objects.SetReference(access, presetHandle, preset.impulseResponse, impulseHandle));
    ReverbPresetValue value;
    CHECK(preset.MakeValue(value, rig.objects, access).Error() == ErrorCode::NotReady);
    {
        auto impulse = rig.objects.Resolve<ImpulseResponse>(access, impulseHandle);
        REQUIRE(impulse);
        const float planar[] = {1.0f, 0.0f};
        auto samples =
            ImpulseResponseSamples::TryCreate(allocator, 1, TestRate, 2, Span<const float>(planar));
        REQUIRE(samples);
        impulse.Value().Get().Value()->SetSamples(Move(samples.Value()));
    }

    REQUIRE(preset.MakeValue(value, rig.objects, access));
    CHECK(value.kind == ReverbPresetKind::Convolution);
    CHECK(value.convolutionBlockFrames == 512);
    REQUIRE(value.impulse);
    CHECK(value.impulse->samples->ChannelCount() == 1);
    CHECK(ValidateReverbPresetValue(value));
    ReverbPresetValue odd = value;
    odd.convolutionBlockFrames = 100;
    CHECK(ValidateReverbPresetValue(odd).Error() == ErrorCode::InvalidArgument);
    ReverbPresetValue algorithmic = RoomPreset();
    algorithmic.impulse = value.impulse;
    CHECK(ValidateReverbPresetValue(algorithmic).Error() == ErrorCode::InvalidArgument);
}

// convolution 장치 리버브: 임펄스 IR이면 return이 send 복사라 출력은 direct + send(0.2)다. 같은
// IR의 volume 변화는 값 보간이고(새 효과 없음), 엔진 효과는 liveEffects에 들지 않는다.
TEST(EngineAudio_ReverbConvolutionDevice) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ImpulseResponseRef impulse = DeltaImpulse(fixture.allocator);
    REQUIRE(impulse);
    REQUIRE(fixture.audio->ActivateReverb(
        FirstTag, ConvolutionPreset(ConvolutionPresetKey, impulse), 0.0f, 1.0f, 0.0f));
    REQUIRE(Play(fixture).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.convolutionEffects == 1);
    CHECK(stats.liveEffects == 0);
    CHECK(stats.reverbWet == 1.0f);
    CHECK(Near(Peak(fixture), 2.0f * DirectLevel));

    // 같은 IR, volume 0.5: 새 효과 없이 wet만 내려간다.
    const uint64 rebuilds = stats.effectRebuilds;
    REQUIRE(fixture.audio->ActivateReverb(
        FirstTag, ConvolutionPreset(ConvolutionPresetKey, impulse), 0.0f, 0.5f, 0.0f));
    REQUIRE(fixture.Frames(StartFrames));
    stats = fixture.audio->ControlStats();
    CHECK(stats.reverbWet == 0.5f);
    CHECK(stats.convolutionEffects == 1);
    CHECK(stats.effectRebuilds == rebuilds);
    CHECK(Near(Peak(fixture), 1.5f * DirectLevel));
}

// 전환: 알고리즘 → convolution은 새 체인 교차 페이드(fade 동안 두 효과, 끝나면 옛 체인이 놓인다),
// IR이 바뀌어도 새 체인, convolution → 알고리즘이면 convolution 효과가 모두 놓인다.
TEST(EngineAudio_ReverbConvolutionSwitch) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->ActivateReverb(FirstTag, RoomPreset(), 0.0f, 1.0f, 0.0f));
    REQUIRE(Play(fixture).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().convolutionEffects == 0);

    const ImpulseResponseRef impulse = DeltaImpulse(fixture.allocator);
    REQUIRE(impulse);
    const uint64 transitions = fixture.audio->ControlStats().reverbTransitions;
    REQUIRE(fixture.audio->ActivateReverb(
        FirstTag, ConvolutionPreset(ConvolutionPresetKey, impulse), 0.0f, 1.0f, FadeSeconds));
    REQUIRE(fixture.Frames(2));
    AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.reverbTransitions == transitions + 1);
    CHECK(stats.convolutionEffects == 1);
    CHECK(stats.liveEffects == 0);
    // fade가 끝나면 return은 convolution뿐이다(direct + send 복사).
    REQUIRE(fixture.Frames(StartFrames * 10));
    CHECK(Near(Peak(fixture), 2.0f * DirectLevel));

    // 다른 IR 스냅숏(같은 표본)도 새 체인이다 — fade 동안 convolution 효과 둘, 뒤에 하나.
    const ImpulseResponseRef other = DeltaImpulse(fixture.allocator);
    REQUIRE(fixture.audio->ActivateReverb(
        FirstTag, ConvolutionPreset(OtherConvolutionPresetKey, other), 0.0f, 1.0f, FadeSeconds));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().convolutionEffects == 2);
    // 옛 효과는 믹서 채택 ACK 뒤 놓인다(liveEffects는 놓기 대기를 센다 — 그 뒤 0).
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& value) noexcept {
        return value.convolutionEffects == 1 && value.liveEffects == 0;
    }));

    // convolution → 알고리즘: convolution 효과가 모두 놓인다.
    REQUIRE(fixture.audio->ActivateReverb(FirstTag, RoomPreset(), 0.0f, 1.0f, FadeSeconds));
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& value) noexcept {
        return value.convolutionEffects == 0 && value.liveEffects == 0;
    }));
    CHECK(fixture.audio->ControlStats().reverbPresetKey == RoomPresetKey);
}

// 리버브 존: 알고리즘 영역 안에서 더 높은 priority의 convolution 영역이 생기면 체인 교차 페이드로
// convolution이 되고, 그 영역을 빼면 알고리즘으로 돌아간다(convolution 효과가 놓인다).
TEST(EngineAudio_ReverbZoneConvolutionSwitch) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    ReverbSettingsValue none;
    none.fadeSeconds = 0.0f;
    REQUIRE(fixture.audio->SetDefaultReverb(none));
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    auto box = VolumeShape::TryBox(Vec3d(), Quatd::Identity(), Vec3d(500.0, 500.0, 500.0));
    REQUIRE(box);
    ReverbZoneValue room;
    room.priority = 1.0f;
    room.preset = RoomPreset();
    room.reverbVolume = 0.5f;
    room.reverbFadeSeconds = FadeSeconds;
    REQUIRE(fixture.audio->RegisterReverbZone(scene, box.Value(), room));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().reverbPresetKey == RoomPresetKey);
    CHECK(fixture.audio->ControlStats().convolutionEffects == 0);

    const ImpulseResponseRef impulse = DeltaImpulse(fixture.allocator);
    REQUIRE(impulse);
    ReverbZoneValue hall = room;
    hall.priority = 2.0f;
    hall.preset = ConvolutionPreset(ConvolutionPresetKey, impulse);
    auto registered = fixture.audio->RegisterReverbZone(scene, box.Value(), hall);
    REQUIRE(registered);
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& value) noexcept {
        return value.reverbPresetKey == ConvolutionPresetKey && value.convolutionEffects == 1 &&
               value.liveEffects == 0;
    }));

    fixture.audio->UnregisterReverbZone(registered.Value());
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& value) noexcept {
        return value.reverbPresetKey == RoomPresetKey && value.convolutionEffects == 0 &&
               value.liveEffects == 0;
    }));
}

} // namespace audio_reverb_convolution_tests_file
