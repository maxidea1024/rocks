#include "AbilityPreloadTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Gameplay/GameplayTypes.h>

// 효과 에셋을 읽어 사본으로 쓰는 시험과 처음 효과다(Docs/Design/Abilities 3.4절).
namespace rocks::test {

namespace ability_preload_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::PreloadScene;
using ability_test::SetSpec;
using ability_test::StartingSpec;
using ability_test::TestVitalsSet;
using ability_test::VitalKeys;

constexpr EffectDurationPolicy Instant = EffectDurationPolicy::Instant;
constexpr EffectDurationPolicy Infinite = EffectDurationPolicy::Infinite;
// 매니페스트에 없는 에셋이다.
constexpr uint64 MissingPackage = 0x3f;

// 부른 횟수와 마지막 결과다.
struct Finished {
    AbilityTemplateLease::Finished Function() noexcept {
        auto made =
            AbilityTemplateLease::Finished::TryCreate(memory, [this](ErrorCode result) noexcept {
                ++count;
                error = result;
            });
        if (!made) {
            platform::Fatal("Test function could not be made");
        }

        return Move(made.Value());
    }

    SystemAllocator memory;
    uint32 count = 0;
    ErrorCode error = ErrorCode::None;
};

// 수치 묶음과 처음 효과가 있는 컴포넌트를 새 Actor에 붙인다.
ObjectHandle MakeStarting(PreloadScene& scene, Span<const StartingSpec> effects) noexcept {
    const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
    return scene.world.Give(scene.world.Spawn(), Span<const SetSpec>(&vitals, 1), effects);
}

} // namespace

TEST(AbilityPreload_LoadsThenApplies) {
    PreloadScene scene;
    AbilityLogs logs;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    const AssetId buff = PreloadScene::Id(1);
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.world.Abilities(target);

    // 읽지 않은 것은 적용하지 않는다.
    CHECK(abilities.ApplyEffect(scene.Ref(buff)).Error() == ErrorCode::NotReady);
    CHECK(logs.Took(0, 1, "Call Preload"));
    const AbilityTemplateLease lease = scene.Preload(target, buff);
    CHECK(lease.IsValid() && lease.Asset() == buff && !lease.IsFinished() && !lease.IsReady());
    CHECK(!lease.Templates() && lease.Error() == ErrorCode::None);
    CHECK(abilities.ApplyEffect(scene.Ref(buff)).Error() == ErrorCode::NotReady);
    CHECK(logs.Took(0, 1, "Call Preload"));

    scene.Settle();
    CHECK(lease.IsFinished() && lease.IsReady() && lease.Error() == ErrorCode::None);
    CHECK(lease.Templates() == scene.Subsystem().FindTemplates(buff));
    const auto applied = abilities.ApplyEffect(scene.Ref(buff));
    REQUIRE(applied);
    CHECK(applied.Value().outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 110.0f);
    CHECK(logs.Took(0));
}

TEST(AbilityPreload_ReadsTheLevelAndTheContext) {
    PreloadScene scene;
    const ObjectHandle effect = scene.assets.Effect();
    const ObjectHandle table = scene.assets.Table("Amount", 10.0f, 30.0f);
    const ObjectHandle magnitude = scene.assets.Leveled(effect, 1.0f);
    LeveledValue& value = scene.assets.Get<LeveledMagnitude>(magnitude).magnitude;
    scene.assets.Link<LeveledMagnitude>(magnitude, value.table, table);
    value.row = scene.assets.Text("Amount");
    (void)scene.assets.Modifier(effect, "maxHealth", AttributeOp::Add, magnitude);
    scene.assets.Edit(effect).durationPolicy = Infinite;
    scene.Publish();
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.world.Abilities(target);
    const AbilityTemplateLease lease = scene.Preload(target, PreloadScene::Id(1));
    scene.Settle();
    REQUIRE(lease.IsReady());
    REQUIRE(abilities.ApplyEffect(scene.Ref(PreloadScene::Id(1)), 3.0f));
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 130.0f);

    AbilityEffectContext context = abilities.MakeEffectContext();
    context.causer = scene.world.Spawn();
    const ObjectHandle causer = context.causer;
    const auto spec = abilities.MakeEffectSpec(scene.Ref(PreloadScene::Id(1)), 2.0f, Move(context));
    REQUIRE(spec);
    CHECK(spec.Value().Context().causer == causer);
}

