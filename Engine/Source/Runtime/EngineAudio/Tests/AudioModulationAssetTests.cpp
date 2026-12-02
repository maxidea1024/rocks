#include "AudioEngineTestSupport.h"

#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlGenerator.generated.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/MixBus.generated.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.generated.h>
#include <AudioAssets/Modulation/ControlBipolarParameter.generated.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlHighPassParameter.generated.h>
#include <AudioAssets/Modulation/ControlLfo.generated.h>
#include <AudioAssets/Modulation/ControlLowPassParameter.generated.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.generated.h>
#include <AudioAssets/SoundCategory.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <Core/Module/ModuleEntry.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>

// AU10b2 모듈레이션 에셋 시험이다(Docs/Design/AudioSystem 3.53.2절): 매개변수 하위 클래스 기본값과
// 값, 버스 스냅숏(매개변수 키·address·생성기 평탄화·빈 칸 건너뛰기·상한), LFO·AD 범위 검사, patch
// (기본 bypass·입력 평탄화·Custom 곡선·빈 버스 입력 건너뛰기), 믹스(단계·같은 버스 거부·빈 버스·
// 상한), 사운드·분류·출력 버스의 대상 평탄화(routing·합집합·잎만), 생성 번호.
using namespace rocks;
namespace audio_modulation_asset_tests_file {

using namespace rocks::engine_audio_test;

namespace {

struct ModulationRig {
    explicit ModulationRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x4d4f44554c415431ull, 1}) {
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

// 매개변수 하위 클래스: 생성자 기본값(HighPass 0, Bipolar 0.5)과 Values 종류·범위.
TEST(EngineAudio_ModulationParameterAssets) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle base = rig.Make<ControlParameter>();
    const ObjectHandle high = rig.Make<ControlHighPassParameter>();
    const ObjectHandle bipolar = rig.Make<ControlBipolarParameter>();
    const ObjectHandle volume = rig.Make<ControlVolumeParameter>();
    const ObjectHandle frequency = rig.Make<ControlFrequencyParameter>();
    REQUIRE(!base.IsNull() && !high.IsNull() && !bipolar.IsNull() && !volume.IsNull() &&
            !frequency.IsNull());
    auto baseBorrow = rig.objects.Resolve<ControlParameter>(access, base);
    auto highBorrow = rig.objects.Resolve<ControlParameter>(access, high);
    auto bipolarBorrow = rig.objects.Resolve<ControlBipolarParameter>(access, bipolar);
    auto volumeBorrow = rig.objects.Resolve<ControlVolumeParameter>(access, volume);
    auto frequencyBorrow = rig.objects.Resolve<ControlFrequencyParameter>(access, frequency);
    REQUIRE(baseBorrow && highBorrow && bipolarBorrow && volumeBorrow && frequencyBorrow);
    const audio::ControlParameterValues linear = baseBorrow.Value().Get().Value()->Values();
    CHECK(linear.kind == audio::ControlParameterKind::Linear && linear.defaultNormalized == 1.0f);
    const audio::ControlParameterValues highValues = highBorrow.Value().Get().Value()->Values();
    CHECK(highValues.kind == audio::ControlParameterKind::HighPass &&
          highValues.defaultNormalized == 0.0f);
    ControlBipolarParameter& bipolarAsset = *bipolarBorrow.Value().Get().Value();
    CHECK(bipolarAsset.defaultNormalized == 0.5f);
    bipolarAsset.unitRange = 24.0f;
    CHECK(bipolarAsset.Values().unitRange == 24.0f);
    ControlVolumeParameter& volumeAsset = *volumeBorrow.Value().Get().Value();
    volumeAsset.minVolumeDb = -60.0f;
    volumeAsset.clampToNormalizedRange = false;
    const audio::ControlParameterValues volumeValues = volumeAsset.Values();
    CHECK(volumeValues.kind == audio::ControlParameterKind::Volume &&
          volumeValues.minVolumeDb == -60.0f && !volumeValues.clampToNormalizedRange);
    ControlFrequencyParameter& frequencyAsset = *frequencyBorrow.Value().Get().Value();
    CHECK(frequencyAsset.unitMin == 20.0f && frequencyAsset.unitMax == 20000.0f);
}

// 버스: 매개변수 값·키, 직접 address, 생성기(LFO·AD) 평탄화와 빈 칸 건너뛰기, 잘못된 address·LFO
// 범위 밖 InvalidArgument, 생성기 9개 CapacityExceeded, 생성 번호 증가.
TEST(EngineAudio_ModulationBusAssets) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ObjectHandle parameter = rig.Make<ControlLowPassParameter>();
    const ObjectHandle lfo = rig.Make<ControlLfo>();
    const ObjectHandle ad = rig.Make<ControlAdEnvelope>();
    REQUIRE(!bus.IsNull() && !parameter.IsNull() && !lfo.IsNull() && !ad.IsNull());
    auto busBorrow = rig.objects.Resolve<ControlBus>(access, bus);
    REQUIRE(busBorrow);
    ControlBus& busAsset = *busBorrow.Value().Get().Value();
    REQUIRE(rig.objects.SetReference(access, bus, busAsset.parameter, parameter));
    REQUIRE(busAsset.address.TryAssign(StringView("MusicBus")));
    REQUIRE(rig.objects.AddReference(access, bus, busAsset.generators, lfo));
    REQUIRE(rig.objects.AddReference(access, bus, busAsset.generators, ObjectHandle{}));
    REQUIRE(rig.objects.AddReference(access, bus, busAsset.generators, ad));
    auto made = busAsset.MakeRef(allocator, rig.objects, access);
    REQUIRE(made);
    const ControlModulatorData& data = *made.Value().Get();
    CHECK(data.key == AudioObjectKey(bus) && data.kind == ControlModulatorKind::Bus);
    CHECK(data.parameter.kind == audio::ControlParameterKind::LowPass);
    CHECK(data.parameterKey == AudioObjectKey(parameter));
    CHECK(data.Address() == StringView("MusicBus"));
    REQUIRE(data.generatorCount == 2);
    CHECK(data.generators[0]->kind == ControlModulatorKind::Lfo);
    CHECK(data.generators[1]->kind == ControlModulatorKind::AdEnvelope);
    auto again = busAsset.MakeRef(allocator, rig.objects, access);
    REQUIRE(again);
    CHECK(again.Value()->serial > data.serial);

