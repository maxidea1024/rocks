#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookLoadRig.h"

#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EffectWarmupOverride.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeAgeUpdateMode.h>
#include <Plume/PlumePortInstanceContext.h>
#include <PlumeTestFixtures/PlumeFixtureTickHook.h>
#include <TestSupport/Test.h>

// 포트 앞 tick의 지금 phase 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절 tick 3, 09.21.9-Pu8g4EditorTestsDecisions.ko.md
// 9.21.12절 "변환"·"tick 차례"). SkeletalMesh 포트는 앞 tick에서 PlumeWorldSubsystem::ActivePhase가
// 0 이상일 때만 공유 skinning 항목 tick을 부탁한다. 무리 밖 API(AddEffect warmup·다시 활성 warmup·
// AdvanceSimulation·AdvanceSimulationByTime)는 −1이고, 묶음 tick과 solo 보조 tick(나이 driver의
// MultiTick step 포함)은 그 효과의 phase다. 시험 Tick 포트(TickGroups first = LateUpdate)의 앞 tick
// hook이 부를 때마다 그 값을 센다.
namespace rocks::plume_port_active_phase_test {

using namespace rocks::plume_system_cook_load_test;

namespace {

constexpr int32 PhaseWarmupTicks = 4;
constexpr float PhaseWarmupDelta = 1.0f / 30.0f;
// 전진 dt다(이진 분수 — seconds / dt가 정확히 나뉜다).
constexpr float PhaseAdvanceDelta = 0.125f;
constexpr int32 PhaseAdvanceTicks = 3;
constexpr float PhaseAdvanceSeconds = 0.25f;
constexpr int32 PhaseAdvanceByTimeTicks = 2;
// seek 목표 나이다(seek 한 번이 MultiTick step을 여러 번 돈다).
constexpr float PhaseSeekAge = 4.0f;

// hook이 센 값이다(시험 스레드 — 묶음 tick도 같은 스레드다).
struct PhaseCounts {
    // 지금 phase −1(무리 밖)·expected(그 효과의 phase)·그 밖의 값이다.
    uint32 outside = 0;
    uint32 inside = 0;
    uint32 other = 0;
    // World 소유자가 아닌 인스턴스(FromInstance null)다.
    uint32 worldless = 0;
    int32 expected = static_cast<int32>(PlumeLateUpdatePhase);
};

PhaseCounts counts;

void CountPhase(const PlumePortInstanceContext& context) noexcept {
    const PlumeWorldSubsystem* plume = PlumeWorldSubsystem::FromInstance(*context.instance);
    if (plume == nullptr) {
        ++counts.worldless;
        return;
    }

    const int32 active = plume->ActivePhase();
    if (active < 0) {
        ++counts.outside;
    } else if (active == counts.expected) {
        ++counts.inside;
    } else {
        ++counts.other;
    }
}

// 시험 동안 hook을 걸고 끝에 푼다.
struct HookScope {
    HookScope() noexcept {
        counts = PhaseCounts{};
        SetPlumeFixtureTickHook(&CountPhase);
    }