TEST(AbilityPreload_SharesOneCopy) {
    PreloadScene scene;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    const AssetId buff = PreloadScene::Id(1);
    const ObjectHandle first = scene.world.MakeWith<TestVitalsSet>();
    const ObjectHandle second = scene.world.MakeWith<TestVitalsSet>();
    AbilityTemplateLease one = scene.Preload(first, buff);
    AbilityTemplateLease two = scene.Preload(second, buff);
    // 하나를 놓아도 다른 쪽은 읽는다.
    one.Reset();
    CHECK(!one.IsValid());
    scene.Settle();
    REQUIRE(two.IsReady());
    CHECK(scene.cooked.io.begun.Size() == 1);
    // 이미 있으면 바로 준비된다.
    one = scene.Preload(first, buff);
    CHECK(one.IsReady() && one.Templates() == two.Templates());

    // lease를 모두 놓아도 붙은 효과가 사본을 쥔다.
    const auto applied = scene.world.Abilities(first).ApplyEffect(scene.Ref(buff));
    REQUIRE(applied);
    const AbilityTemplateSet* const templates = two.Templates().Get();
    one.Reset();
    two.Reset();
    CHECK(scene.Subsystem().FindTemplates(buff).Get() == templates);
    two = scene.Preload(second, buff);
    CHECK(two.IsReady() && two.Templates().Get() == templates);
    two.Reset();
    REQUIRE(scene.world.Abilities(first).RemoveEffect(applied.Value().effect));
    CHECK(!scene.Subsystem().FindTemplates(buff));
    // 사본을 다시 만든다. 에셋이 아직 메모리에 있으면 파일은 다시 읽지 않는다.
    two = scene.Preload(second, buff);
    CHECK(!two.IsFinished());
    scene.Settle();
    CHECK(two.IsReady() && scene.Subsystem().FindTemplates(buff));
}

TEST(AbilityPreload_DroppedLeaseStopsTheLoad) {
    PreloadScene scene;
    AbilityLogs logs;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    const AssetId buff = PreloadScene::Id(1);
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    Finished finished;
    {
        AbilityTemplateLease lease = scene.Preload(target, buff);
        REQUIRE(lease.OnFinished(finished.Function()));
        scene.BeginReading();
        CHECK(scene.cooked.io.begun.Size() == 1 && !lease.IsFinished());
    }

    scene.Settle();
    CHECK(finished.count == 0 && !scene.Subsystem().FindTemplates(buff));
    AbilityTemplateLease again = scene.Preload(target, buff);
    scene.Settle();
    CHECK(again.IsReady() && logs.Took(0));
}

