#include "../Private/AudioModulationTypes.h"
#include "AudioEngineTestSupport.h"

#include <AudioAssets/AudioAssetsTypes.h>
#include <Base/InitializerList.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.generated.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlGenerator.generated.h>
#include <AudioAssets/Modulation/ControlLfo.generated.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioInspection.h>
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

// 키만 다른 기본 버스 스냅숏이다(에셋 없이 — 키 0은 잘못된 값이다).
ControlModulatorRef MakeKeyOnlyBus(Allocator& allocator, uint64 key) noexcept {
    auto made = SharedPtr<ControlModulatorData>::TryMake(allocator);
    if (!made) {
        return {};
    }

    made.Value()->key = key;
    made.Value()->serial = NextControlModulationSerial();
    made.Value()->parameter = audio::DefaultControlParameter(audio::ControlParameterKind::Linear);
    return ControlModulatorRef(Move(made.Value()));
}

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

// 리뷰 반영: duration으로 해제 중인 믹스를 Solo로 되살린 뒤 다시 스스로 끝나면 IsControlMixActive가
// 거짓이 된다(활성화 번호 일치). 해제 중 믹스는 UpdateControlMix가 무시한다. 매개변수 없는 버스는
// 클래스 필터에 맞지 않는다. 한 생성기를 두 버스가 공유해도 갱신당 한 번 진행한다.
TEST(EngineAudio_ModulationReviewEdges) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ObjectHandle mixHandle = rig.Make<ControlMix>();
    const ObjectHandle buses[] = {bus};
    // release 0.3 s라 해제가 여러 묶음 이어진다.
    const ControlMixRef mix = rig.Mix(allocator, mixHandle, buses, 0.0f, 0.0f, 0.3f, 0.02f);
    REQUIRE(mix);
    REQUIRE(fixture.audio->ActivateControlMix(mix));
    // duration이 지나 release가 시작될 때까지 돈다(아직 끝 통지 전 — 게임 표는 참).
    for (uint32 frame = 0; frame < MaxTestFrames && ValueOr(fixture, bus) <= 0.0f; ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(fixture.audio->IsControlMixActive(mix->key));
    const float releasing = ValueOr(fixture, bus);
    CHECK(releasing > 0.0f && releasing < 1.0f);
    REQUIRE(fixture.audio->UpdateControlMix(mix, 0.0f));
    REQUIRE(fixture.Frames(2));
    CHECK(ValueOr(fixture, bus) > releasing);
    REQUIRE(fixture.audio->SoloControlMix(mix));
    for (uint32 frame = 0; frame < MaxTestFrames && fixture.audio->IsControlMixActive(mix->key);
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(!fixture.audio->IsControlMixActive(mix->key));

    // 매개변수 없는 버스는 Linear 클래스 필터에 맞지 않는다.
    const ControlMixRef steady = rig.Mix(allocator, mixHandle, buses, 1.0f, 0.0f, 0.0f);
    REQUIRE(steady);
    REQUIRE(fixture.audio->ActivateControlMix(steady));
    REQUIRE(fixture.Frames(2));
    ControlMixFilter filter;
    filter.parameterKind = audio::ControlParameterKind::Linear;
    REQUIRE(fixture.audio->SetControlMixByFilter(steady->key, filter, 0.3f, 0.0f));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, bus) - 1.0f) < Tolerance);

    // 한 LFO를 두 버스가 공유: 갱신당 한 번 진행(두 버스 값이 같고 한 묶음 증가가 dt).
    const ObjectHandle lfo = rig.Make<ControlLfo>();
    const ObjectHandle first = rig.Make<ControlBus>();
    const ObjectHandle second = rig.Make<ControlBus>();
    ControlLfo* lfoAsset = rig.Get<ControlLfo>(lfo);
    REQUIRE(lfoAsset != nullptr);
    lfoAsset->shape = LfoShape::UpSaw;
    for (const ObjectHandle owner : {first, second}) {
        auto borrow = rig.objects.Resolve<ControlBus>(rig.objects.OwnerAccess(), owner);
        REQUIRE(borrow);
        REQUIRE(rig.objects.AddReference(rig.objects.OwnerAccess(), owner,
                                         borrow.Value().Get().Value()->generators, lfo));
    }

    REQUIRE(fixture.audio->RetainControlModulator(rig.Ref(allocator, first)));
    REQUIRE(fixture.audio->RetainControlModulator(rig.Ref(allocator, second)));
    REQUIRE(fixture.Frames(4));
    const float before = ValueOr(fixture, first);
    REQUIRE(fixture.Frame());
    CHECK(ValueOr(fixture, first) == ValueOr(fixture, second));
    CHECK(math::Abs((ValueOr(fixture, first) - before) - static_cast<float>(StepSeconds)) <
          Tolerance);
}

