#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/PlumeEffectHandle.h>
#include <EnginePlume/PlumeEffectOwner.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/IPlumeInstanceOwner.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

#include "EnginePlumeEffectFixture.h"

// PU8g0 인스턴스 소유자 시험이다(Docs/Design/Plume/09-DataPorts/09.17-Pu8gEngineObjectPorts.ko.md
// 9.17.4절): 호스트 인스턴스의 빈 소유자, World 효과의 FromInstance·OwnerComponent(phase 옮김·solo·
// ReInit 뒤에도), 다른 Kind 소유자, owner·ownerTag를 채운 AddEffect 거절, 지운 효과의 낡은 tag,
// AddInstance 실패 뒤 칸 되돌림을 본다. warmup tick의 찾기는 PlumeCook 시험
// PlumeOwnerWarmupTests.cpp가 본다(쿠킹한 시험 포트가 warmup에서 돈다).
namespace engine_plume_owner_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr uint32 OwnerTagIndexShift = 32;
// AddInstance가 거절하는 warmup 수다(−1 미만 — InvalidArgument).
constexpr int32 RejectedWarmupTicks = -2;
constexpr uint64 StrangerTag = 5;

uint64 TagOf(PlumeEffectHandle effect) noexcept {
    return (static_cast<uint64>(effect.index) << OwnerTagIndexShift) | effect.generation;
}

// PlumeWorldSubsystem이 아닌 소유자다(Kind가 다르다).
class StrangerOwner final : public IPlumeInstanceOwner {
public:
    const void* Kind() const noexcept override {
        return &kind_;
    }

private:
    char kind_ = 0;
};

// World 밖 묶음의 인스턴스 하나다(PlumeSimulationHost 시험·도구와 같은 길 — 소유자는 설정 그대로).
struct HostInstance {
    HostInstance(const PlumeSystemRuntimeData& data,
                 const PlumeInstanceSimSettings& settings) noexcept
        : stream(SystemSeed, PlumeHostRandomStream) {
        auto created = PlumeSystemBatch::Create(data.settings);
        Need(static_cast<bool>(created), "host batch was not created");
        batch = Move(created.Value());
        auto added = batch->AddInstance(settings, stream);
        Need(static_cast<bool>(added), "host instance was not added");
        instance = added.Value();
    }

    ~HostInstance() {
        CHECK(batch->RemoveInstance(instance));
    }

    RandomStream stream;
    UniquePtr<PlumeSystemBatch> batch;
    PlumeSystemInstance* instance = nullptr;
};

PlumeInstanceSimSettings OwnedBy(const IPlumeInstanceOwner* owner, uint64 tag) noexcept {
    PlumeInstanceSimSettings settings;
    settings.owner = owner;
    settings.ownerTag = tag;
    return settings;
}

// 효과 인스턴스의 소유자 값이 plume·tag·component인가.
bool OwnedAs(const PlumeWorldSubsystem& plume, const PlumeSystemInstance* instance,
             PlumeEffectHandle effect, ObjectHandle component) noexcept {
    return instance != nullptr && instance->Owner() == &plume &&
           instance->OwnerTag() == TagOf(effect) &&
           PlumeWorldSubsystem::FromInstance(*instance) == &plume &&
           plume.OwnerComponent(*instance) == component;
}

// 호스트 인스턴스는 소유자가 없고(null·0), 다른 Kind 소유자는 World subsystem으로 풀리지 않는다.
TEST(EnginePlume_OwnerHostInstance) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    {
        HostInstance host(*fixture.data, PlumeInstanceSimSettings{});
        CHECK(host.instance->Owner() == nullptr);
        CHECK(host.instance->OwnerTag() == 0);
        CHECK(PlumeWorldSubsystem::FromInstance(*host.instance) == nullptr);
        CHECK(fixture.plume->OwnerComponent(*host.instance).IsNull());
    }

    StrangerOwner stranger;
    HostInstance host(*fixture.data, OwnedBy(&stranger, StrangerTag));
    CHECK(host.instance->Owner() == &stranger);
    CHECK(host.instance->OwnerTag() == StrangerTag);
    CHECK(PlumeWorldSubsystem::FromInstance(*host.instance) == nullptr);
    CHECK(fixture.plume->OwnerComponent(*host.instance).IsNull());
}

