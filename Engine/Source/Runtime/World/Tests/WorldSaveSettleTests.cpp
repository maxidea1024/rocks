#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 저장 안전 지점 시험이다(Docs/Design/LevelPackage/06-World.ko.md 6.3절 LP3w): SettleForSave가
// 미룬 편집 효과·파괴·빈 파괴 대기 Level을 비우고, 파괴 hook이 다시 쌓은 일까지 여러 회차로 비우며,
// MaxSettlePasses를 넘으면 Busy, hook·Tick 안이면 Busy, 수명 단계 밖이면 그 오류다.
using namespace rocks;
namespace world_save_settle_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// 파괴 hook이 다시 쌓는 일을 조율하는 시험 상태다(hook은 인자가 없어 파일 범위에 둔다).
struct SettleProbe {
    Allocator* allocator = nullptr;
    const PropertyPathBuffer* enabledPath = nullptr;
    ObjectHandle partner;
    // RequeueActor의 OnDestroy가 partner 활성 전환을 편집 경로로 더 쌓을 횟수다.
    uint32 remainingRequeues = 0;
    // partner가 전환마다 RequeueActor를 Spawn·파괴하는지다(Spawn 때의 OnEnable은 세지 않는다).
    bool partnerArmed = false;
    uint32 partnerToggles = 0;
    // hook 안 호출의 결과다.
    bool nestedRan = false;
    ErrorCode nestedSettle = ErrorCode::None;
    bool nestedSettled = true;
    // 정리 hook이 World API 밖에서 파괴할 Actor다.
    ObjectHandle bypassVictim;
};

SettleProbe probe;

void ResetProbe() noexcept {
    probe = SettleProbe{};
}

// 파괴 hook에서 partner의 enabled를 편집 경로(EditField)로 뒤집는다 — 쓰기는 전환을 미루므로
// 미룬 편집 효과가 하나 쌓인다(Docs/Design/WorldEditing.ko.md 3.1절 3항).
class RequeueActor final : public Actor {
    ROCKS_NATIVE_TYPE(RequeueActor, Actor, 0x61b46caf6b142c2full, 0x7abf36d7c9512578ull)

public:
    explicit RequeueActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnDestroy(EndPlayReason) noexcept override {
        if (probe.remainingRequeues == 0 || probe.partner.IsNull()) {
            return;
        }

        --probe.remainingRequeues;
        World& world = GetWorld();
        auto enabled = world.With<Actor>(probe.partner,
                                         [](Actor& value) noexcept { return value.IsEnabled(); });
        REQUIRE(enabled);
        FieldValue value(*probe.allocator);
        value.kind = ValueKind::Bool;
        value.boolean = !enabled.Value();
        const ObjectHandle targets[] = {probe.partner};
        auto edited = EditField(world.Objects(), world.Access(), targets, probe.enabledPath->View(),
                                value, EditChangeKind::Committed, EditOrigin::User);
        REQUIRE(edited);
        CHECK(edited.Value().written == 1);
    }
};

// 활성 전환 hook에서 RequeueActor를 Spawn하고 바로 파괴를 요청한다(다음 파괴 정리가 그 OnDestroy를
// 부른다).
class PartnerActor final : public Actor {
    ROCKS_NATIVE_TYPE(PartnerActor, Actor, 0x443cd6933b1436e8ull, 0x215f1b33ac351a18ull)

public:
    explicit PartnerActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnEnable() noexcept override {
        Toggled();
    }

    void OnDisable() noexcept override {
        Toggled();
    }

private:
    void Toggled() noexcept {
        if (!probe.partnerArmed) {
            return;
        }

        ++probe.partnerToggles;
        auto spawned = GetWorld().SpawnActor<RequeueActor>();
        REQUIRE(spawned);
        REQUIRE(GetWorld().DestroyActor(spawned.Value()));
    }
};

// 파괴 hook 안에서 저장 안전 지점을 부른다(hook 안이라 Busy여야 한다).
class NestedSettleActor final : public Actor {
    ROCKS_NATIVE_TYPE(NestedSettleActor, Actor, 0x4ddccaa6081d10cbull, 0x830de70f3a0b73a4ull)

public:
    explicit NestedSettleActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnDestroy(EndPlayReason) noexcept override {
        probe.nestedRan = true;
        probe.nestedSettled = GetWorld().IsSaveSettled();
        auto settled = GetWorld().SettleForSave();
        probe.nestedSettle = settled ? ErrorCode::None : settled.Error();
    }
};