TEST(AbilityPreload_CallsTheFunctionOnce) {
    PreloadScene scene;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    AbilityTemplateLease one = scene.Preload(target, PreloadScene::Id(1));
    AbilityTemplateLease two = scene.Preload(target, PreloadScene::Id(1));
    Finished first;
    Finished second;
    Finished third;
    REQUIRE(one.OnFinished(first.Function()));
    CHECK(one.OnFinished(third.Function()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(two.OnFinished(second.Function()));
    CHECK(two.OnFinished({}).Error() == ErrorCode::InvalidArgument);
    CHECK(AbilityTemplateLease{}.OnFinished(third.Function()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(first.count == 0);
    scene.Settle();
    CHECK(first.count == 1 && first.error == ErrorCode::None && second.count == 1);
    // 이미 끝난 것은 바로 부른다.
    AbilityTemplateLease late = scene.Preload(target, PreloadScene::Id(1));
    REQUIRE(late.OnFinished(third.Function()));
    CHECK(third.count == 1);
    scene.Settle();
    CHECK(first.count == 1 && third.count == 1);
}

// 부른 함수가 자기 lease를 놓고 다른 에셋을 읽어도 된다.
TEST(AbilityPreload_FunctionMayDropTheLease) {
    PreloadScene scene;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    (void)scene.AddMaxHealth(20.0f, Infinite);
    scene.Publish();
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    AbilityTemplateLease lease = scene.Preload(target, PreloadScene::Id(1));
    uint32 calls = 0;
    auto function =
        AbilityTemplateLease::Finished::TryCreate(scene.world.system, [&](ErrorCode) noexcept {
            ++calls;
            lease = scene.Preload(target, PreloadScene::Id(2));
        });
    REQUIRE(function);
    REQUIRE(lease.OnFinished(Move(function.Value())));
    scene.Settle();
    CHECK(calls == 1 && lease.Asset() == PreloadScene::Id(2) && lease.IsReady());
    CHECK(!scene.Subsystem().FindTemplates(PreloadScene::Id(1)));
}

TEST(AbilityPreload_ReadsLinkedEffects) {
    PreloadScene scene;
    const ObjectHandle root = scene.AddMaxHealth(10.0f, Infinite);
    const ObjectHandle spilled = scene.AddMaxHealth(1.0f, Instant);
    AbilityEffect& data = scene.assets.Edit(root);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 1;
    scene.assets.Append<AbilityEffect>(root, data.overflowEffects, spilled);
    scene.Publish();
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    const AbilityTemplateLease lease = scene.Preload(target, PreloadScene::Id(1));
    scene.Settle();
    REQUIRE(lease.IsReady());
    CHECK(lease.Templates()->Effects().Size() == 2);
    REQUIRE(scene.world.Abilities(target).ApplyEffect(scene.Ref(PreloadScene::Id(1))));
    REQUIRE(scene.world.Abilities(target).ApplyEffect(scene.Ref(PreloadScene::Id(1))));
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 111.0f);
}

TEST(AbilityPreload_ReportsWhatItCannotLoad) {
    PreloadScene scene;
    AbilityLogs logs;
    const ObjectHandle broken = scene.assets.Effect();
    // 기간이 없는 Timed다.
    scene.assets.Edit(broken).durationPolicy = EffectDurationPolicy::Timed;
    const AssetId asset = PreloadScene::Id(1);
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.world.Abilities(target);
    // 읽을 곳이 없다.
    CHECK(abilities.Preload(scene.Ref(asset)).Error() == ErrorCode::Unsupported);
    scene.Publish();
    CHECK(abilities.Preload(scene.Ref({})).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.Preload(scene.Ref(PreloadScene::Id(MissingPackage))).Error() ==
          ErrorCode::NotFound);
    CHECK(abilities.ApplyEffect(scene.Ref({})).Error() == ErrorCode::InvalidArgument);
    // 패키지 안의 하위 객체는 효과가 아니다.
    CHECK(abilities.Preload(scene.Ref(asset, "Part")).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.ApplyEffect(scene.Ref(asset, "Part")).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(0));

    AbilityTemplateLease lease = scene.Preload(target, asset);
    Finished finished;
    REQUIRE(lease.OnFinished(finished.Function()));
    scene.Settle();
    CHECK(lease.IsFinished() && !lease.IsReady() && !lease.Templates());
    CHECK(lease.Error() == ErrorCode::InvalidArgument);
    CHECK(finished.count == 1 && finished.error == ErrorCode::InvalidArgument);
    // 효과의 잘못 하나와 읽지 못했다는 것이다.
    CHECK(logs.Took(2, 0, "could not be loaded"));
    // 실패한 것은 다시 읽는다.
    const AbilityTemplateLease again = scene.Preload(target, asset);
    CHECK(!again.IsFinished());
    scene.Settle();
    CHECK(again.IsFinished() && logs.Took(2));
}

TEST(AbilityPreload_ReportsOtherAssetsAndReadErrors) {
    PreloadScene scene;
    AbilityLogs logs;
    (void)scene.assets.Table("Amount", 1.0f, 2.0f);
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    scene.cooked.io.files[1].completeError = ErrorCode::NotFound;
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    const AbilityTemplateLease table = scene.Preload(target, PreloadScene::Id(1));
    const AbilityTemplateLease unreadable = scene.Preload(target, PreloadScene::Id(2));
    scene.Settle();
    CHECK(table.Error() == ErrorCode::TypeMismatch && !table.IsReady());
    CHECK(unreadable.IsFinished() && unreadable.Error() != ErrorCode::None);
    CHECK(logs.Took(2, 0, "could not be loaded"));
}

TEST(AbilityPreload_NeedsAPlayableWorldWithTags) {
    PreloadScene scene;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    AbilityScene editing(WorldKind::Editor);
    CHECK(editing.Abilities(editing.Make()).Preload(scene.Ref(PreloadScene::Id(1))).Error() ==
          ErrorCode::NotReady);
    AbilityScene tagless(WorldKind::Game, false);
    AbilityWorldSubsystem& subsystem = *tagless.world->GetSubsystem<AbilityWorldSubsystem>();
    REQUIRE(subsystem.BindManager(*scene.cooked.manager));
    CHECK(subsystem.Preload(scene.Ref(PreloadScene::Id(1))).Error() == ErrorCode::Unsupported);
}

// 바깥이 AssetManager를 주는 World는 따로 정하지 않아도 읽는다.
TEST(AbilityPreload_UsesTheOuterManager) {
    PreloadScene scene;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    const auto find = [](const void* context, SubsystemKey key) noexcept -> void* {
        return key == SubsystemKeyOf<AssetManager>() ? const_cast<void*>(context) : nullptr;
    };
    AbilityScene other(WorldKind::Game, true, {find, scene.cooked.manager.Get()});
    REQUIRE(other.Ready());
    AbilitySystemComponent& abilities = other.Abilities(other.MakeWith<TestVitalsSet>());
    const auto lease = abilities.Preload(scene.Ref(PreloadScene::Id(1)));
    REQUIRE(lease);
    scene.Settle();
    CHECK(lease.Value().IsReady());
    CHECK(abilities.ApplyEffect(scene.Ref(PreloadScene::Id(1))).IsOk());
}

TEST(AbilityPreload_WorldMayEndFirst) {
    PreloadScene scene;
    AbilityLogs logs;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    (void)scene.AddMaxHealth(20.0f, Infinite);
    scene.Publish();
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    const AbilityTemplateLease ready = scene.Preload(target, PreloadScene::Id(1));
    scene.Settle();
    AbilityTemplateLease reading = scene.Preload(target, PreloadScene::Id(2));
    Finished finished;
    REQUIRE(reading.OnFinished(finished.Function()));
    scene.EndWorld();
    CHECK(ready.IsReady() && ready.Error() == ErrorCode::None);
    CHECK(reading.IsFinished() && !reading.IsReady());
    CHECK(reading.Error() == ErrorCode::ShuttingDown);
    // 늦은 답은 버린다.
    scene.Settle();
    CHECK(finished.count == 0 && !reading.IsReady() && logs.Took(0));
}

// 함수 하나가 World를 끝내면 남은 함수는 부르지 않는다.
TEST(AbilityPreload_FunctionMayEndTheWorld) {
    PreloadScene scene;
    AbilityLogs logs;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    AbilityTemplateLease first = scene.Preload(target, PreloadScene::Id(1));
    AbilityTemplateLease second = scene.Preload(target, PreloadScene::Id(1));
    uint32 calls = 0;
    auto function =
        AbilityTemplateLease::Finished::TryCreate(scene.world.system, [&](ErrorCode) noexcept {
            ++calls;
            scene.EndWorld();
        });
    REQUIRE(function);
    REQUIRE(first.OnFinished(Move(function.Value())));
    Finished finished;
    REQUIRE(second.OnFinished(finished.Function()));
    scene.Settle();
    CHECK(calls == 1 && finished.count == 0 && second.IsReady() && logs.Took(0));
}

TEST(AbilityPreload_AllocationFailureChangesNothing) {
    PreloadScene scene;
    (void)scene.AddMaxHealth(10.0f, Infinite);
    scene.Publish();
    usize attempt = 1;
    for (;; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        auto lease = scene.Subsystem().Preload(scene.Ref(PreloadScene::Id(1)));
        scene.world.memory.DisableFailure();
        if (lease) {
            scene.Settle();
            CHECK(lease.Value().IsReady());
            break;
        }

        CHECK(lease.Error() == ErrorCode::OutOfMemory);
        scene.Settle();
        CHECK(!scene.Subsystem().FindTemplates(PreloadScene::Id(1)));
    }

    CHECK(attempt > 2);
}

// --- 처음 효과 ---

TEST(AbilityStartingEffect_StartsAfterTheLoad) {
    PreloadScene scene;
    AbilityLogs logs;
    (void)scene.AddMaxHealth(50.0f, Instant);
    // 앞의 효과가 바꾼 최대 체력을 읽는다.
    const ObjectHandle fill = scene.assets.Effect();
    (void)scene.assets.Modifier(
        fill, "health", AttributeOp::Override,
        scene.assets.FromAttribute(fill, "maxHealth", AttributeCaptureSide::Target));
    scene.Publish();
    const StartingSpec effects[] = {{PreloadScene::Id(1), 1.0f}, {PreloadScene::Id(2), 1.0f}};
    const ObjectHandle target = MakeStarting(scene, Span<const StartingSpec>(effects, 2));
    AbilitySystemComponent& abilities = scene.world.Abilities(target);
    CHECK(abilities.StartingEffects().Size() == 2 && !abilities.IsReadyToStart());
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 100.0f);
    scene.Settle();
    CHECK(abilities.IsReadyToStart());
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 100.0f);
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 150.0f);
    CHECK(scene.world.Current(target, scene.keys.health) == 150.0f);
    // 한 번만 건다.
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 150.0f && logs.Took(0));
    // 사본을 더 쥐지 않는다.
    CHECK(!scene.Subsystem().FindTemplates(PreloadScene::Id(1)));
}