// World 효과는 subsystem이 소유자·tag를 채우고 OwnerComponent가 owner 컴포넌트다. phase 옮김·solo
// 옮김·ReInit·solo 풀기 뒤에도 같다. 컴포넌트가 더한 효과도 그 컴포넌트다.
TEST(EnginePlume_OwnerWorldEffect) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *fixture.plume;
    const ObjectHandle component = fixture.Spawn();
    PlumeEffectOwner owner;
    owner.component = component;
    auto added = plume.AddEffect(fixture.data, PlumePrePhysicsPhase, owner, {});
    REQUIRE(added);
    const PlumeEffectHandle effect = added.Value();
    CHECK(OwnedAs(plume, plume.FindInstance(effect), effect, component));

    REQUIRE(plume.SetEffectPhase(effect, PlumeLateUpdatePhase));
    REQUIRE(fixture.Tick());
    CHECK(plume.PlacedPhase(effect).Value() == PlumeLateUpdatePhase);
    CHECK(OwnedAs(plume, plume.FindInstance(effect), effect, component));

    const PlumeSystemBatch* home = plume.FindInstance(effect)->Batch();
    REQUIRE(plume.SetEffectSolo(effect, true));
    REQUIRE(fixture.Tick());
    CHECK(plume.IsEffectSolo(effect));
    CHECK(plume.FindInstance(effect)->Batch() != home);
    CHECK(OwnedAs(plume, plume.FindInstance(effect), effect, component));

    REQUIRE(plume.FindInstance(effect)->Activate(PlumeResetMode::ReInit));
    CHECK(OwnedAs(plume, plume.FindInstance(effect), effect, component));
    REQUIRE(plume.SetEffectSolo(effect, false));
    REQUIRE(fixture.Tick());
    CHECK(plume.FindInstance(effect)->Batch() == home);
    CHECK(OwnedAs(plume, plume.FindInstance(effect), effect, component));

    const ObjectHandle loaded = fixture.Spawn();
    REQUIRE(fixture.Load(loaded, fixture.data));
    const PlumeEffectHandle loadedEffect = fixture.EffectOf(loaded);
    REQUIRE(!loadedEffect.IsNull());
    CHECK(OwnedAs(plume, fixture.InstanceOf(loaded), loadedEffect, loaded));
}

// owner나 ownerTag를 채워 넘기면 InvalidArgument이고 아무것도 더하지 않는다.
TEST(EnginePlume_OwnerFilledSettingsRejected) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *fixture.plume;
    StrangerOwner stranger;
    auto withOwner = plume.AddEffect(fixture.data, PlumePrePhysicsPhase, {}, OwnedBy(&stranger, 0));
    CHECK((!withOwner && withOwner.Error() == ErrorCode::InvalidArgument));
    auto withTag =
        plume.AddEffect(fixture.data, PlumePrePhysicsPhase, {}, OwnedBy(nullptr, StrangerTag));
    CHECK((!withTag && withTag.Error() == ErrorCode::InvalidArgument));
    CHECK(plume.EffectCount() == 0);
    CHECK(plume.BatchCount() == 0);
}

