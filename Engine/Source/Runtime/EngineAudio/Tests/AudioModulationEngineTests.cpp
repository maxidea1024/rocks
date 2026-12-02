#include "AudioEngineTestSupport.h"

#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlGenerator.generated.h>
#include <AudioAssets/Modulation/ControlLfo.generated.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>

// AU10b3 제어 쪽 모듈레이션 시험이다(Docs/Design/AudioSystem 3.53.3·3.53.5·3.53.6절): Inline 제어 +
// Manual 렌더 + Null Manual로 믹스 attack이 묶음 dt(mix frame)마다 선형으로 버스 값을 옮기고,
// Deactivate가 IsControlMixActive를 바로 거짓으로 하고 release 뒤 칸이 사라지는지, 두 믹스 곱,
// duration 자동 끔과 통지, 전역 버스 값 set·clear(fade), Retain한 버스의 LFO 곱·생성기 bypass,
// 필터(address), 단계 갱신, patch 곡선, Solo·DeactivateAll, 새 serial 설정 교체, 진단 줄을 본다.
using namespace rocks;
namespace audio_modulation_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

// 묶음 하나의 dt(초)다(프레임마다 PumpFrames를 렌더한다).
constexpr double StepSeconds = static_cast<double>(PumpFrames) / TestRate;
constexpr float Tolerance = 1e-4f;

struct ModulationRig {
    explicit ModulationRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x4d4f44454e475431ull, 1}) {
    }

    template <class T>
    ObjectHandle Make() noexcept {
        auto made = objects.NewObject<T>(objects.OwnerAccess(), TypeIdOf<T>());
        return made ? made.Value().Handle() : ObjectHandle{};
    }

    template <class T>
    T* Get(ObjectHandle handle) noexcept {
        auto borrow = objects.Resolve<T>(objects.OwnerAccess(), handle);
        return borrow && borrow.Value().Get() ? borrow.Value().Get().Value() : nullptr;
    }

    ControlModulatorRef Ref(Allocator& allocator, ObjectHandle handle) noexcept {
        auto borrow = objects.Resolve<ControlModulator>(objects.OwnerAccess(), handle);
        if (!borrow || !borrow.Value().Get()) {
            return {};
        }

        auto made =
            borrow.Value().Get().Value()->MakeRef(allocator, objects, objects.OwnerAccess());
        return made ? made.Value() : ControlModulatorRef{};
    }

    // 버스 하나를 목표 value·attack·release로 옮기는 믹스다.
    ControlMixRef Mix(Allocator& allocator, ObjectHandle mix, Span<const ObjectHandle> buses,
                      float value, float attack, float release, float duration = -1.0f) noexcept {
        // 컨테이너·참조 변경 API는 owner의 Borrow를 쥔 채 부른다.
        auto borrow = objects.Resolve<ControlMix>(objects.OwnerAccess(), mix);
        if (!borrow || !borrow.Value().Get()) {
            return {};
        }

        ControlMix* asset = borrow.Value().Get().Value();

        const ObjectAccessContext& access = objects.OwnerAccess();
        (void)objects.ClearElements(access, mix, asset->stages);
        for (const ObjectHandle bus : buses) {
            auto index = objects.AddElement(access, mix, asset->stages);
            if (!index) {
                return {};
            }

            ControlMixStage& stage = asset->stages[index.Value()];
            (void)objects.SetElementReference(access, mix, asset->stages, index.Value(), stage.bus,
                                              bus);
            stage.value = value;
            stage.attackTime = attack;
            stage.releaseTime = release;
        }

        asset->duration = duration;
        auto made = asset->MakeRef(allocator, objects, access);
        return made ? made.Value() : ControlMixRef{};
    }

    TypeRegistry types;
    ModuleRegistration registration;
    bool registered = false;
    ObjectRegistry objects;
};

float ValueOr(AudioEngine& fixture, ObjectHandle handle, float missing = -1.0f) noexcept {
    const Optional<float> value = fixture.audio->ControlValue(AudioObjectKey(handle));
    return value ? value.Value() : missing;
}

} // namespace

