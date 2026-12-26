#include "AbilityPreloadTestSupport.h"

#include <Abilities/IAbilityCueSink.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

// 다시 저장한 효과 에셋을 도는 World가 따라가는 시험이다(Docs/Design/Abilities 3.7절).
namespace rocks::test {

namespace ability_refresh_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AssetVersion;
using ability_test::PreloadScene;
using ability_test::TestVitalsSet;

constexpr EffectDurationPolicy Infinite = EffectDurationPolicy::Infinite;
constexpr EffectDurationPolicy Instant = EffectDurationPolicy::Instant;
// 시험하는 효과의 순서와 id다.
constexpr uint64 Buff = 1;
constexpr uint64 Other = 2;

// 최대 체력을 10 더하는 효과 Buff와 1 더하는 Other를 읽는 장면이다. 다시 저장할 수 있다.
struct RefreshScene : PreloadScene {
    explicit RefreshScene(bool refreshable = true) noexcept {
        (void)AddMaxHealth(10.0f, Infinite);
        (void)AddMaxHealth(1.0f, Infinite);
        cooked.refreshable = refreshable;
        Publish();
        target = world.MakeWith<TestVitalsSet>();
    }

    AbilityTemplateLease Read(uint64 order = Buff) noexcept {
        AbilityTemplateLease lease = Preload(target, Id(order));
        Settle();
        return lease;
    }

    // Buff를 건다. 걸지 못하면 빈 handle이다.
    AbilityEffectHandle Apply() noexcept {
        const auto applied = world.Abilities(target).ApplyEffect(Ref(Id(Buff)));
        return applied ? applied.Value().effect : AbilityEffectHandle{};
    }

    float MaxHealth() noexcept {
        return world.Current(target, keys.maxHealth);
    }

    bool Remove(const AbilityEffectHandle& effect) noexcept {
        return world.Abilities(target).RemoveEffect(effect).IsOk();
    }

    ObjectHandle target;
};

// Buff가 value를 더하는 판이다. Other도 함께 있다.
struct BuffVersion : AssetVersion {
    explicit BuffVersion(float value) noexcept {
        (void)PreloadScene::AddMaxHealthTo(assets, value, Infinite);
        (void)PreloadScene::AddMaxHealthTo(assets, value, Infinite);
    }
};

// 기간이 없는 Timed라 쓸 수 없는 판이다.
struct BrokenVersion : AssetVersion {
    BrokenVersion() noexcept {
        assets.Edit(assets.Effect()).durationPolicy = EffectDurationPolicy::Timed;
    }
};

// 미리 읽으라고 받은 신호의 태그 수다.
class PreloadCounter final : public IAbilityCueSink {
public:
    void HandleCue(World&, const AbilityCueNotice&) noexcept override {
    }

    void PreloadCues(const tags::TagIdSet& tags) noexcept override {
        ++calls;
        last = tags.Count();
    }

    uint32 calls = 0;
    usize last = 0;
};

} // namespace

TEST(AbilityRefresh_NewApplicationsUseTheNewVersion) {
    BuffVersion next(25.0f);
    RefreshScene scene;
    AbilityLogs logs;
    AbilityTemplateLease lease = scene.Preload(scene.target, PreloadScene::Id(Buff));
    uint32 finished = 0;
    auto count = AbilityTemplateLease::Finished::TryCreate(scene.world.system,
                                                           [&](ErrorCode) noexcept { ++finished; });
    REQUIRE(count);
    REQUIRE(lease.OnFinished(Move(count.Value())));
    scene.Settle();
    const auto old = lease.Templates();
    const auto spec =
        scene.world.Abilities(scene.target).MakeEffectSpec(scene.Ref(PreloadScene::Id(Buff)), 1.0f);
    REQUIRE(spec);
    REQUIRE(!scene.Apply().IsNull());
    CHECK(scene.MaxHealth() == 110.0f);

    next.Refresh(scene, Buff);
    // 붙은 효과와 만들어 둔 적용 값은 옛 값이다.
    CHECK(scene.MaxHealth() == 110.0f);
    REQUIRE(scene.world.Abilities(scene.target).ApplyEffect(spec.Value()));
    CHECK(scene.MaxHealth() == 120.0f);
    CHECK(lease.IsReady() && lease.Templates() && lease.Templates() != old);
    CHECK(lease.Templates() == scene.Subsystem().FindTemplates(PreloadScene::Id(Buff)));
    REQUIRE(!scene.Apply().IsNull());
    CHECK(scene.MaxHealth() == 145.0f);
    CHECK(finished == 1 && logs.Took(0));

    // 나중에 읽는 쪽도 같은 새 사본을 받는다.
    CHECK(scene.Read().Templates() == lease.Templates());
}