// 도는 모듈레이터를 고친다(3.60c.4절): LFO는 위상을 이은 채 새 주파수로, 믹스가 옮긴 버스는 값을
// 이은 채, patch는 새 곡선으로 간다. 쓰지 않는 키와 더 옛 스냅숏은 아무 일도 없다.
TEST(EngineAudio_ModulationUpdateModulator) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ObjectHandle lfo = rig.Make<ControlLfo>();
    ControlLfo* lfoAsset = rig.Get<ControlLfo>(lfo);
    REQUIRE(lfoAsset != nullptr);
    lfoAsset->shape = LfoShape::UpSaw;
    lfoAsset->frequency = 1.0f;
    const ControlModulatorRef slow = rig.Ref(allocator, lfo);
    REQUIRE(slow);

    // 쓰지 않는 키: 칸이 생기지 않는다.
    REQUIRE(fixture.audio->UpdateControlModulator(slow));
    REQUIRE(fixture.Frames(2));
    CHECK(ValueOr(fixture, lfo) < 0.0f);
    CHECK(fixture.audio->ControlStats().controlModulators == 0);

    REQUIRE(fixture.audio->RetainControlModulator(slow));
    REQUIRE(fixture.Frames(6));
    lfoAsset->frequency = 2.0f;
    REQUIRE(fixture.audio->UpdateControlModulator(rig.Ref(allocator, lfo)));
    const float step = static_cast<float>(StepSeconds);
    float previous = ValueOr(fixture, lfo);
    float delta = 0.0f;
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(fixture.Frame());
        const float value = ValueOr(fixture, lfo);
        delta = value - previous;
        // 옛 증가나 새 증가다(위상을 처음으로 되돌리면 음수가 된다).
        CHECK(math::Abs(delta - step) < Tolerance || math::Abs(delta - 2.0f * step) < Tolerance);
        previous = value;
    }

    CHECK(math::Abs(delta - 2.0f * step) < Tolerance);

    // 더 옛 스냅숏은 무시한다.
    REQUIRE(fixture.audio->UpdateControlModulator(slow));
    REQUIRE(fixture.Frames(2));
    previous = ValueOr(fixture, lfo);
    REQUIRE(fixture.Frame());
    CHECK(math::Abs(ValueOr(fixture, lfo) - previous - 2.0f * step) < Tolerance);

    // 믹스가 0.2로 옮긴 버스에 (bypass) 생성기를 달아도 값은 그대로다. bypass를 풀면 LFO를 곱한다.
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ObjectHandle mixHandle = rig.Make<ControlMix>();
    const ObjectHandle buses[] = {bus};
    const ControlMixRef mix = rig.Mix(allocator, mixHandle, buses, 0.2f, 0.0f, 0.0f);
    REQUIRE(mix);
    REQUIRE(fixture.audio->ActivateControlMix(mix));
    REQUIRE(fixture.Frames(2));
    auto busBorrow = rig.objects.Resolve<ControlBus>(rig.objects.OwnerAccess(), bus);
    REQUIRE(busBorrow);
    REQUIRE(rig.objects.AddReference(rig.objects.OwnerAccess(), bus,
                                     busBorrow.Value().Get().Value()->generators, lfo));
    lfoAsset->bypass = true;
    REQUIRE(fixture.audio->UpdateControlModulator(rig.Ref(allocator, bus)));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, bus) - 0.2f) < Tolerance);
    CHECK(fixture.audio->IsControlMixActive(mix->key));
    lfoAsset->bypass = false;
    REQUIRE(fixture.audio->UpdateControlModulator(rig.Ref(allocator, lfo)));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, bus) - 0.2f * ValueOr(fixture, lfo)) < Tolerance);

    // 믹스가 1초에 걸쳐 0으로 옮기는 중인 버스를 고쳐도 옮기던 값에서 이어 간다.
    const ObjectHandle fading = rig.Make<ControlBus>();
    const ObjectHandle fadeHandle = rig.Make<ControlMix>();
    const ObjectHandle fadingBuses[] = {fading};
    const ControlMixRef fade = rig.Mix(allocator, fadeHandle, fadingBuses, 0.0f, 1.0f, 0.0f);
    REQUIRE(fade);
    REQUIRE(fixture.audio->ActivateControlMix(fade));
    REQUIRE(fixture.Frames(8));
    float fadeValue = ValueOr(fixture, fading);
    REQUIRE(fadeValue > 0.0f && fadeValue < 1.0f - 4.0f * step);
    REQUIRE(fixture.audio->UpdateControlModulator(rig.Ref(allocator, fading)));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(fixture.Frame());
        const float value = ValueOr(fixture, fading);
        CHECK(math::Abs(fadeValue - value - step) < Tolerance);
        fadeValue = value;
    }

    // AD envelope: 지난 시각을 이은 채 decay 1초 → 2초(값 1 − t → 1 − t/2).
    const ObjectHandle envelope = rig.Make<ControlAdEnvelope>();
    ControlAdEnvelope* adAsset = rig.Get<ControlAdEnvelope>(envelope);
    REQUIRE(adAsset != nullptr);
    REQUIRE(fixture.audio->RetainControlModulator(rig.Ref(allocator, envelope)));
    REQUIRE(fixture.Frames(6));
    const float elapsed = 1.0f - ValueOr(fixture, envelope);
    REQUIRE(elapsed > 2.0f * step);
    adAsset->decayTime = 2.0f;
    REQUIRE(fixture.audio->UpdateControlModulator(rig.Ref(allocator, envelope)));
    REQUIRE(fixture.Frames(4));
    CHECK(math::Abs(ValueOr(fixture, envelope) - (1.0f - (elapsed + 4.0f * step) / 2.0f)) <
          Tolerance);

    // patch 곡선: LinearInverse(0.2) = 0.8 → Linear(0.2) = 0.2.
    const ObjectHandle quiet = rig.Make<ControlBus>();
    REQUIRE(fixture.audio->SetGlobalControlBusValue(rig.Ref(allocator, quiet), 0.2f, 0.0f));
    const ObjectHandle patch = rig.Make<ControlPatch>();
    auto patchBorrow = rig.objects.Resolve<ControlPatch>(rig.objects.OwnerAccess(), patch);
    REQUIRE(patchBorrow);
    ControlPatch* patchAsset = patchBorrow.Value().Get().Value();
    patchAsset->bypass = false;
    auto input = rig.objects.AddElement(rig.objects.OwnerAccess(), patch, patchAsset->inputs);
    REQUIRE(input);
    REQUIRE(rig.objects.SetElementReference(rig.objects.OwnerAccess(), patch, patchAsset->inputs,
                                            input.Value(), patchAsset->inputs[input.Value()].bus,
                                            quiet));
    patchAsset->inputs[input.Value()].curve = ControlCurveType::LinearInverse;
    REQUIRE(fixture.audio->RetainControlModulator(rig.Ref(allocator, patch)));
    REQUIRE(fixture.Frames(2));
    REQUIRE(math::Abs(ValueOr(fixture, patch) - 0.8f) < Tolerance);
    patchAsset->inputs[input.Value()].curve = ControlCurveType::Linear;
    REQUIRE(fixture.audio->UpdateControlModulator(rig.Ref(allocator, patch)));
    REQUIRE(fixture.Frames(2));
    CHECK(math::Abs(ValueOr(fixture, patch) - 0.2f) < Tolerance);

    CHECK(fixture.audio->UpdateControlModulator({}).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio->UpdateControlModulator(MakeKeyOnlyBus(allocator, 0)).Error() ==
          ErrorCode::InvalidArgument);
}

