#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Plume/PlumeExecutionState.h>

#include "EnginePlumeEffectFixture.h"

// PU5h3c solo 시험이다(Docs/Design/Plume/08-Simulation/08.23-Pu5h3cPhaseSoloTime.ko.md): solo 조건,
// 보조 tick 등록·해제, solo 나이 진행·시간 배율, 프레임마다 정확히 한 번(PUD188), 완료·다시 활성,
// Deactivate, 시작 전 활성, 끈 컴포넌트(PUD189), 알림 안 전환, 리플렉션 쓰기(PUD190).
namespace engine_plume_effect_solo_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr uint32 RunFrames = 6;
constexpr float NormalDilation = 1.0f;
constexpr float DoubleDilation = 2.0f;
// 1 바로 위의 float(1 + FLT_EPSILON)다 — 1과 아주 조금만 달라도 solo다.
constexpr float JustAboveNormalDilation = 1.0f + 1.1920929e-7f;
constexpr float ResetAge = 0.0f;
constexpr float NoAge = 0.0f;
constexpr float AgeTolerance = 1.0e-4f;
constexpr float FixedTickSeconds = 1.0f / 30.0f;
constexpr const char* UserStateName = "User.State";
constexpr int32 CompleteState = static_cast<int32>(PlumeExecutionState::Complete);
constexpr int32 ActiveState = static_cast<int32>(PlumeExecutionState::Active);
constexpr const char* ForceSoloPath = "forceSolo";
constexpr const char* DilationPath = "customTimeDilation";

// 효과 둘(기준 묶음 효과와 시험 효과)을 같은 프레임에 활성한다.
struct SoloPair {
    explicit SoloPair(EffectFixture& fixture) noexcept : fixture(fixture) {
        reference = fixture.Spawn();
        effect = fixture.Spawn();
    }

    bool Load() noexcept {
        return fixture.Load(reference, fixture.data) && fixture.Load(effect, fixture.data);
    }

    // 시험 효과 나이가 기준 나이의 scale배인가.
    bool AgeIs(float scale) noexcept {
        const float expected = fixture.AgeOf(reference) * scale;
        return math::IsNearlyEqual(fixture.AgeOf(effect), expected, AgeTolerance);
    }

    EffectFixture& fixture;
    ObjectHandle reference;
    ObjectHandle effect;
};

// forceSolo 효과는 solo 표지·보조 tick을 갖고 World tick으로 묶음과 같은 나이로 간다.
TEST(EnginePlume_EffectForceSoloTicks) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    SoloPair pair(fixture);
    REQUIRE(fixture.On(pair.effect, [](EffectComponent& value) noexcept {
        CHECK(value.SetForceSolo(true));
        CHECK(value.GetForceSolo());
        CHECK(value.RequiresSolo());
    }));
    REQUIRE(pair.Load());
    const PlumeEffectHandle effect = fixture.EffectOf(pair.effect);
    CHECK(fixture.plume->IsEffectSolo(effect));
    CHECK(fixture.InstanceOf(pair.effect)->IsForcedSolo());
    // 플레이 중 더한 컴포넌트는 다음 프레임 처음에 시작한다(시작 처리가 보조 tick을 건다).
    CHECK(!fixture.IsSoloTickRegistered(pair.effect));
    REQUIRE(fixture.Tick());
    CHECK(pair.AgeIs(NormalDilation));
    CHECK(fixture.IsSoloTickRegistered(pair.effect));
    CHECK(!fixture.IsSoloTickRegistered(pair.reference));
    for (uint32 frame = 0; frame < RunFrames; ++frame) {
        REQUIRE(fixture.Tick());
        CHECK(pair.AgeIs(NormalDilation));
    }

    CHECK(fixture.AgeOf(pair.effect) > NoAge);
}