    ~HookScope() {
        SetPlumeFixtureTickHook(nullptr);
        counts = PhaseCounts{};
    }
};

// 지금까지 센 값이다(비교용).
struct Seen {
    uint32 outside = 0;
    uint32 inside = 0;
};

Seen Snapshot() noexcept {
    return Seen{counts.outside, counts.inside};
}

} // namespace

// warmup(AddEffect 안)·묶음 tick·전진 둘·다시 활성 warmup: warmup과 전진의 앞 tick은 지금 phase가
// −1이고(걸음 수만큼), 묶음 tick의 앞 tick은 효과가 놓인 phase(LateUpdate)다.
TEST(EnginePlume_PortActivePhaseOutsideBatch) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, true) && rig.StartWorld());
    HookScope hook;
    const ObjectHandle component = rig.SpawnWith(
        SystemCookId(LoadTickPortLow), StringView(), [](EffectComponent& effect) noexcept {
            effect.warmupOverride = EffectWarmupOverride{PhaseWarmupTicks, PhaseWarmupDelta};
        });
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.IsActive(component));
    PlumeWorldSubsystem* plume = rig.world->GetSubsystem<PlumeWorldSubsystem>();
    REQUIRE(plume != nullptr);
    PlumeEffectHandle effect;
    rig.On(component, [&](EffectComponent& value) noexcept { effect = value.Effect(); });
    auto placed = plume->PlacedPhase(effect);
    REQUIRE(placed);
    CHECK(placed.Value() == PlumeLateUpdatePhase);
    CHECK(counts.outside == static_cast<uint32>(PhaseWarmupTicks));
    CHECK(counts.inside > 0);
    CHECK(counts.other == 0);
    CHECK(counts.worldless == 0);

    Seen before = Snapshot();
    rig.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.AdvanceSimulation(PhaseAdvanceTicks, PhaseAdvanceDelta).IsOk());
    });
    CHECK(counts.outside == before.outside + static_cast<uint32>(PhaseAdvanceTicks));
    CHECK(counts.inside == before.inside);

    before = Snapshot();
    rig.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.AdvanceSimulationByTime(PhaseAdvanceSeconds, PhaseAdvanceDelta).IsOk());
    });
    CHECK(counts.outside == before.outside + static_cast<uint32>(PhaseAdvanceByTimeTicks));
    CHECK(counts.inside == before.inside);

    // 다시 활성: warmup은 그 호출 안에서 돈다(무리 밖).
    before = Snapshot();
    rig.On(component, [](EffectComponent& value) noexcept { value.Activate(true); });
    REQUIRE(rig.IsActive(component));
    CHECK(counts.outside == before.outside + static_cast<uint32>(PhaseWarmupTicks));
    CHECK(counts.inside == before.inside);

    // 다음 프레임의 묶음 tick은 한 번, 놓인 phase다.
    before = Snapshot();
    REQUIRE(rig.Tick());
    CHECK(counts.outside == before.outside);
    CHECK(counts.inside == before.inside + 1);
    CHECK(counts.other == 0);
    CHECK(counts.worldless == 0);
}

// solo 효과: 보조 tick의 앞 tick은 효과 phase다(TickDeltaTime — ManualTick 한 번). 나이 갱신
// DesiredAge의 seek는 같은 보조 tick 안에서 MultiTick step을 여러 번 돌고 모두 효과 phase다. solo
// 효과도 전진(AdvanceSimulation)은 무리 밖이다.
TEST(EnginePlume_PortActivePhaseSolo) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, true) && rig.StartWorld());
    HookScope hook;
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadTickPortLow));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.IsActive(component));
    PlumeWorldSubsystem* plume = rig.world->GetSubsystem<PlumeWorldSubsystem>();
    REQUIRE(plume != nullptr);
    PlumeEffectHandle effect;
    rig.On(component, [&](EffectComponent& value) noexcept {
        effect = value.Effect();
        CHECK(value.SetForceSolo(true).IsOk());
    });
    REQUIRE(plume->IsEffectSolo(effect));
    // 표지만이 아니라 인스턴스가 solo 묶음으로 옮겼다(묶음 tick과 구별 — 아래 +1은 보조 tick이다).
    bool forced = false;
    rig.On(component, [&](EffectComponent& value) noexcept {
        forced = value.Instance() != nullptr && value.Instance()->IsForcedSolo();
    });
    REQUIRE(forced);
    CHECK(counts.outside == 0);

    Seen before = Snapshot();
    REQUIRE(rig.Tick());
    CHECK(counts.outside == before.outside);
    CHECK(counts.inside == before.inside + 1);

    before = Snapshot();
    rig.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.AdvanceSimulation(PhaseAdvanceTicks, PhaseAdvanceDelta).IsOk());
    });
    CHECK(counts.outside == before.outside + static_cast<uint32>(PhaseAdvanceTicks));
    CHECK(counts.inside == before.inside);

    before = Snapshot();
    rig.On(component, [](EffectComponent& value) noexcept {
        value.SetAgeUpdateMode(PlumeAgeUpdateMode::DesiredAge);
        // 한 번에 끝까지 seek한다(기본 상한 0.033초는 실제 시간이라 step 수가 흔들린다).
        CHECK(value.SetMaxSimTime(0.0f).IsOk());
        CHECK(value.SetSeekDelta(PhaseAdvanceDelta).IsOk());
        CHECK(value.SeekToDesiredAge(PhaseSeekAge).IsOk());
    });
    CHECK(counts.inside == before.inside);
    REQUIRE(rig.Tick());
    CHECK(counts.outside == before.outside);
    CHECK(counts.inside >= before.inside + 2);
    rig.On(component, [](EffectComponent& value) noexcept { CHECK(!value.IsSeeking()); });
    CHECK(counts.other == 0);
    CHECK(counts.worldless == 0);
}

} // namespace rocks::plume_port_active_phase_test

#endif