// 바꿔 둔 스냅숏은 에셋으로 새로 만든 것과 UpdateControlModulator를 가린다(하위 참조로 쓰일 때도).
// 풀면 다음 스냅숏부터 에셋을 따른다. 쓰는 곳보다 먼저 바꿔 두어도 된다. 키 상한을 넘으면
// CapacityExceeded이고 같은 키는 칸을 더 쓰지 않는다.
TEST(EngineAudio_ModulationOverrideModulator) {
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
    lfoAsset->shape = LfoShape::UpSaw;
    lfoAsset->frequency = 1.0f;
    REQUIRE(rig.objects.AddReference(rig.objects.OwnerAccess(), bus,
                                     busBorrow.Value().Get().Value()->generators, lfo));

    // 바꿔 둔 것: bypass 생성기라 버스 값은 1이다. 에셋은 bypass가 아니다.
    lfoAsset->bypass = true;
    const ControlModulatorRef edited = rig.Ref(allocator, lfo);
    REQUIRE(edited);
    lfoAsset->bypass = false;
    REQUIRE(fixture.audio->OverrideControlModulator(edited));
    REQUIRE(fixture.audio->RetainControlModulator(rig.Ref(allocator, bus)));
    REQUIRE(fixture.Frames(3));
    CHECK(ValueOr(fixture, bus) == 1.0f);

    // 재생마다 만드는 새 스냅숏과 명시한 갱신이 되돌리지 않는다.
    REQUIRE(fixture.audio->RetainControlModulator(rig.Ref(allocator, bus)));
    REQUIRE(fixture.audio->UpdateControlModulator(rig.Ref(allocator, lfo)));
    REQUIRE(fixture.Frames(3));
    CHECK(ValueOr(fixture, bus) == 1.0f);

    // 풀면 도는 값은 그대로이고 새 스냅숏이 오면 에셋을 따른다.
    REQUIRE(fixture.audio->ClearControlModulatorOverride(edited->key));
    REQUIRE(fixture.Frames(2));
    CHECK(ValueOr(fixture, bus) == 1.0f);
    REQUIRE(fixture.audio->UpdateControlModulator(rig.Ref(allocator, lfo)));
    REQUIRE(fixture.Frames(2));
    CHECK(ValueOr(fixture, bus) < 1.0f);

    // 도는 칸이 더 새 스냅숏을 쓰고 있어도 바로 바뀐다.
    REQUIRE(fixture.audio->OverrideControlModulator(edited));
    REQUIRE(fixture.Frames(2));
    CHECK(ValueOr(fixture, bus) == 1.0f);

    constexpr uint64 FirstSpareKey = 1000;
    for (uint32 index = 1; index < engine_audio_detail::MaxModulatorOverrides; ++index) {
        REQUIRE(fixture.audio->OverrideControlModulator(
            MakeKeyOnlyBus(allocator, FirstSpareKey + index)));
    }

    CHECK(
        fixture.audio->OverrideControlModulator(MakeKeyOnlyBus(allocator, FirstSpareKey)).Error() ==
        ErrorCode::CapacityExceeded);
    REQUIRE(fixture.audio->OverrideControlModulator(edited));
    // 가운데 칸을 풀어도 다른 키는 남는다.
    REQUIRE(fixture.audio->ClearControlModulatorOverride(FirstSpareKey + 1));
    REQUIRE(fixture.audio->ClearControlModulatorOverride(FirstSpareKey + 1));
    REQUIRE(fixture.audio->OverrideControlModulator(MakeKeyOnlyBus(allocator, FirstSpareKey)));
    REQUIRE(fixture.Frame());
    REQUIRE(fixture.audio->RetainControlModulator(rig.Ref(allocator, bus)));
    REQUIRE(fixture.Frames(2));
    CHECK(ValueOr(fixture, bus) == 1.0f);
    CHECK(fixture.audio->OverrideControlModulator({}).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio->ClearControlModulatorOverride(0).IsOk());
}