// 지운 효과의 tag를 흉내 낸 호스트 인스턴스는 owner를 찾지 못한다(세대 확인). 지우기 전 같은 tag는
// 찾는다. 같은 칸을 다시 쓴 새 효과도 옛 tag로는 찾지 못한다.
TEST(EnginePlume_OwnerStaleTag) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *fixture.plume;
    const ObjectHandle component = fixture.Spawn();
    PlumeEffectOwner owner;
    owner.component = component;
    auto added = plume.AddEffect(fixture.data, PlumePrePhysicsPhase, owner, {});
    REQUIRE(added);
    const PlumeEffectHandle effect = added.Value();
    const uint64 tag = TagOf(effect);
    {
        HostInstance live(*fixture.data, OwnedBy(&plume, tag));
        CHECK(plume.OwnerComponent(*live.instance) == component);
    }

    REQUIRE(plume.RemoveEffect(effect));
    HostInstance stale(*fixture.data, OwnedBy(&plume, tag));
    CHECK(PlumeWorldSubsystem::FromInstance(*stale.instance) == &plume);
    CHECK(plume.OwnerComponent(*stale.instance).IsNull());
    auto again = plume.AddEffect(fixture.data, PlumePrePhysicsPhase, owner, {});
    REQUIRE(again);
    CHECK(again.Value().index == effect.index);
    CHECK(again.Value().generation != effect.generation);
    CHECK(plume.OwnerComponent(*stale.instance).IsNull());
    CHECK(OwnedAs(plume, plume.FindInstance(again.Value()), again.Value(), component));
}

// AddInstance가 실패하면(쓸 수 없는 warmup 수) 고른 칸을 돌린다: 새 칸은 없애고, 꺼낸 빈 칸은 빈
// 칸 목록으로 돌린다. 세대는 그대로라 다음 AddEffect가 같은 번호·세대를 쓴다. 빈 묶음도 남지
// 않는다. 돌린 칸의 tag로는 owner 컴포넌트를 찾지 못한다(더하는 중 표지가 내려간다).
TEST(EnginePlume_OwnerAddFailureReturnsSlot) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *fixture.plume;
    PlumeInstanceSimSettings rejected;
    rejected.warmupTickCount = RejectedWarmupTicks;
    PlumeEffectOwner owner;
    owner.component = fixture.Spawn();
    auto first = plume.AddEffect(fixture.data, PlumePrePhysicsPhase, {}, {});
    REQUIRE(first);

    // 새 칸(빈 칸 없음)에서 실패.
    auto failedNew = plume.AddEffect(fixture.data, PlumeLateUpdatePhase, owner, rejected);
    CHECK((!failedNew && failedNew.Error() == ErrorCode::InvalidArgument));
    {
        const PlumeEffectHandle returned{first.Value().index + 1, first.Value().generation};
        HostInstance probe(*fixture.data, OwnedBy(&plume, TagOf(returned)));
        CHECK(plume.OwnerComponent(*probe.instance).IsNull());
    }

    CHECK(plume.EffectCount() == 1);
    CHECK(plume.BatchCount() == 1);
    auto second = plume.AddEffect(fixture.data, PlumePrePhysicsPhase, {}, {});
    REQUIRE(second);
    CHECK(second.Value().index == first.Value().index + 1);
    CHECK(second.Value().generation == first.Value().generation);

    // 꺼낸 빈 칸에서 실패.
    REQUIRE(plume.RemoveEffect(first.Value()));
    auto failedReused = plume.AddEffect(fixture.data, PlumePrePhysicsPhase, owner, rejected);
    CHECK((!failedReused && failedReused.Error() == ErrorCode::InvalidArgument));
    {
        const PlumeEffectHandle returned{first.Value().index, first.Value().generation + 1};
        HostInstance probe(*fixture.data, OwnedBy(&plume, TagOf(returned)));
        CHECK(plume.OwnerComponent(*probe.instance).IsNull());
    }

    auto third = plume.AddEffect(fixture.data, PlumePrePhysicsPhase, {}, {});
    REQUIRE(third);
    CHECK(third.Value().index == first.Value().index);
    CHECK(third.Value().generation == first.Value().generation + 1);
    CHECK(OwnedAs(plume, plume.FindInstance(third.Value()), third.Value(), ObjectHandle()));
    CHECK(plume.EffectCount() == 2);
}

} // namespace engine_plume_owner_tests_file