TEST(AbilityStartingEffect_SkipsWhatCannotLoad) {
    PreloadScene scene;
    AbilityLogs logs;
    const ObjectHandle broken = scene.assets.Effect();
    scene.assets.Edit(broken).durationPolicy = EffectDurationPolicy::Timed;
    (void)scene.AddMaxHealth(20.0f, Infinite);
    scene.Publish();
    const StartingSpec effects[] = {
        {PreloadScene::Id(1)}, {PreloadScene::Id(MissingPackage)}, {}, {PreloadScene::Id(2)}};
    const ObjectHandle target = MakeStarting(scene, Span<const StartingSpec>(effects, 4));
    CHECK(logs.Took(2, 0, "starts without Ability Effect"));
    scene.Settle();
    CHECK(logs.Took(2, 0, "could not be loaded"));
    REQUIRE(scene.world.Frame());
    CHECK(logs.Took(1, 0, "starts without Ability Effect"));
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 120.0f);
}

// 앞 효과가 부른 게임 코드가 컴포넌트를 없애면 남은 것은 걸지 않는다.
TEST(AbilityStartingEffect_StopsWhenTheActorLeaves) {
    PreloadScene scene;
    AbilityLogs logs;
    (void)scene.AddMaxHealth(10.0f, Instant);
    (void)scene.AddMaxHealth(20.0f, Instant);
    scene.Publish();
    const StartingSpec effects[] = {{PreloadScene::Id(1)}, {PreloadScene::Id(2)}};
    const ObjectHandle target = MakeStarting(scene, Span<const StartingSpec>(effects, 2));
    // 읽는 가운데 떠난다.
    const ObjectHandle gone = MakeStarting(scene, Span<const StartingSpec>(effects, 2));
    scene.BeginReading();
    REQUIRE(scene.world.world->DestroyActor(scene.world.Abilities(gone).GetOwner()));
    REQUIRE(scene.world.Frame());
    CHECK(!scene.world.world->Resolve<AbilitySystemComponent>(gone));
    scene.Settle();
    struct Leaving {
        World& world;
        ObjectHandle actor;
        uint32 executed = 0;
    };

    Leaving leaving{*scene.world.world, scene.world.Abilities(target).GetOwner()};
    TestVitalsSet& vitals = scene.world.Attached<TestVitalsSet>(target);
    vitals.hookData = &leaving;
    vitals.executedHook = [](TestVitalsSet& set, const AttributeExecution&) {
        Leaving& data = *static_cast<Leaving*>(set.hookData);
        ++data.executed;
        (void)data.world.DestroyActor(data.actor);
    };
    REQUIRE(scene.world.Frame());
    REQUIRE(scene.world.Frame());
    CHECK(!scene.world.world->Resolve<AbilitySystemComponent>(target));
    CHECK(leaving.executed == 1 && logs.Took(0));
}