// 새 판을 다 읽기 전에는 옛 판이다.
TEST(AbilityRefresh_KeepsTheOldVersionWhileReading) {
    BuffVersion next(25.0f);
    RefreshScene scene;
    const AbilityTemplateLease lease = scene.Read();
    const auto old = lease.Templates();
    next.Save(scene, Buff);
    REQUIRE(scene.world.Frame());
    scene.BeginReading();
    CHECK(lease.IsReady() && lease.Templates() == old);
    REQUIRE(!scene.Apply().IsNull());
    CHECK(scene.MaxHealth() == 110.0f);
    scene.Settle();
    CHECK(lease.Templates() != old);
}

// 옛 사본을 붙은 효과만 쥐고 있어도 저장한 뒤 에셋으로 적용할 수 있다.
TEST(AbilityRefresh_NewVersionLivesAsLongAsTheOldOne) {
    BuffVersion next(25.0f);
    BuffVersion last(40.0f);
    RefreshScene scene;
    AbilityTemplateLease lease = scene.Read();
    const AbilityEffectHandle first = scene.Apply();
    REQUIRE(!first.IsNull());
    lease.Reset();
    const auto find = [&]() noexcept {
        return scene.Subsystem().FindTemplates(PreloadScene::Id(Buff));
    };

    next.Refresh(scene, Buff);
    REQUIRE(scene.world.Frame());
    CHECK(static_cast<bool>(find()));
    const AbilityEffectHandle second = scene.Apply();
    REQUIRE(!second.IsNull());
    CHECK(scene.MaxHealth() == 135.0f);

    // 옛것이 사라진 뒤에는 쓰는 것이 새 사본을 쥔다.
    REQUIRE(scene.Remove(first) && scene.world.Frame());
    CHECK(static_cast<bool>(find()));
    REQUIRE(scene.Remove(second) && scene.world.Frame());
    CHECK(!find());

    // 새 사본을 쓴 것이 없으면 옛것과 함께 사라진다.
    lease = scene.Read();
    const AbilityEffectHandle third = scene.Apply();
    REQUIRE(!third.IsNull());
    lease.Reset();
    last.Refresh(scene, Buff);
    CHECK(static_cast<bool>(find()));
    REQUIRE(scene.Remove(third) && scene.world.Frame());
    CHECK(!find());
}

TEST(AbilityRefresh_BrokenVersionKeepsTheOldOne) {
    BrokenVersion broken;
    BuffVersion next(25.0f);
    RefreshScene scene;
    AbilityLogs logs;
    const AbilityTemplateLease lease = scene.Read();
    const auto old = lease.Templates();
    broken.Refresh(scene, Buff);
    // 효과의 잘못 하나와 새 판을 쓰지 못한다는 것이다.
    CHECK(logs.Took(2, 0, "previous version stays"));
    CHECK(lease.IsReady() && lease.Error() == ErrorCode::None && lease.Templates() == old);
    // 바뀐 것이 없으면 다시 읽지 않는다.
    REQUIRE(scene.world.Frame());
    scene.Settle();
    CHECK(logs.Took(0));

    // 무엇이든 저장하면 다시 해 본다. 까닭이 다른 에셋에 있을 수 있다.
    next.Refresh(scene, Other);
    CHECK(logs.Took(2, 0, "previous version stays") && lease.Templates() == old);

    next.Refresh(scene, Buff);
    CHECK(logs.Took(0) && lease.Templates() != old);
    REQUIRE(!scene.Apply().IsNull());
    CHECK(scene.MaxHealth() == 125.0f);
}

