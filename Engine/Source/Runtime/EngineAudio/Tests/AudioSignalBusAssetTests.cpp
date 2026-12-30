#include "AudioEngineTestSupport.h"

#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/Modulation/ControlEnvelopeFollower.generated.h>
#include <AudioAssets/Modulation/ControlGenerator.generated.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/SignalBus/SignalBus.generated.h>
#include <AudioAssets/SignalBus/SignalBusSend.generated.h>
#include <AudioAssets/SignalBus/SignalBusSound.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundSource.generated.h>
#include <Core/Module/ModuleEntry.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>

// AU10c2 신호 버스 에셋 시험이다(Docs/Design/AudioSystem 3.54.2절): SignalBus 스냅숏(키·채널),
// SignalBusSound 원본(자동 버스 키·busChannels, 지정 버스, duration 0 = loop, pitch 끔), send 세
// 지점 평탄화(대상 둘·빈 칸 건너뛰기·끔), 상한, envelope follower 스냅숏.
using namespace rocks;
namespace audio_signal_bus_asset_tests_file {

using namespace rocks::engine_audio_test;

namespace {

struct SignalRig {
    explicit SignalRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x5349474e41424731ull, 1}) {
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

} // namespace

// SignalBus·SignalBusSound 원본: 채널 수, 자동 버스(이 객체 키·busChannels), 지정 버스, loop, pitch
// 끔.
TEST(EngineAudio_SignalBusAssets) {
    SystemAllocator allocator;
    SignalRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle bus = rig.Make<SignalBus>();
    const ObjectHandle sound = rig.Make<SignalBusSound>();
    REQUIRE(!bus.IsNull() && !sound.IsNull());
    auto busBorrow = rig.objects.Resolve<SignalBus>(access, bus);
    auto soundBorrow = rig.objects.Resolve<SignalBusSound>(access, sound);
    REQUIRE(busBorrow && soundBorrow);
    SignalBus& busAsset = *busBorrow.Value().Get().Value();
    SignalBusSound& soundAsset = *soundBorrow.Value().Get().Value();
    busAsset.channels = SignalBusChannels::FivePointOne;
    auto ref = busAsset.MakeRef(allocator, rig.objects, access);
    REQUIRE(ref);
    CHECK(ref.Value()->bus.key == AudioObjectKey(bus) && ref.Value()->bus.channels == 6);

    soundAsset.busChannels = SignalBusSoundChannels::Stereo;
    soundAsset.pitch = 2.0f;
    auto automatic = soundAsset.MakePlayable(allocator, rig.objects, access);
    REQUIRE(automatic);
    const SoundPlayable& playable = *automatic.Value().Get();
    CHECK(playable.signalSource && playable.looping && !playable.pcm && !playable.stream);
    CHECK(playable.signalBus.key == AudioObjectKey(sound) && playable.signalBus.channels == 2);
    CHECK(playable.signalChannels == 2 && playable.ChannelCount() == 2);
    CHECK(playable.pitch == 1.0f);
    CHECK(playable.modulation[audio::ControlDestination::Pitch].routing ==
          ModulationRouting::Disable);

    REQUIRE(rig.objects.SetReference(access, sound, soundAsset.signalBus, bus));
    soundAsset.duration = 1.5f;
    auto bound = soundAsset.MakePlayable(allocator, rig.objects, access);
    REQUIRE(bound);
    CHECK(bound.Value().Get()->signalBus.key == AudioObjectKey(bus));
    CHECK(bound.Value().Get()->signalBus.channels == 6);
    CHECK(!bound.Value().Get()->looping && bound.Value().Get()->signalDuration == 1.5f);
    soundAsset.duration = -1.0f;
    CHECK(soundAsset.MakePlayable(allocator, rig.objects, access).Error() ==
          ErrorCode::InvalidArgument);
}

// send 평탄화: 대상 둘(버스 + 사운드 자동 버스)이면 값 둘, 빈 칸은 건너뜀, 지점은 목록별, 끔 표지,
// 합이 MaxSoundSignalBusSends를 넘으면 CapacityExceeded.
TEST(EngineAudio_SignalBusSendAssets) {
    SystemAllocator allocator;
    SignalRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle clip = rig.Make<SoundClip>();
    const ObjectHandle bus = rig.Make<SignalBus>();
    const ObjectHandle target = rig.Make<SignalBusSound>();
    REQUIRE(!clip.IsNull() && !bus.IsNull() && !target.IsNull());
    auto clipBorrow = rig.objects.Resolve<SoundClip>(access, clip);
    REQUIRE(clipBorrow);
    SoundClip& sound = *clipBorrow.Value().Get().Value();
    REQUIRE(sound.SetPcm(MakeConstantPcm(allocator, 0.1f, 64)));
    auto both = rig.objects.AddElement(access, clip, sound.signalBusSends);
    auto empty = rig.objects.AddElement(access, clip, sound.preEffectSignalBusSends);
    auto late = rig.objects.AddElement(access, clip, sound.postAttenuationSignalBusSends);
    REQUIRE(both && empty && late);
    REQUIRE(rig.objects.SetElementReference(access, clip, sound.signalBusSends, both.Value(),
                                            sound.signalBusSends[both.Value()].signalBus, bus));
    REQUIRE(rig.objects.SetElementReference(access, clip, sound.signalBusSends, both.Value(),
                                            sound.signalBusSends[both.Value()].sound, target));
    REQUIRE(rig.objects.SetElementReference(
        access, clip, sound.postAttenuationSignalBusSends, late.Value(),
        sound.postAttenuationSignalBusSends[late.Value()].signalBus, bus));
    sound.signalBusSends[both.Value()].level = 0.5f;
    sound.enableSignalBusSends = false;
    auto made = sound.MakePlayable(allocator, rig.objects, access);
    REQUIRE(made);
    const SoundPlayable& playable = *made.Value().Get();
    CHECK(!playable.enableSignalBusSends);
    REQUIRE(playable.signalBusSendCount == 3);
    CHECK(playable.signalBusSends[0].stage == audio::AudioSignalStage::PostEffect);
    CHECK(playable.signalBusSends[0].bus.key == AudioObjectKey(bus));
    CHECK(playable.signalBusSends[1].bus.key == AudioObjectKey(target) &&
          playable.signalBusSends[1].bus.channels == 1);
    CHECK(playable.signalBusSends[1].level == 0.5f);
    CHECK(playable.signalBusSends[2].stage == audio::AudioSignalStage::PostAttenuation);
    CHECK(EvaluateSignalBusSendLevel(playable.signalBusSends[0], 0.0f) == 0.5f);

    for (uint32 index = 0; index < MaxSoundSignalBusSends; ++index) {
        auto extra = rig.objects.AddElement(access, clip, sound.preEffectSignalBusSends);
        REQUIRE(extra);
        REQUIRE(rig.objects.SetElementReference(
            access, clip, sound.preEffectSignalBusSends, extra.Value(),
            sound.preEffectSignalBusSends[extra.Value()].signalBus, bus));
    }

    CHECK(sound.MakePlayable(allocator, rig.objects, access).Error() ==
          ErrorCode::CapacityExceeded);
}

// envelope follower 스냅숏: 버스 키·채널, gain·attack·release·invert, 버스에 생성기로 들어감, 범위
// 밖.
TEST(EngineAudio_EnvelopeFollowerAsset) {
    SystemAllocator allocator;
    SignalRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle bus = rig.Make<SignalBus>();
    const ObjectHandle follower = rig.Make<ControlEnvelopeFollower>();
    REQUIRE(!bus.IsNull() && !follower.IsNull());
    auto borrow = rig.objects.Resolve<ControlEnvelopeFollower>(access, follower);
    REQUIRE(borrow);
    ControlEnvelopeFollower& asset = *borrow.Value().Get().Value();
    REQUIRE(rig.objects.SetReference(access, follower, asset.signalBus, bus));
    asset.gain = 2.0f;
    asset.invert = true;
    auto made = asset.MakeRef(allocator, rig.objects, access);
    REQUIRE(made);
    const ControlModulatorData& data = *made.Value().Get();
    CHECK(data.kind == ControlModulatorKind::EnvelopeFollower);
    CHECK(data.follower.bus.key == AudioObjectKey(bus) && data.follower.bus.channels == 1);
    CHECK(data.follower.gain == 2.0f && data.follower.invert);
    CHECK(data.follower.attackSeconds == 0.010f && data.follower.releaseSeconds == 0.100f);
    asset.attackTime = 0.0f;
    CHECK(asset.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
}

} // namespace audio_signal_bus_asset_tests_file