TEST(AbilityStartingEffect_ReportsARefusal) {
    PreloadScene scene;
    AbilityLogs logs;
    AbilityEffect& data = scene.assets.Edit(scene.AddMaxHealth(10.0f, Infinite));
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 1;
    data.denyOverflow = true;
    scene.Publish();
    const StartingSpec effects[] = {{PreloadScene::Id(1)}, {PreloadScene::Id(1)}};
    const ObjectHandle target = MakeStarting(scene, Span<const StartingSpec>(effects, 2));
    scene.Settle();
    REQUIRE(scene.world.Frame());
    CHECK(logs.Took(1, 0, "StackOverflow"));
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 110.0f);
}

// 편집 World는 걸지 않고, 게임 규칙을 정하지 않는 클라이언트는 읽지도 않는다.
TEST(AbilityStartingEffect_OnlyTheAuthorityApplies) {
    AbilityLogs logs;
    const StartingSpec effect{PreloadScene::Id(MissingPackage)};
    AbilityScene editing(WorldKind::Editor);
    const ObjectHandle edited =
        editing.Give(editing.Spawn(), {}, Span<const StartingSpec>(&effect, 1));
    CHECK(editing.Abilities(edited).IsReadyToStart() && logs.Took(0));

    for (const NetMode mode : {NetMode::Standalone, NetMode::DedicatedServer, NetMode::Client}) {
        PreloadScene scene;
        (void)scene.AddMaxHealth(10.0f, Infinite);
        scene.Publish();
        ai_cooked::AiAssetWorld game(&scene.assets.env.allocator);
        game.game.netMode = mode;
        game.subsystems[1] = AbilityWorldSubsystem::Type();
        REQUIRE(game.Start(*scene.cooked.manager));
        World& world = game.Current();
        auto* const subsystem = world.GetSubsystem<AbilityWorldSubsystem>();
        REQUIRE(subsystem != nullptr);
        REQUIRE(subsystem->BindManager(*scene.cooked.manager));
        (void)logs.Took(0);
        const auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        (void)ability_test::AddAbilities(world, actor.Value(), {},
                                         Span<const StartingSpec>(&effect, 1));
        CHECK(logs.Took(mode == NetMode::Client ? 0 : 1));
    }
}

} // namespace ability_preload_tests_file

} // namespace rocks::test