// 시간 배율 2는 solo이고 나이가 두 배로 간다. 1의 다음 float도 solo이고 1이면 아니다.
TEST(EnginePlume_EffectDilationSolo) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    SoloPair pair(fixture);
    REQUIRE(fixture.On(pair.effect, [](EffectComponent& value) noexcept {
        CHECK(value.SetCustomTimeDilation(JustAboveNormalDilation));
        CHECK(value.RequiresSolo());
        CHECK(value.SetCustomTimeDilation(NormalDilation));
        CHECK(!value.RequiresSolo());
        CHECK(value.SetCustomTimeDilation(DoubleDilation));
        CHECK(value.RequiresSolo());
    }));
    REQUIRE(pair.Load());
    CHECK(fixture.plume->IsEffectSolo(fixture.EffectOf(pair.effect)));
    for (uint32 frame = 0; frame < RunFrames; ++frame) {
        REQUIRE(fixture.Tick());
    }

    CHECK(pair.AgeIs(DoubleDilation));
}

// 시스템 고정 틱은 solo 조건이다.
TEST(EnginePlume_EffectFixedTickSolo) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    fixture.source.system.fixedTick = FixedTickSeconds;
    const SharedPtr<const PlumeSystemRuntimeData> fixed = fixture.source.Make();
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixed));
    REQUIRE(fixture.On(component,
                       [](EffectComponent& value) noexcept { CHECK(value.RequiresSolo()); }));
    CHECK(fixture.plume->IsEffectSolo(fixture.EffectOf(component)));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IsSoloTickRegistered(component));
}

// solo를 풀면(프레임 사이 — 바로 옮김) 다음 보조 tick이 스스로 풀리고 묶음이 이어 돌린다.
TEST(EnginePlume_EffectSoloOff) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    SoloPair pair(fixture);
    REQUIRE(fixture.On(pair.effect,
                       [](EffectComponent& value) noexcept { CHECK(value.SetForceSolo(true)); }));
    REQUIRE(pair.Load());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(pair.effect,
                       [](EffectComponent& value) noexcept { CHECK(value.SetForceSolo(false)); }));
    CHECK(!fixture.plume->IsEffectSolo(fixture.EffectOf(pair.effect)));
    CHECK(!fixture.InstanceOf(pair.effect)->IsForcedSolo());
    // 끄기는 보조 tick을 바로 풀지 않는다(본체 3이 푼다).
    CHECK(fixture.IsSoloTickRegistered(pair.effect));
    for (uint32 frame = 0; frame < RunFrames; ++frame) {
        REQUIRE(fixture.Tick());
        CHECK(pair.AgeIs(NormalDilation));
    }

    CHECK(!fixture.IsSoloTickRegistered(pair.effect));
}

// 프레임 중간(PostPhysics)에 켜고 끄면 그 프레임 끝에 옮겨 프레임마다 정확히 한 번 돈다(PUD188).
TEST(EnginePlume_EffectSoloToggleMidFrame) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    SoloPair pair(fixture);
    auto actor = fixture.world->SpawnActor<EffectFixtureActor>();
    REQUIRE(actor);
    auto toggler = fixture.world->AddComponent<EffectSoloToggler>(actor.Value());
    REQUIRE(toggler);
    REQUIRE(fixture.world->SetTickPhase(toggler.Value(), TickPhase::PostPhysics));
    REQUIRE(pair.Load());
    REQUIRE(fixture.Tick());
    auto toggle = [&](bool solo) noexcept {
        return fixture.world
            ->With<EffectSoloToggler>(toggler.Value(),
                                      [&](EffectSoloToggler& value) noexcept {
                                          value.target = pair.effect;
                                          value.solo = solo;
                                          value.pending = true;
                                      })
            .IsOk();
    };
    REQUIRE(toggle(true));
    REQUIRE(fixture.Tick());
    // 그 프레임은 묶음이 돌렸고 프레임 끝에 solo로 옮겼다.
    CHECK(fixture.plume->IsEffectSolo(fixture.EffectOf(pair.effect)));
    CHECK(fixture.InstanceOf(pair.effect)->IsForcedSolo());
    CHECK(pair.AgeIs(NormalDilation));
    REQUIRE(fixture.Tick());
    CHECK(pair.AgeIs(NormalDilation));
    REQUIRE(toggle(false));
    REQUIRE(fixture.Tick());
    CHECK(!fixture.InstanceOf(pair.effect)->IsForcedSolo());
    CHECK(pair.AgeIs(NormalDilation));
    REQUIRE(fixture.Tick());
    CHECK(pair.AgeIs(NormalDilation));
    CHECK(!fixture.IsSoloTickRegistered(pair.effect));
}