// 소리 없이 믹스만 돌리는 쪽(에디터 미리듣기)이 언제 쉬어도 되는지다. 보낸 명령이 모두 적용되고
// 옮기는 중이거나 끝날 시간이 정해진 믹스가 없어야 한다.
TEST(EngineAudio_ModulationMixesSettle) {
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ObjectHandle buses[] = {rig.Make<ControlBus>()};
    const ObjectHandle handle = rig.Make<ControlMix>();
    const ControlMixRef held = rig.Mix(allocator, handle, buses, 0.5f, 0.05f, 0.05f);
    REQUIRE(held);
    const auto settle = [&fixture]() noexcept {
        uint32 frames = 0;
        for (; frames < MaxTestFrames && !fixture.audio->AreControlMixesSettled(); ++frames) {
            if (!fixture.Frame()) {
                break;
            }
        }

        CHECK(fixture.audio->AreControlMixesSettled());
        CHECK(fixture.audio->ControlStats().movingControlMixes == 0);
        return frames;
    };
    CHECK(fixture.audio->AreControlMixesSettled());

    // attack이 끝나면 켜진 채로 쉰다.
    REQUIRE(fixture.audio->ActivateControlMix(held));
    CHECK(!fixture.audio->AreControlMixesSettled());
    CHECK(settle() > 1);
    CHECK(math::Abs(ValueOr(fixture, buses[0]) - 0.5f) < Tolerance);
    CHECK(fixture.audio->IsControlMixActive(held->key));

    // 움직이지 않는 명령도 적용된 뒤에 쉰다.
    REQUIRE(fixture.audio->UpdateControlMix(held, -1.0f));
    CHECK(!fixture.audio->AreControlMixesSettled());
    CHECK(settle() >= 1);

    REQUIRE(fixture.audio->DeactivateControlMix(held->key));
    CHECK(settle() > 1);
    CHECK(fixture.audio->ControlStats().controlMixes == 0);

    // 끝날 시간이 정해진 믹스는 스스로 꺼질 때까지 쉬지 않는다.
    const ControlMixRef timed = rig.Mix(allocator, handle, buses, 0.5f, 0.0f, 0.0f, 0.1f);
    REQUIRE(timed);
    REQUIRE(fixture.audio->ActivateControlMix(timed));
    CHECK(settle() > 1);
    CHECK(!fixture.audio->IsControlMixActive(timed->key));
}