// 가리키는 효과만 저장해도 뿌리의 사본을 다시 만든다.
TEST(AbilityRefresh_LinkedEffectRefreshesTheRoot) {
    const auto fill = [](ability_test::EffectScene& assets, float spilled) noexcept {
        const ObjectHandle root = PreloadScene::AddMaxHealthTo(assets, 10.0f, Infinite);
        const ObjectHandle linked = PreloadScene::AddMaxHealthTo(assets, spilled, Instant);
        AbilityEffect& data = assets.Edit(root);
        data.stacking = EffectStacking::ByTarget;
        data.stackLimit = 1;
        assets.Append<AbilityEffect>(root, data.overflowEffects, linked);
    };
    AssetVersion next;
    fill(next.assets, 5.0f);
    PreloadScene scene;
    fill(scene.assets, 1.0f);
    scene.cooked.refreshable = true;
    scene.Publish();
    const ObjectHandle target = scene.world.MakeWith<TestVitalsSet>();
    const AbilityTemplateLease lease = scene.Preload(target, PreloadScene::Id(Buff));
    scene.Settle();
    REQUIRE(lease.IsReady());
    next.Refresh(scene, Other);
    AbilitySystemComponent& abilities = scene.world.Abilities(target);
    REQUIRE(abilities.ApplyEffect(scene.Ref(PreloadScene::Id(Buff))));
    REQUIRE(abilities.ApplyEffect(scene.Ref(PreloadScene::Id(Buff))));
    CHECK(scene.world.Current(target, scene.keys.maxHealth) == 115.0f);
}

// 처음 읽는 동안 저장해도, 새 판을 읽는 동안 또 저장해도 마지막 것을 쓴다.
TEST(AbilityRefresh_LastSaveWins) {
    BuffVersion second(25.0f);
    BuffVersion third(40.0f);
    BuffVersion fourth(60.0f);
    RefreshScene scene;
    AbilityLogs logs;
    const AbilityTemplateLease lease = scene.Preload(scene.target, PreloadScene::Id(Buff));
    scene.BeginReading();
    second.Save(scene, Buff);
    scene.Settle();
    REQUIRE(lease.IsReady() && scene.world.Frame());
    scene.Settle();
    REQUIRE(!scene.Apply().IsNull());
    CHECK(scene.MaxHealth() == 125.0f);

    third.Save(scene, Buff);
    REQUIRE(scene.world.Frame());
    scene.BeginReading();
    fourth.Save(scene, Buff);
    REQUIRE(scene.world.Frame());
    scene.Settle();
    REQUIRE(scene.world.Frame());
    scene.Settle();
    REQUIRE(!scene.Apply().IsNull());
    CHECK(scene.MaxHealth() == 185.0f && logs.Took(0));
}

// 멈춘 동안에도 따라간다.
TEST(AbilityRefresh_FollowsWhilePaused) {
    BuffVersion next(25.0f);
    RefreshScene scene;
    const AbilityTemplateLease lease = scene.Read();
    const auto old = lease.Templates();
    scene.world.world->SetPaused(true);
    next.Refresh(scene, Buff);
    CHECK(lease.Templates() && lease.Templates() != old);
}