// solo 효과의 phase가 바뀌면 보조 tick을 다시 걸고, 그 프레임에 두 번 돌지 않는다(PUD184).
TEST(EnginePlume_EffectSoloPhaseChange) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    SoloPair pair(fixture);
    REQUIRE(fixture.On(pair.effect,
                       [](EffectComponent& value) noexcept { CHECK(value.SetForceSolo(true)); }));
    REQUIRE(pair.Load());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(pair.effect, [](EffectComponent& value) noexcept {
        CHECK(value.SetTickBehavior(EffectTickBehavior::ForceLast));
    }));
    for (uint32 frame = 0; frame < RunFrames; ++frame) {
        REQUIRE(fixture.Tick());
        CHECK(pair.AgeIs(NormalDilation));
    }

    CHECK(fixture.IsSoloTickRegistered(pair.effect));
}

// 완료는 보조 tick을 풀고, 완료 받는 함수의 다시 활성이 다시 걸되 그 프레임에 두 번 돌지 않는다.
TEST(EnginePlume_EffectSoloCompletionReactivates) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    bool reactivate = true;
    // World 해제가 다시 활성한 solo 인스턴스를 끝낼 때(fixture.world가 이미 빈 뒤) 받는 함수가
    // fixture를 건드리지 않게 시험 끝에서 끈다.
    bool watching = true;
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.SetForceSolo(true));
        REQUIRE(
            value.systemFinished.TryAddLambda([&fixture, &finished, &reactivate, &watching,
                                               component](WeakObjectRef<EffectComponent>) noexcept {
                if (!watching) {
                    return;
                }

                ++finished;
                CHECK(!fixture.IsSoloTickRegistered(component));
                if (!reactivate) {
                    return;
                }

                reactivate = false;
                // 사용자 값은 재설정을 넘어 남으므로 완료 표지를 먼저 되돌린다.
                (void)fixture.On(component, [](EffectComponent& self) noexcept {
                    CHECK(self.Instance()->Users().SetInt(UserStateName, ActiveState));
                    self.Activate(true);
                });
            }));
    }));
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.Instance()->Users().SetInt(UserStateName, CompleteState));
    }));
    REQUIRE(fixture.Tick());
    CHECK(finished == 1);
    CHECK(fixture.IsSoloTickRegistered(component));
    // 다시 활성한 인스턴스는 그 프레임에 돌지 않았다(재설정 나이 0).
    CHECK(fixture.AgeOf(component) == ResetAge);
    REQUIRE(fixture.Tick());
    CHECK(fixture.AgeOf(component) > NoAge);
    // 다시 활성한 인스턴스는 다시 완료하지 않는다.
    CHECK(finished == 1);
    watching = false;
}

// Deactivate는 보조 tick을 두고(남은 입자를 solo로 돌린다) 끈 solo 컴포넌트는 바로
// 완료한다(PUD189).
TEST(EnginePlume_EffectSoloDeactivateAndDisable) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.SetForceSolo(true));
        REQUIRE(value.systemFinished.TryAddLambda(
            [&finished](WeakObjectRef<EffectComponent>) noexcept { ++finished; }));
    }));
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept { value.Deactivate(); }));
    CHECK(fixture.IsSoloTickRegistered(component));
    CHECK(finished == 0);
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.Activate(true);
        CHECK(value.SetEnabled(false));
    }));
    CHECK(finished == 1);
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(!value.IsActive());
        CHECK(value.IsComplete());
    }));
    CHECK(!fixture.IsSoloTickRegistered(component));
}