// 들여다보기의 컨트롤 믹스와 모듈레이터 스냅숏이다(3.61.5절): 지금 값과 목표, 남은 시간, 끄는 중,
// 전역 버스 값, 켜지 않으면 비어 있음, 범위 밖 번호.
TEST(EngineAudio_ModulationSnapshots) {
    constexpr float MixValue = 0.5f;
    constexpr float GlobalValue = 0.25f;
    constexpr float FadeSeconds = 0.2f;
    constexpr float MixSeconds = 5.0f;
    SystemAllocator allocator;
    ModulationRig rig(allocator);
    REQUIRE(rig.registered);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    AudioEngineSubsystem& audio = *fixture.audio;
    const ObjectHandle bus = rig.Make<ControlBus>();
    const ObjectHandle other = rig.Make<ControlBus>();
    const ObjectHandle mixHandle = rig.Make<ControlMix>();
    const ObjectHandle buses[] = {bus};
    const ControlMixRef mix =
        rig.Mix(allocator, mixHandle, buses, MixValue, FadeSeconds, FadeSeconds, MixSeconds);
    const ControlModulatorRef global = rig.Ref(allocator, other);
    REQUIRE(mix && global);
    CHECK(audio.ModulatorCount() == 0 && audio.ModulatorAt(0).key == 0);
    REQUIRE(audio.ActivateControlMix(mix));
    REQUIRE(audio.SetGlobalControlBusValue(global, GlobalValue, 0.0f));
    REQUIRE(fixture.Frames(3));
    CHECK(audio.ControlMixSnapshots().Size() == 0);

    REQUIRE(audio.BeginInspection());
    REQUIRE(fixture.Frames(2));
    const auto find = [&audio](bool named) noexcept -> const AudioControlMixSnapshot* {
        for (const AudioControlMixSnapshot& snapshot : audio.ControlMixSnapshots()) {
            if (static_cast<bool>(snapshot.mix) == named) {
                return &snapshot;
            }
        }

        return nullptr;
    };
    CHECK(audio.ControlMixSnapshots().Size() == 2);
    const AudioControlMixSnapshot* active = find(true);
    REQUIRE(active != nullptr && active->stageCount == 1 && active->stages[0].bus);
    CHECK(active->mix->key == mix->key && !active->stopping);
    CHECK(active->remainingSeconds > 0.0 &&
          active->remainingSeconds < static_cast<double>(MixSeconds));
    CHECK(active->stages[0].bus->key == AudioObjectKey(bus));
    CHECK(active->stages[0].target == MixValue);
    CHECK(active->stages[0].value > MixValue && active->stages[0].value < 1.0f);
    const AudioControlMixSnapshot* fixed = find(false);
    REQUIRE(fixed != nullptr && fixed->stageCount == 1 && fixed->stages[0].bus);
    CHECK(fixed->stages[0].bus->key == global->key && fixed->remainingSeconds < 0.0);
    CHECK(math::Abs(fixed->stages[0].value - GlobalValue) < Tolerance);

    // 모듈레이터 값은 ControlValue와 같다.
    CHECK(audio.ModulatorCount() == 2);
    for (uint32 index = 0; index < audio.ModulatorCount(); ++index) {
        const AudioModulatorSnapshot modulator = audio.ModulatorAt(index);
        REQUIRE(modulator.modulator);
        CHECK(modulator.modulator->key == modulator.key);
        const Optional<float> value = audio.ControlValue(modulator.key);
        CHECK(value && value.Value() == modulator.value);
    }

    CHECK(audio.ModulatorAt(audio.ModulatorCount()).key == 0);

    REQUIRE(audio.DeactivateControlMix(mix->key));
    REQUIRE(fixture.Frames(2));
    active = find(true);
    REQUIRE(active != nullptr && active->stageCount == 1);
    CHECK(active->stopping && active->stages[0].target == 1.0f);
    audio.EndInspection();
    CHECK(audio.ControlMixSnapshots().Size() == 0);
}

} // namespace audio_modulation_engine_tests_file