// 새 판이 보낼 연출도 미리 읽게 한다.
TEST(AbilityRefresh_PreloadsTheNewCues) {
    AssetVersion next;
    const ObjectHandle effect = PreloadScene::AddMaxHealthTo(next.assets, 25.0f, Infinite);
    const ObjectHandle cue = next.assets.Sub<EffectCue>(effect);
    next.assets.AddTag(next.assets.Get<EffectCue>(cue).tags, "Team");
    next.assets.Append<AbilityEffect>(effect, next.assets.Edit(effect).cues, cue);
    RefreshScene scene;
    PreloadCounter cues;
    REQUIRE(scene.Subsystem().SetCueSink(cues));
    const AbilityTemplateLease lease = scene.Read();
    CHECK(cues.calls == 0);
    next.Refresh(scene, Buff);
    CHECK(cues.calls == 1 && cues.last == 1);
    scene.Subsystem().ClearCueSink(cues);
}

// 새 판으로 바뀌지 않는 곳에서는 사본을 만들면 에셋을 놓는다.
TEST(AbilityRefresh_HoldsTheAssetOnlyWhenItCanChange) {
    for (const bool refreshable : {false, true}) {
        RefreshScene scene(refreshable);
        AssetManager& manager = *scene.cooked.manager;
        CHECK(manager.CanRefreshAssets() == refreshable);
        AbilityTemplateLease lease = scene.Read();
        REQUIRE(lease.IsReady());
        scene.Settle();
        CHECK(manager.AcquireResidentLease(PreloadScene::Id(Buff)).IsOk() == refreshable);

        // 사본이 사라지면 에셋도 놓는다.
        lease.Reset();
        REQUIRE(scene.world.Frame());
        scene.Settle();
        CHECK(manager.AcquireResidentLease(PreloadScene::Id(Buff)).Error() == ErrorCode::NotReady);
    }
}

TEST(AbilityRefresh_WorldMayEndWhileReading) {
    BuffVersion next(25.0f);
    RefreshScene scene;
    AbilityLogs logs;
    const AbilityTemplateLease lease = scene.Read();
    const auto old = lease.Templates();
    next.Save(scene, Buff);
    REQUIRE(scene.world.Frame());
    scene.BeginReading();
    scene.EndWorld();
    scene.Settle();
    CHECK(lease.IsReady() && lease.Templates() == old && logs.Took(0));
}

// 할당에 실패하면 옛 판으로 남고, 다음에 무엇이든 저장하면 다시 해 본다.
TEST(AbilityRefresh_AllocationFailureKeepsTheOldVersion) {
    BuffVersion next(25.0f);
    RefreshScene scene;
    AbilityLogs logs;
    const AbilityTemplateLease lease = scene.Read();
    usize kept = 0;
    bool hasFailed = true;
    for (uint64 attempt = 1; hasFailed; ++attempt) {
        const auto old = lease.Templates();
        next.Save(scene, Buff);
        scene.world.memory.FailOnAttempt(attempt);
        const bool ticked = scene.world.Frame();
        scene.Settle();
        hasFailed = scene.world.memory.Attempts() >= attempt;
        scene.world.memory.DisableFailure();
        CHECK(ticked);
        // 새 판과 관계없는 할당이 실패하면 바로 바뀐다.
        if (lease.Templates() == old) {
            ++kept;
            CHECK(hasFailed && logs.Took(1, 0, "OutOfMemory"));
            next.Save(scene, Other);
            REQUIRE(scene.world.Frame());
            scene.Settle();
            CHECK(lease.Templates() != old);
        } else if (hasFailed) {
            // 도는 능력에 주는 일이 실패했으면 다음 프레임에 다시 한다.
            (void)logs.logs.Pump();
            const uint32 told = logs.sink.errors;
            CHECK(told == 0 || logs.Took(1, 0, "could not be given to the running abilities"));
            REQUIRE(scene.world.Frame());
        }

        CHECK(logs.Took(0));
    }

    CHECK(kept > 2);
    REQUIRE(!scene.Apply().IsNull());
    CHECK(scene.MaxHealth() == 125.0f);
}

} // namespace ability_refresh_tests_file

} // namespace rocks::test