// 믹스 attack(0.1 s → 0.5): 묶음마다 rate·dt만큼 선형으로 내려가 목표에 닿는다. Deactivate는
// IsControlMixActive를 바로 거짓으로 하고, release(0.1 s)로 기본값 1까지 오른 뒤 믹스가 사라져
// 버스 칸도 빠진다(조회 비어 있음).
TEST(EngineAudio_ModulationMixAttackRelease) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ObjectHandle mixHandle = rig.Make<ControlMix>();
    REQUIRE(!bus.IsNull() && !mixHandle.IsNull());
    const ObjectHandle buses[] = {bus};
    const ControlMixRef mix = rig.Mix(allocator, mixHandle, buses, 0.5f, 0.1f, 0.1f);
    REQUIRE(mix);
    REQUIRE(fixture.audio->ActivateControlMix(mix));
    CHECK(fixture.audio->IsControlMixActive(mix->key));
    float previous = -1.0f;
    float step = 0.0f;
    for (uint32 frame = 0; frame < MaxTestFrames && ValueOr(fixture, bus) != 0.5f; ++frame) {
        REQUIRE(fixture.Frame());
        const float value = ValueOr(fixture, bus);
        if (previous > 0.5f && value > 0.5f && previous < 1.0f) {
            step = previous - value;
        }

        previous = value;
    }

    CHECK(math::Abs(ValueOr(fixture, bus) - 0.5f) < Tolerance);
    // 선형: 한 묶음에 (1 − 0.5) / 0.1 × dt.
    CHECK(math::Abs(step - static_cast<float>(0.5 / 0.1 * StepSeconds)) < Tolerance);
    CHECK(fixture.audio->ControlStats().controlMixes == 1);

    REQUIRE(fixture.audio->DeactivateControlMix(mix->key));
    CHECK(!fixture.audio->IsControlMixActive(mix->key));
    for (uint32 frame = 0; frame < MaxTestFrames && ValueOr(fixture, bus) >= 0.0f; ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(ValueOr(fixture, bus) < 0.0f);
    CHECK(fixture.audio->ControlStats().controlMixes == 0);
    CHECK(fixture.audio->ControlStats().controlModulators == 0);
}

// 두 믹스가 한 버스에 곱으로 섞인다(attack 0 — 즉시). duration 믹스는 스스로 꺼지고 통지로
// IsControlMixActive가 거짓이 된다.
TEST(EngineAudio_ModulationTwoMixesAndDuration) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ObjectHandle first = rig.Make<ControlMix>();
    const ObjectHandle second = rig.Make<ControlMix>();
    const ObjectHandle buses[] = {bus};
    const ControlMixRef a = rig.Mix(allocator, first, buses, 0.5f, 0.0f, 0.0f);
    const ControlMixRef b = rig.Mix(allocator, second, buses, 0.5f, 0.0f, 0.0f, 0.05f);
    REQUIRE(a && b);
    REQUIRE(fixture.audio->ActivateControlMix(a));
    REQUIRE(fixture.audio->ActivateControlMix(b));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, bus) - 0.25f) < Tolerance);
    for (uint32 frame = 0; frame < MaxTestFrames && fixture.audio->IsControlMixActive(b->key);
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(!fixture.audio->IsControlMixActive(b->key));
    CHECK(fixture.audio->IsControlMixActive(a->key));
    REQUIRE(fixture.Frame());
    CHECK(math::Abs(ValueOr(fixture, bus) - 0.5f) < Tolerance);
}

// 전역 버스 값: 첫 호출 fade 0이면 바로, Clear는 준 fade(0)로 바로 기본값으로 가고 칸이 빠진다.
// Retain한 버스는 대상 없이 값을 읽는다.
TEST(EngineAudio_ModulationGlobalValueAndRetain) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ControlModulatorRef ref = rig.Ref(allocator, bus);
    REQUIRE(ref);
    REQUIRE(fixture.audio->SetGlobalControlBusValue(ref, 0.25f, 0.0f));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, bus) - 0.25f) < Tolerance);
    REQUIRE(fixture.audio->SetGlobalControlBusValue(ref, 0.75f, 0.0f));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, bus) - 0.75f) < Tolerance);
    REQUIRE(fixture.audio->ClearGlobalControlBusValue(ref->key, 0.0f));
    REQUIRE(fixture.Frames(3));
    CHECK(ValueOr(fixture, bus) < 0.0f);

    REQUIRE(fixture.audio->RetainControlModulator(ref));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, bus) - 1.0f) < Tolerance);
    REQUIRE(fixture.audio->ReleaseControlModulator(ref->key));
    REQUIRE(fixture.Frames(2));
    CHECK(ValueOr(fixture, bus) < 0.0f);
}

// 버스 생성기: UpSaw LFO가 버스 값에 곱해진다(묶음마다 위상 frequency·dt), bypass 생성기는 빠진다.
TEST(EngineAudio_ModulationBusGenerator) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ObjectHandle lfo = rig.Make<ControlLfo>();
    ControlLfo* lfoAsset = rig.Get<ControlLfo>(lfo);
    auto busBorrow = rig.objects.Resolve<ControlBus>(rig.objects.OwnerAccess(), bus);
    REQUIRE(lfoAsset != nullptr && busBorrow);
    ControlBus* busAsset = busBorrow.Value().Get().Value();
    lfoAsset->shape = LfoShape::UpSaw;
    lfoAsset->frequency = 1.0f;
    REQUIRE(rig.objects.AddReference(rig.objects.OwnerAccess(), bus, busAsset->generators, lfo));
    const ControlModulatorRef ref = rig.Ref(allocator, bus);
    REQUIRE(ref);
    REQUIRE(fixture.audio->RetainControlModulator(ref));
    REQUIRE(fixture.Frames(6));
    const float before = ValueOr(fixture, bus);
    REQUIRE(fixture.Frame());
    const float after = ValueOr(fixture, bus);
    CHECK(before >= 0.0f && before < 1.0f);
    CHECK(math::Abs((after - before) - static_cast<float>(StepSeconds)) < Tolerance);
    CHECK(ValueOr(fixture, lfo) == after);

    // bypass 생성기로 바꾼 새 설정(serial 큼)을 Retain하면 칸이 새 설정을 쓴다.
    lfoAsset->bypass = true;
    const ControlModulatorRef bypassed = rig.Ref(allocator, bus);
    REQUIRE(bypassed);
    REQUIRE(fixture.audio->RetainControlModulator(bypassed));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, bus) - 1.0f) < Tolerance);
}