    REQUIRE(busAsset.address.TryAssign(StringView("Music/Bus")));
    CHECK(busAsset.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
    REQUIRE(busAsset.address.TryAssign(StringView("Mus*")));
    CHECK(busAsset.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
    REQUIRE(busAsset.address.TryAssign(StringView("")));
    {
        auto lfoBorrow = rig.objects.Resolve<ControlLfo>(access, lfo);
        REQUIRE(lfoBorrow);
        lfoBorrow.Value().Get().Value()->frequency = 30.0f;
    }

    CHECK(busAsset.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
    {
        auto lfoBorrow = rig.objects.Resolve<ControlLfo>(access, lfo);
        REQUIRE(lfoBorrow);
        lfoBorrow.Value().Get().Value()->frequency = 1.0f;
    }

    for (uint32 index = 0; index < MaxControlBusGenerators; ++index) {
        REQUIRE(rig.objects.AddReference(access, bus, busAsset.generators, lfo));
    }

    CHECK(busAsset.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::CapacityExceeded);
}

// patch: 기본 bypass true(UE), 입력 평탄화(Custom 곡선 사본), 빈 버스 입력은 건너뛴다, scalar 범위
// 밖 InvalidArgument.
TEST(EngineAudio_ModulationPatchAssets) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle patch = rig.Make<ControlPatch>();
    const ObjectHandle bus = rig.Make<ControlBus>();
    REQUIRE(!patch.IsNull() && !bus.IsNull());
    auto patchBorrow = rig.objects.Resolve<ControlPatch>(access, patch);
    REQUIRE(patchBorrow);
    ControlPatch& patchAsset = *patchBorrow.Value().Get().Value();
    CHECK(patchAsset.bypass);
    auto first = rig.objects.AddElement(access, patch, patchAsset.inputs);
    auto second = rig.objects.AddElement(access, patch, patchAsset.inputs);
    auto third = rig.objects.AddElement(access, patch, patchAsset.inputs);
    REQUIRE(first && second && third);
    REQUIRE(rig.objects.SetElementReference(access, patch, patchAsset.inputs, first.Value(),
                                            patchAsset.inputs[first.Value()].bus, bus));
    REQUIRE(rig.objects.SetElementReference(access, patch, patchAsset.inputs, third.Value(),
                                            patchAsset.inputs[third.Value()].bus, bus));
    patchAsset.inputs[first.Value()].curve = ControlCurveType::Exp;
    patchAsset.inputs[third.Value()].curve = ControlCurveType::Custom;
    auto made = patchAsset.MakeRef(allocator, rig.objects, access);
    REQUIRE(made);
    const ControlModulatorData& data = *made.Value().Get();
    CHECK(data.kind == ControlModulatorKind::Patch && data.bypass);
    REQUIRE(data.inputCount == 2);
    CHECK(data.inputs[0].curve == audio::ControlCurveKind::Exp && !data.inputs[0].custom);
    CHECK(data.inputs[1].curve == audio::ControlCurveKind::Custom && data.inputs[1].custom);
    CHECK(data.inputs[0].bus->key == AudioObjectKey(bus));
    patchAsset.inputs[first.Value()].scalar = 20.0f;
    CHECK(patchAsset.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
}

// 믹스: 단계 평탄화, 같은 버스 둘 InvalidArgument, 빈 버스 단계 건너뛰기, 단계 33개
// CapacityExceeded.
TEST(EngineAudio_ModulationMixAssets) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle mix = rig.Make<ControlMix>();
    const ObjectHandle busA = rig.Make<ControlBus>();
    const ObjectHandle busB = rig.Make<ControlBus>();
    REQUIRE(!mix.IsNull() && !busA.IsNull() && !busB.IsNull());
    auto mixBorrow = rig.objects.Resolve<ControlMix>(access, mix);
    REQUIRE(mixBorrow);
    ControlMix& mixAsset = *mixBorrow.Value().Get().Value();
    mixAsset.duration = 2.0f;
    mixAsset.retriggerOnActivation = true;
    auto first = rig.objects.AddElement(access, mix, mixAsset.stages);
    auto second = rig.objects.AddElement(access, mix, mixAsset.stages);
    REQUIRE(first && second);
    REQUIRE(rig.objects.SetElementReference(access, mix, mixAsset.stages, first.Value(),
                                            mixAsset.stages[first.Value()].bus, busA));
    REQUIRE(rig.objects.SetElementReference(access, mix, mixAsset.stages, second.Value(),
                                            mixAsset.stages[second.Value()].bus, busB));
    mixAsset.stages[first.Value()].value = 0.25f;
    mixAsset.stages[first.Value()].attackTime = 0.5f;
    auto made = mixAsset.MakeRef(allocator, rig.objects, access);
    REQUIRE(made);
    const ControlMixData& data = *made.Value().Get();
    CHECK(data.key == AudioObjectKey(mix) && data.durationSeconds == 2.0f &&
          data.retriggerOnActivation);
    REQUIRE(data.stageCount == 2);
    CHECK(data.stages[0].bus->key == AudioObjectKey(busA) && data.stages[0].value == 0.25f &&
          data.stages[0].attackSeconds == 0.5f);
    REQUIRE(rig.objects.SetElementReference(access, mix, mixAsset.stages, second.Value(),
                                            mixAsset.stages[second.Value()].bus, busA));
    CHECK(mixAsset.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
    REQUIRE(rig.objects.SetElementReference(access, mix, mixAsset.stages, second.Value(),
                                            mixAsset.stages[second.Value()].bus, ObjectHandle{}));
    {
        // 빈 버스 단계는 Warning과 함께 건너뛴다(UE).
        auto skipped = mixAsset.MakeRef(allocator, rig.objects, access);
        REQUIRE(skipped);
        CHECK(skipped.Value()->stageCount == 1);
    }

    REQUIRE(rig.objects.SetElementReference(access, mix, mixAsset.stages, second.Value(),
                                            mixAsset.stages[second.Value()].bus, busB));
    for (uint32 index = 2; index <= MaxControlMixStages; ++index) {
        REQUIRE(rig.objects.AddElement(access, mix, mixAsset.stages));
    }

    CHECK(mixAsset.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::CapacityExceeded);
}

// 대상 평탄화: 사운드(routing·값·합집합 — 같은 모듈레이터 두 번은 한 번), 분류(잎만, routing
// Inherit), 출력 버스 세 목록.
TEST(EngineAudio_ModulationDestinationAssets) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle clip = rig.Make<SoundClip>();
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ObjectHandle lfo = rig.Make<ControlLfo>();
    const ObjectHandle leaf = rig.Make<SoundCategory>();
    const ObjectHandle root = rig.Make<SoundCategory>();
    const ObjectHandle mixBus = rig.Make<MixBus>();
    REQUIRE(!clip.IsNull() && !bus.IsNull() && !lfo.IsNull() && !leaf.IsNull() && !root.IsNull() &&
            !mixBus.IsNull());
    {
        auto clipBorrow = rig.objects.Resolve<SoundClip>(access, clip);
        REQUIRE(clipBorrow);
        SoundClip& sound = *clipBorrow.Value().Get().Value();
        REQUIRE(sound.SetPcm(MakeConstantPcm(allocator, 0.1f, 64)));
        REQUIRE(rig.objects.AddReference(access, clip, sound.modulation.volume.modulators, bus));
        REQUIRE(rig.objects.AddReference(access, clip, sound.modulation.volume.modulators, bus));
        REQUIRE(rig.objects.AddReference(access, clip, sound.modulation.pitch.modulators, lfo));
        sound.modulation.volume.value = -6.0f;
        sound.modulation.volumeRouting = ModulationRouting::Union;
        sound.modulation.lowPassRouting = ModulationRouting::Disable;
        auto playable = sound.MakePlayable(allocator, rig.objects, access);
        REQUIRE(playable);
        const SoundModulationValue& value = playable.Value().Get()->modulation;
        const SoundModulationDestinationValue& volume = value[audio::ControlDestination::Volume];
        CHECK(volume.value == -6.0f && volume.routing == ModulationRouting::Union);
        REQUIRE(volume.modulators.count == 1);
        CHECK(volume.modulators.items[0]->key == AudioObjectKey(bus));
        CHECK(value[audio::ControlDestination::Pitch].modulators.count == 1);
        CHECK(value[audio::ControlDestination::LowPass].routing == ModulationRouting::Disable);
        CHECK(value[audio::ControlDestination::LowPass].value == 20000.0f);
        CHECK(value[audio::ControlDestination::HighPass].value == 20.0f);
        CHECK(value.HasModulators());
    }

    {
        auto leafBorrow = rig.objects.Resolve<SoundCategory>(access, leaf);
        auto rootBorrow = rig.objects.Resolve<SoundCategory>(access, root);
        REQUIRE(leafBorrow && rootBorrow);
        SoundCategory& leafAsset = *leafBorrow.Value().Get().Value();
        SoundCategory& rootAsset = *rootBorrow.Value().Get().Value();
        REQUIRE(rig.objects.SetReference(access, leaf, leafAsset.parent, root));
        REQUIRE(
            rig.objects.AddReference(access, leaf, leafAsset.modulation.highPass.modulators, bus));
        REQUIRE(
            rig.objects.AddReference(access, root, rootAsset.modulation.volume.modulators, bus));
        leafAsset.modulation.highPass.value = 100.0f;
        auto chain = leafAsset.MakeChain(allocator, rig.objects, access);
        REQUIRE(chain);
        const SoundCategoryChain& value = *chain.Value().Get();
        REQUIRE(value.depth == 2);
        CHECK(value.links[0].modulation[audio::ControlDestination::HighPass].value == 100.0f);
        CHECK(value.links[0].modulation[audio::ControlDestination::HighPass].modulators.count == 1);
        CHECK(value.links[0].modulation[audio::ControlDestination::Volume].modulators.count == 0);
        CHECK(!value.links[1].modulation.HasModulators());
    }

    {
        auto busBorrow = rig.objects.Resolve<MixBus>(access, mixBus);
        REQUIRE(busBorrow);
        MixBus& busAsset = *busBorrow.Value().Get().Value();
        REQUIRE(rig.objects.AddReference(access, mixBus, busAsset.wetLevelModulators, lfo));
        REQUIRE(rig.objects.AddReference(access, mixBus, busAsset.outputVolumeModulators, bus));
        auto ref = busAsset.MakeRef(allocator, rig.objects, access);
        REQUIRE(ref);
        const MixBusLinkValue& link = ref.Value()->links[0];
        CHECK(link.outputVolumeModulators.count == 1 && link.wetLevelModulators.count == 1 &&
              link.dryLevelModulators.count == 0);
        CHECK(link.wetLevelModulators.items[0]->kind == ControlModulatorKind::Lfo);
    }
}

} // namespace audio_modulation_asset_tests_file