// 등록 해제 hook에서 다른 Actor를 World API 밖에서 파괴한다(Registry 직접 파괴 요청 — 편집 World도
// 부르는 hook이다).
class BypassComponent final : public Component {
    ROCKS_NATIVE_TYPE(BypassComponent, Component, 0x10a762b6450f6492ull, 0xa880f38afcba615bull)

public:
    explicit BypassComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

protected:
    void OnUnregister() noexcept override {
        if (probe.bypassVictim.IsNull()) {
            return;
        }

        World& world = GetWorld();
        CHECK(world.Objects().RequestDestroy(world.Access(), probe.bypassVictim).IsOk());
        probe.bypassVictim = {};
    }
};

struct SettleFixture {
    explicit SettleFixture(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<RequeueActor>() &&
                     Register<PartnerActor>() && Register<NestedSettleActor>() &&
                     Register<BypassComponent>();
        WorldDesc desc;
        desc.name = "SaveSettle";
        desc.context = {0x53544c45ull, static_cast<uint32>(kind) + 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SettleFixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
        ResetProbe();
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    static constexpr usize MaxTokens = 4;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    usize tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

// 편집 World(파괴 hook 없음)와 게임 World 모두 파괴 대기 Actor·Component·Level과 미룬 편집 효과를
// 비운다. 빈 World는 이미 안전 지점이다.
TEST(SaveSettle_FlushesPendingDestroysEffectsAndLevels) {
    for (WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        ResetProbe();
        SettleFixture fixture(kind);
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        CHECK(world.IsSaveSettled());
        REQUIRE(world.SettleForSave());

        auto kept = world.SpawnActor<Actor>();
        auto removed = world.SpawnActor<Actor>();
        REQUIRE(kept && removed);
        auto scene = world.AddComponent<SceneComponent>(kept.Value());
        REQUIRE(scene);
        auto level = world.CreateLevel("Streamed");
        REQUIRE(level);
        SpawnParams inLevel;
        inLevel.level = level.Value();
        auto streamed = world.SpawnActor<Actor>(inLevel);
        REQUIRE(streamed);
        CHECK(world.IsSaveSettled());

        // 파괴 대기 Actor·Component·Level과 미룬 편집 효과가 각각 안전 지점을 깬다.
        auto actorType = fixture.types.Acquire(ObjectTypeIdOf<Actor>());
        REQUIRE(actorType);
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(actorType.Value(), StringView("enabled"), path));
        FieldValue disabled(fixture.allocator);
        disabled.kind = ValueKind::Bool;
        disabled.boolean = false;
        const ObjectHandle targets[] = {kept.Value()};
        REQUIRE(EditField(world.Objects(), world.Access(), targets, path.View(), disabled,
                          EditChangeKind::Committed, EditOrigin::User));
        CHECK(world.DeferredEditEffectCount() == 1);
        CHECK(!world.IsSaveSettled());
        REQUIRE(world.SettleForSave());
        CHECK(world.IsSaveSettled());
        CHECK(world.DeferredEditEffectCount() == 0);

        REQUIRE(world.DestroyComponent(scene.Value()));
        CHECK(!world.IsSaveSettled());
        REQUIRE(world.SettleForSave());
        CHECK(world.IsSaveSettled());
        CHECK(!world.Resolve<SceneComponent>(scene.Value()));

        REQUIRE(world.DestroyActor(removed.Value()));
        CHECK(!world.IsSaveSettled());
        REQUIRE(world.SettleForSave());
        CHECK(world.IsSaveSettled());
        CHECK(world.GetActorLevel(removed.Value()).Error() == ErrorCode::StaleHandle);
        CHECK(world.GetActorLevel(kept.Value()));

        REQUIRE(world.DestroyLevel(level.Value()));
        CHECK(!world.IsSaveSettled());
        REQUIRE(world.SettleForSave());
        CHECK(world.IsSaveSettled());
        CHECK(world.GetActorLevel(streamed.Value()).Error() == ErrorCode::StaleHandle);
        REQUIRE(world.Shutdown());
    }
}

// 파괴 hook이 편집 효과를 다시 쌓고 그 효과의 hook이 다시 파괴를 쌓으면 회차를 되풀이해 모두
// 비운다. MaxSettlePasses 안에 비지 않으면 Busy이고 남은 일은 다음 호출이 이어서 비운다.
TEST(SaveSettle_RepeatsPassesForWorkQueuedByHooks) {
    for (uint32 requeues : {2u, World::MaxSettlePasses}) {
        ResetProbe();
        SettleFixture fixture(WorldKind::Game);
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        auto actorType = fixture.types.Acquire(ObjectTypeIdOf<Actor>());
        REQUIRE(actorType);
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(actorType.Value(), StringView("enabled"), path));
        auto partner = world.SpawnActor<PartnerActor>();
        auto first = world.SpawnActor<RequeueActor>();
        REQUIRE(partner && first);
        probe.allocator = &fixture.allocator;
        probe.enabledPath = &path;
        probe.partner = partner.Value();
        probe.remainingRequeues = requeues;
        probe.partnerArmed = true;

        // 회차 k(2 이상)는 앞 회차가 쌓은 전환을 하고(partner hook이 RequeueActor를 Spawn·파괴),
        // 그 파괴 hook이 다음 전환을 쌓는다 — requeues번 쌓으면 requeues + 1회차에 빈다.
        REQUIRE(world.DestroyActor(first.Value()));
        auto settled = world.SettleForSave();
        if (requeues + 1 <= World::MaxSettlePasses) {
            REQUIRE(settled);
            CHECK(world.IsSaveSettled());
            CHECK(probe.partnerToggles == requeues);
        } else {
            REQUIRE(!settled);
            CHECK(settled.Error() == ErrorCode::Busy);
            CHECK(!world.IsSaveSettled());
            CHECK(world.DeferredEditEffectCount() == 1);
            CHECK(probe.partnerToggles == World::MaxSettlePasses - 1);
            // 쌓기가 멈췄으므로 다음 호출이 남은 전환을 하고 빈다.
            REQUIRE(world.SettleForSave());
            CHECK(world.IsSaveSettled());
            CHECK(probe.partnerToggles == requeues);
        }

        CHECK(probe.remainingRequeues == 0);
        probe.partnerArmed = false;
        REQUIRE(world.Shutdown());
    }
}

// hook 안은 안전 지점이 아니다(IsSaveSettled 거짓, SettleForSave Busy). 수명 단계 밖은 그 오류다.
TEST(SaveSettle_RejectsHooksAndLifecycleOutsideMutation) {
    ResetProbe();
    SettleFixture fixture(WorldKind::Game);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    CHECK(world.SettleForSave().Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Initialize());
    auto nested = world.SpawnActor<NestedSettleActor>();
    REQUIRE(nested);
    REQUIRE(world.DestroyActor(nested.Value()));
    REQUIRE(world.SettleForSave());
    CHECK(probe.nestedRan);
    CHECK(!probe.nestedSettled);
    CHECK(probe.nestedSettle == ErrorCode::Busy);
    CHECK(world.IsSaveSettled());

    // Tick 안 정리 hook도 같다.
    ResetProbe();
    auto ticked = world.SpawnActor<NestedSettleActor>();
    REQUIRE(ticked);
    REQUIRE(world.BeginPlay());
    REQUIRE(world.DestroyActor(ticked.Value()));
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(probe.nestedRan);
    CHECK(probe.nestedSettle == ErrorCode::Busy);

    REQUIRE(world.Shutdown());
    CHECK(world.SettleForSave().Error() == ErrorCode::ShuttingDown);
}

// 파괴 정리 hook이 World API 밖에서 다른 Actor를 파괴해도 같은 호출이 복구까지 마친다(Registry의
// 파괴 요청 목록은 IsSaveSettled가 보지 않으므로 SettleForSave가 정리 뒤 다시 확인한다).
TEST(SaveSettle_RecoversBypassDestroyFromCleanupHooks) {
    ResetProbe();
    SettleFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto owner = world.SpawnActor<Actor>();
    auto victim = world.SpawnActor<Actor>();
    REQUIRE(owner && victim);
    REQUIRE(world.AddComponent<BypassComponent>(owner.Value()));
    probe.bypassVictim = victim.Value();
    REQUIRE(world.DestroyActor(owner.Value()));
    REQUIRE(world.SettleForSave());
    CHECK(probe.bypassVictim.IsNull());
    CHECK(world.IsSaveSettled());
    CHECK(world.GetActorLevel(owner.Value()).Error() == ErrorCode::StaleHandle);
    CHECK(world.GetActorLevel(victim.Value()).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

} // namespace world_save_settle_tests_file
