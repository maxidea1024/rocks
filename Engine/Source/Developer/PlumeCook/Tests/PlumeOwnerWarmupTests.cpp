#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookLoadRig.h"

#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EffectWarmupOverride.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumePortInstanceContext.h>
#include <PlumeTestFixtures/PlumeFixtureTickHook.h>
#include <TestSupport/Test.h>

// PU8g0 warmup 소유자 시험이다(Docs/Design/Plume/09-DataPorts/09.17-Pu8gEngineObjectPorts.ko.md
// 9.17.4절 "warmup"): 효과의 warmup tick(AddEffect의 AddInstance 안 — 효과 기록이 아직 live가
// 아니다)과 다시 활성의 warmup에서 포트 tick이 PlumeWorldSubsystem::OwnerComponent로 owner
// 컴포넌트를 찾는다. 시험 Tick 포트의 앞 tick hook이 찾은 handle을 센다.
namespace rocks::plume_owner_warmup_test {

using namespace rocks::plume_system_cook_load_test;

namespace {

constexpr int32 OwnerWarmupTicks = 4;
constexpr float OwnerWarmupDelta = 1.0f / 30.0f;

// hook이 센 값이다(시험 스레드 — 묶음 tick도 같은 스레드다).
struct OwnerCounts {
    ObjectHandle warm;
    ObjectHandle plain;
    uint32 warmCalls = 0;
    uint32 plainCalls = 0;
    // World 소유자가 아닌 인스턴스(FromInstance null)나 owner가 둘 아닌 handle이다.
    uint32 worldless = 0;
    uint32 strangers = 0;
};

OwnerCounts counts;

void CountOwner(const PlumePortInstanceContext& context) noexcept {
    const PlumeWorldSubsystem* plume = PlumeWorldSubsystem::FromInstance(*context.instance);
    if (plume == nullptr) {
        ++counts.worldless;
        return;
    }

    const ObjectHandle owner = plume->OwnerComponent(*context.instance);
    if (owner == counts.warm) {
        ++counts.warmCalls;
    } else if (owner == counts.plain) {
        ++counts.plainCalls;
    } else {
        ++counts.strangers;
    }
}

// 시험 동안 hook을 걸고 끝에 푼다.
struct HookScope {
    HookScope() noexcept {
        counts = OwnerCounts{};
        SetPlumeFixtureTickHook(&CountOwner);
    }

    ~HookScope() {
        SetPlumeFixtureTickHook(nullptr);
        counts = OwnerCounts{};
    }
};

} // namespace

// warmup이 있는 효과와 없는 효과를 같은 프레임에 활성한다. 첫 활성(AddEffect 안 warmup)과 다시
// 활성(Activate(true) — 같은 인스턴스 ReInit 뒤 warmup) 모두 warmup tick 수만큼 owner를 더 찾고,
// 찾지 못한 호출은 없다.
TEST(EnginePlume_OwnerComponentWarmup) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, true) && rig.StartWorld());
    HookScope hook;
    counts.warm = rig.SpawnWith(
        SystemCookId(LoadTickPortLow), StringView(), [](EffectComponent& effect) noexcept {
            effect.warmupOverride = EffectWarmupOverride{OwnerWarmupTicks, OwnerWarmupDelta};
        });
    counts.plain = rig.Spawn(SystemCookId(LoadTickPortLow));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE((rig.IsActive(counts.warm) && rig.IsActive(counts.plain)));
    CHECK(counts.plainCalls > 0);
    CHECK(counts.warmCalls == counts.plainCalls + static_cast<uint32>(OwnerWarmupTicks));
    CHECK(counts.worldless == 0);
    CHECK(counts.strangers == 0);

    // 다시 활성: warmup은 그 호출 안에서 돈다(tick을 기다리지 않는다).
    const uint32 warmBefore = counts.warmCalls;
    const uint32 plainBefore = counts.plainCalls;
    rig.On(counts.warm, [](EffectComponent& effect) noexcept { effect.Activate(true); });
    rig.On(counts.plain, [](EffectComponent& effect) noexcept { effect.Activate(true); });
    REQUIRE((rig.IsActive(counts.warm) && rig.IsActive(counts.plain)));
    CHECK(counts.warmCalls == warmBefore + static_cast<uint32>(OwnerWarmupTicks));
    CHECK(counts.plainCalls == plainBefore);
    REQUIRE(rig.Tick());
    CHECK(counts.warmCalls == warmBefore + static_cast<uint32>(OwnerWarmupTicks) + 1);
    CHECK(counts.plainCalls == plainBefore + 1);
    CHECK(counts.worldless == 0);
    CHECK(counts.strangers == 0);
}

} // namespace rocks::plume_owner_warmup_test

#endif