// Playing 전에 활성한 solo 효과는 시작 처리(OnRegisterTickFunctions)가 보조 tick을 건다.
TEST(EnginePlume_EffectSoloBeforePlaying) {
    EffectFixture fixture(HandOptions(), false);
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component,
                       [](EffectComponent& value) noexcept { CHECK(value.SetForceSolo(true)); }));
    REQUIRE(fixture.Load(component, fixture.data));
    CHECK(fixture.plume->IsEffectSolo(fixture.EffectOf(component)));
    CHECK(!fixture.IsSoloTickRegistered(component));
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IsSoloTickRegistered(component));
    CHECK(fixture.AgeOf(component) > NoAge);
}

// 호스트 알림 안(solo 완료 받는 함수)의 solo 전환은 다음 경계에서 옮긴다(PUD188).
TEST(EnginePlume_EffectSoloChangeInsideNotice) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle finishing = fixture.Spawn();
    const ObjectHandle other = fixture.Spawn();
    const ObjectHandle reference = fixture.Spawn();
    bool changed = false;
    REQUIRE(fixture.On(other,
                       [](EffectComponent& value) noexcept { CHECK(value.SetForceSolo(true)); }));
    REQUIRE(fixture.On(finishing, [&](EffectComponent& value) noexcept {
        CHECK(value.SetForceSolo(true));
        REQUIRE(value.systemFinished.TryAddLambda(
            [&fixture, &changed, other](WeakObjectRef<EffectComponent>) noexcept {
                CHECK(fixture.plume->Host()->IsBusy());
                (void)fixture.On(other, [&](EffectComponent& self) noexcept {
                    CHECK(self.SetForceSolo(false));
                    // 표지만 바뀌고 옮기기는 미뤄진다.
                    CHECK(!fixture.plume->IsEffectSolo(self.Effect()));
                    CHECK(self.Instance()->IsForcedSolo());
                    changed = true;
                });
            }));
    }));
    REQUIRE(fixture.Load(finishing, fixture.data));
    REQUIRE(fixture.Load(other, fixture.data));
    REQUIRE(fixture.Load(reference, fixture.data));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(finishing, [](EffectComponent& value) noexcept {
        CHECK(value.Instance()->Users().SetInt(UserStateName, CompleteState));
    }));
    REQUIRE(fixture.Tick());
    REQUIRE(changed);
    // 옮기는 프레임과 그 뒤에도 기준 묶음 효과와 같은 나이다(프레임마다 정확히 한 번).
    CHECK(math::IsNearlyEqual(fixture.AgeOf(other), fixture.AgeOf(reference), AgeTolerance));
    for (uint32 frame = 0; frame < RunFrames; ++frame) {
        REQUIRE(fixture.Tick());
        CHECK(math::IsNearlyEqual(fixture.AgeOf(other), fixture.AgeOf(reference), AgeTolerance));
    }

    CHECK(!fixture.InstanceOf(other)->IsForcedSolo());
}

// 리플렉션 쓰기(Details·undo)도 solo 모드를 바꾼다(PUD190).
TEST(EnginePlume_EffectSoloFromPathWrite) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.Tick());
    const PlumeEffectHandle effect = fixture.EffectOf(component);
    CHECK(!fixture.plume->IsEffectSolo(effect));
    FieldValue solo(fixture.allocator);
    solo.kind = ValueKind::Bool;
    solo.boolean = true;
    REQUIRE(fixture.WritePath(component, ForceSoloPath, solo));
    CHECK(fixture.plume->IsEffectSolo(effect));
    CHECK(fixture.IsSoloTickRegistered(component));
    solo.boolean = false;
    REQUIRE(fixture.WritePath(component, ForceSoloPath, solo));
    CHECK(!fixture.plume->IsEffectSolo(effect));
    FieldValue dilation(fixture.allocator);
    dilation.kind = ValueKind::Float32;
    dilation.float32 = DoubleDilation;
    REQUIRE(fixture.WritePath(component, DilationPath, dilation));
    CHECK(fixture.plume->IsEffectSolo(effect));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.GetCustomTimeDilation() == DoubleDilation);
    }));
}

} // namespace engine_plume_effect_solo_tests_file