// 필터(address)·단계 갱신·patch 곡선·Solo·DeactivateAll.
TEST(EngineAudio_ModulationFilterStagesPatchSolo) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ObjectHandle music = rig.Make<ControlBus>();
    const ObjectHandle sfx = rig.Make<ControlBus>();
    const ObjectHandle mixHandle = rig.Make<ControlMix>();
    const ObjectHandle otherHandle = rig.Make<ControlMix>();
    const ObjectHandle patch = rig.Make<ControlPatch>();
    REQUIRE(rig.Get<ControlBus>(music)->address.TryAssign(StringView("MusicBus")));
    REQUIRE(rig.Get<ControlBus>(sfx)->address.TryAssign(StringView("SfxBus")));
    const ObjectHandle both[] = {music, sfx};
    const ControlMixRef mix = rig.Mix(allocator, mixHandle, both, 1.0f, 0.0f, 0.0f);
    REQUIRE(mix);
    REQUIRE(fixture.audio->ActivateControlMix(mix));
    REQUIRE(fixture.Frames(2));
    ControlMixFilter filter;
    filter.address = StringView("Mus*");
    REQUIRE(fixture.audio->SetControlMixByFilter(mix->key, filter, 0.2f, 0.0f));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, music) - 0.2f) < Tolerance);
    CHECK(math::Abs(ValueOr(fixture, sfx) - 1.0f) < Tolerance);
    filter.address = StringView("Mus");
    REQUIRE(fixture.audio->SetControlMixByFilter(mix->key, filter, 0.9f, 0.0f));
    filter.address = StringView("[ab");
    CHECK(fixture.audio->SetControlMixByFilter(mix->key, filter, 0.9f, 0.0f).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, music) - 0.2f) < Tolerance);

    ControlMixStageValue stage;
    stage.bus = rig.Ref(allocator, sfx);
    stage.value = 0.4f;
    stage.attackSeconds = 0.0f;
    stage.releaseSeconds = 0.0f;
    REQUIRE(fixture.audio->SetControlMixStages(mix->key,
                                               Span<const ControlMixStageValue>(&stage, 1), 0.0f));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, sfx) - 0.4f) < Tolerance);

    // patch(bypass 끔): 기본 1 × LinearInverse(music 0.2) = 0.8.
    auto patchBorrow = rig.objects.Resolve<ControlPatch>(rig.objects.OwnerAccess(), patch);
    REQUIRE(patchBorrow);
    ControlPatch* patchAsset = patchBorrow.Value().Get().Value();
    patchAsset->bypass = false;
    auto input = rig.objects.AddElement(rig.objects.OwnerAccess(), patch, patchAsset->inputs);
    REQUIRE(input);
    REQUIRE(rig.objects.SetElementReference(rig.objects.OwnerAccess(), patch, patchAsset->inputs,
                                            input.Value(), patchAsset->inputs[input.Value()].bus,
                                            music));
    patchAsset->inputs[input.Value()].curve = ControlCurveType::LinearInverse;
    const ControlModulatorRef patchRef = rig.Ref(allocator, patch);
    REQUIRE(patchRef);
    REQUIRE(fixture.audio->RetainControlModulator(patchRef));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, patch) - 0.8f) < Tolerance);

    // Solo: 다른 믹스를 켜면 첫 믹스가 꺼진다.
    const ObjectHandle onlySfx[] = {sfx};
    const ControlMixRef other = rig.Mix(allocator, otherHandle, onlySfx, 0.1f, 0.0f, 0.0f);
    REQUIRE(other);
    REQUIRE(fixture.audio->SoloControlMix(other));
    CHECK(!fixture.audio->IsControlMixActive(mix->key));
    CHECK(fixture.audio->IsControlMixActive(other->key));
    REQUIRE(fixture.Frames(3));
    CHECK(math::Abs(ValueOr(fixture, sfx) - 0.1f) < Tolerance);
    REQUIRE(fixture.audio->DeactivateAllControlMixes());
    CHECK(!fixture.audio->IsControlMixActive(other->key));
    REQUIRE(fixture.Frames(3));
    CHECK(fixture.audio->ControlStats().controlMixes == 0);

    StringBuilder<> text(fixture.allocator);
    REQUIRE(fixture.audio->DescribeModulation(text));
    CHECK(text.View().Find(StringView("kind=patch"), StringComparison::CaseSensitive) != IndexNone);
    StringBuilder<> stats(fixture.allocator);
    REQUIRE(fixture.audio->DescribeStats(stats));
    CHECK(stats.View().Find(StringView("audio modulation modulators="),
                            StringComparison::CaseSensitive) != IndexNone);
}

} // namespace audio_modulation_engine_tests_file
