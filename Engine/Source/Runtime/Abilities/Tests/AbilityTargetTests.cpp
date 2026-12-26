#include "AbilityActiveTestSupport.h"
#include "AbilityListTestSupport.h"

#include <AbilitiesTestFixtures/TestAbilityOwnerActor.generated.h>
#include <AbilitiesTestFixtures/TestAbilityOwnerActor.h>
#include <Abilities/AbilityActivationContext.h>
#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilityTargetActors.generated.h>
#include <Abilities/AbilityTargetActors.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/AbilityTargetLocation.generated.h>
#include <Abilities/AbilityTargetLocation.h>
#include <Abilities/AttributeInitial.generated.h>
#include <Abilities/AttributeInitial.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Abilities/FilterAbilityTargets.h>
#include <Abilities/FindAbilitySystem.h>
#include <Base/InitializerList.h>
#include <World/Physics/HitResult.generated.h>

// 대상 자료와 그 적용, 거르기의 시험이다(Docs/Design/Abilities 7.3절).
namespace rocks::test {

namespace ability_target_tests_file {

namespace {

using abilities_fixture::TestAbilityOwnerActor;
using ability_test::AbilityListScene;
using ability_test::ActiveScene;
using ability_test::InitialValue;
using ability_test::SetSpec;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestVitalsSet;

// 대상 하나에 주는 변경의 크기다.
constexpr float Damage = -10.0f;

void AddActors(AbilityTargetData& data, std::initializer_list<ObjectHandle> actors,
               const Optional<Vec3d>& origin = {}) noexcept {
    if (!data.AddActors(Span<const ObjectHandle>(actors.begin(), actors.size()), origin)) {
        platform::Fatal("Test targets could not be added");
    }
}

// 게임이 만든 항목을 대신한다.
AttributeInitial OwnItem(float value = 0.0f) noexcept {
    AttributeInitial item;
    item.value = value;
    return item;
}

HitResult HitOn(ObjectHandle actor, double x = 0.0) noexcept {
    HitResult hit;
    hit.actor = actor;
    hit.impactPoint = Vec3d(x, 0.0, 0.0);
    hit.traceStart = Vec3d(x, 1.0, 0.0);
    hit.blockingHit = true;
    return hit;
}

void AddHit(AbilityTargetData& data, const HitResult& hit) noexcept {
    if (!data.AddHit(hit)) {
        platform::Fatal("Test hit could not be added");
    }
}

// 목록에 든 Actor를 순서대로 편 것이 정확히 expected인지다. Actor가 아닌 항목은 빈 handle이다.
bool Holds(const AbilityTargetData& data, std::initializer_list<ObjectHandle> expected) noexcept {
    const ObjectHandle* next = expected.begin();
    const auto took = [&](ObjectHandle actor) noexcept {
        return next != expected.end() && *next++ == actor;
    };
    for (usize index = 0; index < data.Size(); ++index) {
        const auto* const chosen = data.Find<AbilityTargetActors>(index);
        if (chosen == nullptr) {
            const HitResult* const hit = data.Find<HitResult>(index);
            if (!took(hit != nullptr ? hit->actor : ObjectHandle{})) {
                return false;
            }

            continue;
        }

        for (const WeakObjectRef<Actor>& actor : chosen->actors) {
            if (!took(actor.Handle())) {
                return false;
            }
        }
    }

    return next == expected.end();
}

struct TargetScene : ActiveScene {
    TargetScene() noexcept {
        Change(effect, "health", AttributeOp::Add, Damage);
        sourceActor = Source().OwnerActor();
        targetActor = Target().OwnerActor();
    }

    // 체력이 있는 새 Actor다.
    ObjectHandle Victim() noexcept {
        const ObjectHandle actor = world.Spawn();
        const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
        (void)world.Give(actor, Span<const SetSpec>(&vitals, 1));
        return actor;
    }

    float HealthOf(ObjectHandle actor) noexcept {
        return world.Current(FindAbilitySystem(*world.world, actor), keys.health);
    }

    void Destroy(ObjectHandle actor) noexcept {
        if (!world.world->DestroyActor(actor)) {
            platform::Fatal("Test actor could not be destroyed");
        }
    }

    ObjectHandle SpawnSpecial() noexcept {
        const auto spawned = world.world->SpawnActor<TestAbilityOwnerActor>();
        if (!spawned) {
            platform::Fatal("Test actor could not be spawned");
        }

        return spawned.Value();
    }

    AbilityTargetData Filtered(const AbilityTargetData& data, const AbilityTargetFilter& filter,
                               ObjectHandle self = {}) noexcept {
        auto filtered = FilterAbilityTargets(*world.world, data, filter, self);
        if (!filtered) {
            platform::Fatal("Test targets could not be filtered");
        }

        return Move(filtered.Value());
    }

    ObjectHandle sourceActor;
    ObjectHandle targetActor;
};

} // namespace

// 항목은 넣은 순서와 형식 그대로 읽힌다.
TEST(AbilityTargets_KeepWhatIsAdded) {
    TargetScene scene;
    AbilityTargetData data(*scene.world.world);
    CHECK(data.IsEmpty() && data.Find<HitResult>(0) == nullptr);
    AddActors(data, {scene.sourceActor, scene.targetActor}, Vec3d(1.0, 2.0, 3.0));
    AddHit(data, HitOn(scene.targetActor, 4.0));
    REQUIRE(data.AddLocation(Vec3d(5.0, 0.0, 0.0), Vec3d(6.0, 0.0, 0.0)));
    REQUIRE(data.Add(OwnItem(7.0f)));

    REQUIRE(data.Size() == 4 && data.Items().Size() == 4);
    const auto* const actors = data.Find<AbilityTargetActors>(0);
    REQUIRE(actors != nullptr && actors->actors.Size() == 2);
    CHECK(actors->actors[0].Handle() == scene.sourceActor);
    CHECK(actors->actors[1].Handle() == scene.targetActor);
    CHECK(actors->origin.HasValue() && actors->origin.Value() == Vec3d(1.0, 2.0, 3.0));
    const HitResult* const hit = data.Find<HitResult>(1);
    REQUIRE(hit != nullptr);
    CHECK(hit->actor == scene.targetActor && hit->impactPoint == Vec3d(4.0, 0.0, 0.0));
    const auto* const place = data.Find<AbilityTargetLocation>(2);
    REQUIRE(place != nullptr);
    CHECK(place->origin == Vec3d(5.0, 0.0, 0.0) && place->location == Vec3d(6.0, 0.0, 0.0));
    const auto* const own = data.Find<AttributeInitial>(3);
    CHECK(own != nullptr && own->value == 7.0f);
    // 다른 형식과 없는 번호다.
    CHECK(data.Find<HitResult>(0) == nullptr && data.Find<AbilityTargetActors>(1) == nullptr);
    CHECK(data.Find<AttributeInitial>(4) == nullptr);
}

// 사본은 원본과 따로다. 어느 할당이 실패해도 목록은 온전하다.
TEST(AbilityTargets_CloneAndFailedAllocations) {
    TargetScene scene;
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {scene.targetActor});
    AddHit(data, HitOn(scene.sourceActor));
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        auto cloned = data.TryClone();
        const auto added =
            cloned ? cloned.Value().AddActors(Span<const ObjectHandle>(&scene.sourceActor, 1))
                   : Result<void>::Failure(cloned.Error());
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        REQUIRE(finished || added.Error() == ErrorCode::OutOfMemory);
        CHECK(Holds(data, {scene.targetActor, scene.sourceActor}));
        failures += finished ? 0u : 1u;
        if (cloned) {
            CHECK(cloned.Value().Size() == (added ? 3u : 2u));
            CHECK(cloned.Value().Find<HitResult>(1)->actor == scene.sourceActor);
        }
    }

    CHECK(failures >= 4 && data.Size() == 2);
}

// 능력 체계가 없거나 사라진 Actor, 자리뿐인 항목, 게임의 항목은 넘어간다. 두 번 든 Actor는 두 번
// 받는다.
TEST(AbilityTargets_ApplyToEachActor) {
    TargetScene scene;
    const ObjectHandle other = scene.Victim();
    const ObjectHandle gone = scene.Victim();
    const ObjectHandle plain = scene.world.Spawn();
    REQUIRE(scene.world.Frame());
    scene.Destroy(gone);
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {scene.targetActor, gone, ObjectHandle{}, plain, other});
    AddHit(data, HitOn(other));
    AddHit(data, HitOn({}));
    REQUIRE(data.AddLocation(Vec3d{}, Vec3d{}));
    REQUIRE(data.Add(OwnItem()));

    Array<AbilityEffectHandle> attached(scene.world.system);
    const auto applied = scene.Source().ApplyEffectToTargets(data, scene.Spec(), &attached);
    REQUIRE(applied);
    CHECK(applied.Value() == 3 && attached.IsEmpty());
    CHECK(scene.Health() == 90.0f && scene.HealthOf(other) == 80.0f);
    CHECK(scene.HealthOf(scene.sourceActor) == 100.0f);
    // 빈 목록이다.
    const auto none =
        scene.Source().ApplyEffectToTargets(AbilityTargetData(*scene.world.world), scene.Spec());
    CHECK(none && none.Value() == 0);
}

// 붙은 효과를 앞에 있던 것 뒤에 더한다. 받지 않은 대상은 세지 않는다.
TEST(AbilityTargets_ReturnAttachedEffects) {
    TargetScene scene;
    const ObjectHandle other = scene.Victim();
    REQUIRE(scene.world.Frame());
    scene.MakeInfinite(scene.effect);
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).application.ignored,
                        "Team");
    REQUIRE(scene.Target().AddLooseTag(scene.world.Tag("Team")));
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {scene.targetActor, other, scene.sourceActor});
    Array<AbilityEffectHandle> attached(scene.world.system);
    REQUIRE(attached.TryPushBack(AbilityEffectHandle{}));
    const auto applied = scene.Source().ApplyEffectToTargets(data, scene.Spec(), &attached);
    REQUIRE(applied && applied.Value() == 2 && attached.Size() == 3);
    CHECK(attached[0].IsNull());
    CHECK(attached[1].Component() == FindAbilitySystem(*scene.world.world, other));
    CHECK(attached[2].Component() == scene.source);
    CHECK(scene.Count() == 0 && scene.HealthOf(other) == 90.0f);
    CHECK(scene.Source().RemoveEffect(attached[2]) && scene.HealthOf(scene.sourceActor) == 100.0f);
}

// 맞은 자리와 시작점은 대상마다 다르다. 앞 대상의 것이 남지 않는다. spec은 그대로다.
TEST(AbilityTargets_WriteTheHitIntoTheContext) {
    TargetScene scene;
    scene.MakeInfinite(scene.effect);
    AbilityTargetData data(*scene.world.world);
    AddHit(data, HitOn(scene.targetActor, 4.0));
    AddActors(data, {scene.targetActor}, Vec3d(7.0, 0.0, 0.0));
    AddActors(data, {scene.targetActor});
    AbilityEffectSpec spec = scene.Spec();
    Array<AbilityEffectHandle> attached(scene.world.system);
    REQUIRE(scene.Source().ApplyEffectToTargets(data, spec, &attached));
    REQUIRE(attached.Size() == 3);
    const auto context = [&](usize index) noexcept -> const AbilityEffectContext& {
        return *scene.Target().EffectContext(attached[index]);
    };
    REQUIRE(context(0).hit.HasValue() && context(0).origin.HasValue());
    CHECK(context(0).hit.Value().impactPoint == Vec3d(4.0, 0.0, 0.0));
    CHECK(context(0).origin.Value() == Vec3d(4.0, 1.0, 0.0));
    CHECK(!context(1).hit.HasValue() && context(1).origin.HasValue());
    CHECK(context(1).origin.Value() == Vec3d(7.0, 0.0, 0.0));
    CHECK(!context(2).hit.HasValue() && !context(2).origin.HasValue());
    CHECK(!spec.Context().hit.HasValue() && !spec.Context().origin.HasValue());

    // 게임이 미리 넣은 것은 지킨다.
    spec.Context().hit = HitOn({}, 8.0);
    spec.Context().origin = Vec3d(9.0, 0.0, 0.0);
    attached.Clear();
    REQUIRE(scene.Source().ApplyEffectToTargets(data, spec, &attached));
    REQUIRE(attached.Size() == 3);
    for (usize index = 0; index < attached.Size(); ++index) {
        REQUIRE(context(index).hit.HasValue() && context(index).origin.HasValue());
        CHECK(context(index).hit.Value().impactPoint == Vec3d(8.0, 0.0, 0.0));
        CHECK(context(index).origin.Value() == Vec3d(9.0, 0.0, 0.0));
    }
}

// 한 대상의 알림이 다른 대상과 쓰는 쪽, 목록을 없애도 남은 대상은 받는다.
TEST(AbilityTargets_SurviveWhatTheyCause) {
    TargetScene scene;
    const ObjectHandle doomed = scene.Victim();
    const ObjectHandle last = scene.Victim();
    REQUIRE(scene.world.Frame());
    Optional<AbilityTargetData> data(AbilityTargetData(*scene.world.world));
    AddActors(data.Value(), {scene.targetActor, doomed, last});
    const AbilityEffectSpec spec = scene.Spec();
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::Executed) {
                data.Reset();
                scene.Destroy(doomed);
                CHECK(scene.world.world->DestroyComponent(scene.source));
                CHECK(scene.world.world->Settle());
            }
        });
    const auto applied = scene.Source().ApplyEffectToTargets(data.Value(), spec);
    CHECK(applied && applied.Value() == 2 && !data.HasValue());
    CHECK(scene.Health() == 90.0f && scene.HealthOf(last) == 90.0f);
}

// 적용하는 도중에 떠난 대상은 사라진 Actor와 같다. 오류가 아니고 나머지는 받는다.
TEST(AbilityTargets_SkipWhoLeavesWhileReceiving) {
    TargetScene scene;
    const ObjectHandle last = scene.Victim();
    REQUIRE(scene.world.Frame());
    const ObjectHandle shield = scene.assets.Effect();
    (void)scene.MakeInfinite(shield);
    EffectImmunity& immunity = scene.assets.AddRule<EffectImmunity>(shield);
    scene.assets.AddTag(scene.assets.AddQuery(immunity.queries).assetTags.required, "Team");
    CHECK(scene.Apply(scene.SpecOf(shield, scene.source)).outcome ==
          AbilityEffectOutcome::Attached);
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(scene.effect).tags, "Team");
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::Blocked) {
                scene.LeaveNow();
            }
        });
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {scene.targetActor, last});
    const auto applied = scene.Source().ApplyEffectToTargets(data, scene.Spec());
    CHECK(applied && applied.Value() == 1 && scene.HealthOf(last) == 90.0f);
}

// 고르다 실패하면 아무도 받지 않는다. 적용하다 실패하면 나머지는 받고 처음 오류를 돌려준다. 붙은
// 것은 오류여도 적혀 있다.
TEST(AbilityTargets_ReportFailures) {
    TargetScene scene;
    scene.MakeInfinite(scene.effect);
    const ObjectHandle other = scene.Victim();
    REQUIRE(scene.world.Frame());
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {scene.targetActor, other});
    const AbilityEffectSpec spec = scene.Spec();
    const float health = scene.Health();
    const float otherHealth = scene.HealthOf(other);
    Array<AbilityEffectHandle> attached(scene.world.system);
    bool finished = false;
    bool sawNone = false;
    bool sawOne = false;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Source().ApplyEffectToTargets(data, spec, &attached);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        const bool hurt = scene.Health() != health;
        const bool otherHurt = scene.HealthOf(other) != otherHealth;
        CHECK(attached.Size() == (hurt ? 1u : 0u) + (otherHurt ? 1u : 0u));
        for (const AbilityEffectHandle& effect : attached) {
            CHECK(scene.world.Abilities(effect.Component()).RemoveEffect(effect));
        }

        attached.Clear();
        REQUIRE(scene.Health() == health && scene.HealthOf(other) == otherHealth);
        if (applied) {
            CHECK(applied.Value() == 2 && hurt && otherHurt);
            continue;
        }

        REQUIRE(!finished && applied.Error() == ErrorCode::OutOfMemory);
        // 한 번만 실패했으므로 둘 다 빠졌다면 고르다 실패한 것이다.
        CHECK(!hurt || !otherHurt);
        sawNone = sawNone || (!hurt && !otherHurt);
        sawOne = sawOne || hurt != otherHurt;
    }

    CHECK(sawNone && sawOne);
}

// 자신, 클래스, 뒤집기다.
TEST(AbilityTargets_FilterBySelfAndClass) {
    TargetScene scene;
    const ObjectHandle self = scene.sourceActor;
    const ObjectHandle special = scene.SpawnSpecial();
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {self, special, scene.targetActor}, Vec3d(1.0, 0.0, 0.0));
    AddHit(data, HitOn(self));

    AbilityTargetFilter filter;
    CHECK(Holds(scene.Filtered(data, filter, self), {self, special, scene.targetActor, self}));
    filter.self = AbilityTargetSelf::OnlySelf;
    CHECK(Holds(scene.Filtered(data, filter, self), {self, self}));
    filter.self = AbilityTargetSelf::ExceptSelf;
    const AbilityTargetData others = scene.Filtered(data, filter, self);
    CHECK(Holds(others, {special, scene.targetActor}) && others.Size() == 1);
    CHECK(others.Find<AbilityTargetActors>(0)->origin.HasValue());

    filter.requiredClass = ClassRef<Actor>::Of<TestAbilityOwnerActor>();
    CHECK(Holds(scene.Filtered(data, filter, self), {special}));
    // 둘에 모두 맞는 것만 빠진다.
    filter.reversed = true;
    CHECK(Holds(scene.Filtered(data, filter, self), {self, scene.targetActor, self}));
    filter.reversed = false;
    filter.self = AbilityTargetSelf::Any;
    filter.requiredClass = ClassRef<Actor>::Of<Actor>();
    CHECK(Holds(scene.Filtered(data, filter, self), {self, special, scene.targetActor, self}));

    filter.requiredClass = ClassRef<Actor>(Guid{1, 1});
    CHECK(FilterAbilityTargets(*scene.world.world, data, filter, self).Error() ==
          ErrorCode::NotFound);
}

// 되풀이된 Actor는 항목이 달라도 먼저 나온 것만 남는다. 사라진 Actor는 뒤집어도 빠진다.
TEST(AbilityTargets_FilterRepeatedAndGone) {
    TargetScene scene;
    const ObjectHandle gone = scene.Victim();
    REQUIRE(scene.world.Frame());
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {scene.targetActor, gone, scene.targetActor, ObjectHandle{}});
    AddHit(data, HitOn(scene.targetActor));
    AddHit(data, HitOn(scene.sourceActor, 1.0));
    AddHit(data, HitOn(scene.sourceActor, 2.0));
    AddActors(data, {gone});
    AddHit(data, HitOn(gone));
    scene.Destroy(gone);

    AbilityTargetFilter filter;
    CHECK(Holds(scene.Filtered(data, filter),
                {scene.targetActor, scene.targetActor, scene.targetActor, scene.sourceActor,
                 scene.sourceActor}));
    filter.unique = true;
    const AbilityTargetData once = scene.Filtered(data, filter);
    CHECK(Holds(once, {scene.targetActor, scene.sourceActor}) && once.Size() == 2);
    CHECK(once.Find<HitResult>(1)->impactPoint == Vec3d(1.0, 0.0, 0.0));
    filter.reversed = true;
    CHECK(scene.Filtered(data, filter).IsEmpty());
    CHECK(data.Size() == 6);
}

// 벽은 조건을 정했을 때만 맞지 않는다. 자리와 게임의 항목은 늘 남는다.
TEST(AbilityTargets_FilterKeepsPlaces) {
    TargetScene scene;
    AbilityTargetData data(*scene.world.world);
    AddHit(data, HitOn({}));
    AddHit(data, HitOn({}));
    REQUIRE(data.AddLocation(Vec3d{}, Vec3d{}));
    REQUIRE(data.Add(OwnItem(7.0f)));

    AbilityTargetFilter filter;
    filter.unique = true;
    CHECK(scene.Filtered(data, filter).Size() == 4);
    filter.self = AbilityTargetSelf::ExceptSelf;
    const AbilityTargetData places = scene.Filtered(data, filter);
    REQUIRE(places.Size() == 2);
    CHECK(places.Find<AbilityTargetLocation>(0) != nullptr);
    REQUIRE(places.Find<AttributeInitial>(1) != nullptr);
    CHECK(places.Find<AttributeInitial>(1)->value == 7.0f);
    filter.reversed = true;
    CHECK(scene.Filtered(data, filter).Size() == 4);
}

// 거르다가 어느 할당이 실패해도 반쪽 목록을 주지 않는다.
TEST(AbilityTargets_FilterReportsFailedAllocations) {
    TargetScene scene;
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {scene.targetActor, scene.sourceActor, scene.targetActor});
    AddHit(data, HitOn(scene.sourceActor));
    REQUIRE(data.AddLocation(Vec3d{}, Vec3d{}));
    AbilityTargetFilter filter;
    filter.unique = true;
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto filtered = FilterAbilityTargets(*scene.world.world, data, filter, {});
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        REQUIRE(finished || filtered.Error() == ErrorCode::OutOfMemory);
        failures += finished ? 0u : 1u;
        CHECK(!finished || (filtered && filtered.Value().Size() == 2));
    }

    CHECK(failures >= 4 && data.Size() == 3);
}

// 적용을 부른 시작이 끝나면 남은 대상은 받지 않고, 끝나게 한 대상에 붙은 것도 뗀다. 곧바로 다시
// 시작해도 그렇다. 돌지 않는 능력이 부르면 모두 받는다.
TEST(AbilityTargets_StopWhenTheRunEnds) {
    for (const bool startsAgain : {false, true}) {
        AbilityListScene scene;
        const ObjectHandle definition = scene.Definition();
        const ObjectHandle slow = scene.assets.Effect();
        scene.assets.Edit(slow).durationPolicy = EffectDurationPolicy::Infinite;
        scene.assets.AddEffect(definition, "Slow", slow);
        const AbilityHandle ability = scene.Give(definition);
        const ObjectHandle first = scene.world.Spawn();
        const ObjectHandle second = scene.world.Spawn();
        const ObjectHandle hit = scene.world.Give(first);
        (void)scene.world.Give(second);
        REQUIRE(scene.world.Frame());
        AbilityTargetData data(*scene.world.world);
        AddActors(data, {first, second});
        bool ends = true;
        auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
            scene.world.system, [&](const AbilityEffectEvent& event) noexcept {
                if (ends && event.kind == AbilityEffectEventKind::Applied) {
                    CHECK(scene.Object(ability).End());
                    CHECK(!startsAgain || scene.Started(ability));
                }
            });
        REQUIRE(watcher);
        const auto watch = scene.world.Abilities(hit).WatchEffects(Move(watcher.Value()));
        REQUIRE(watch && scene.Started(ability));

        const Name name = scene.assets.Text("Slow");
        Array<AbilityEffectHandle> attached(scene.world.system);
        auto applied = scene.Object(ability).ApplyEffectToTargets(data, name, &attached);
        CHECK(applied && applied.Value() == 0 && attached.IsEmpty());
        CHECK(scene.Abilities().IsAbilityActive(ability) == startsAgain);
        Array<AbilityEffectHandle> left(scene.world.system);
        CHECK(scene.world.Abilities(hit).ActiveEffects(left) && left.IsEmpty());
        if (startsAgain) {
            REQUIRE(scene.Object(ability).End());
        }

        // 적을 곳을 주지 않았으면 끝난 뒤에도 남길 효과다.
        REQUIRE(scene.Started(ability));
        applied = scene.Object(ability).ApplyEffectToTargets(data, name);
        CHECK(applied && applied.Value() == 1);
        CHECK(scene.world.Abilities(hit).ActiveEffects(left) && left.Size() == 1);

        ends = false;
        if (startsAgain) {
            REQUIRE(scene.Object(ability).End());
        }

        applied = scene.Object(ability).ApplyEffectToTargets(data, name, &attached);
        CHECK(applied && applied.Value() == 2 && attached.Size() == 2);
    }
}

// 쌓인 효과가 능력을 끝냈으면 이번에 늘린 것만 뺀다.
TEST(AbilityTargets_TakeBackOnlyTheAddedStacks) {
    AbilityListScene scene;
    const ObjectHandle definition = scene.Definition();
    const ObjectHandle slow = scene.assets.Effect();
    scene.assets.Edit(slow).durationPolicy = EffectDurationPolicy::Infinite;
    scene.assets.Edit(slow).stacking = EffectStacking::ByTarget;
    scene.assets.Edit(slow).stackLimit = 2;
    scene.assets.AddEffect(definition, "Slow", slow);
    const AbilityHandle ability = scene.Give(definition);
    const ObjectHandle victim = scene.world.Spawn();
    const ObjectHandle hit = scene.world.Give(victim);
    REQUIRE(scene.world.Frame());
    AbilityTargetData data(*scene.world.world);
    AddActors(data, {victim});
    const Name name = scene.assets.Text("Slow");
    Array<AbilityEffectHandle> attached(scene.world.system);
    REQUIRE(scene.Started(ability));
    REQUIRE(scene.Object(ability).ApplyEffectToTargets(data, name, &attached));
    REQUIRE(attached.Size() == 1);
    const AbilityEffectHandle first = attached[0];
    auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
        scene.world.system, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::Applied &&
                scene.Abilities().IsAbilityActive(ability)) {
                CHECK(scene.Object(ability).End());
            }
        });
    REQUIRE(watcher);
    const auto watch = scene.world.Abilities(hit).WatchEffects(Move(watcher.Value()));
    REQUIRE(watch);
    auto applied = scene.Object(ability).ApplyEffectToTargets(data, name, &attached);
    CHECK(applied && applied.Value() == 0 && attached.Size() == 1);
    CHECK(scene.world.Abilities(hit).EffectStackCount(first) == 1);

    // 가득 쌓인 것은 늘지 않았으므로 줄이지 않는다.
    REQUIRE(
        scene.world.Abilities(hit).ApplyEffect(scene.Object(ability).MakeEffectSpec(name).Value()));
    CHECK(scene.world.Abilities(hit).EffectStackCount(first) == 2);
    REQUIRE(scene.Started(ability));
    applied = scene.Object(ability).ApplyEffectToTargets(data, name, &attached);
    CHECK(applied && applied.Value() == 0 && attached.Size() == 1);
    CHECK(scene.world.Abilities(hit).EffectStackCount(first) == 2);
}

// 미룬 시작의 이벤트도 대상을 싣는다. 보낸 쪽의 목록은 사라져도 된다.
TEST(AbilityTargets_TravelWithADeferredStart) {
    AbilityListScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).retrigger = true;
    const AbilityHandle ability = scene.Give(definition);
    const ObjectHandle victim = scene.world.Spawn();
    uint32 activations = 0;
    bool carried = false;
    auto heard = decltype(scene.probe.onContext)::TryCreate(
        scene.world.system,
        [&](TestAbilityCall call, const AbilityActivationContext& context) noexcept {
            if (call != TestAbilityCall::Activate) {
                return;
            }

            ++activations;
            if (activations == 2) {
                carried = context.event != nullptr && context.event->targetData.HasValue() &&
                          Holds(context.event->targetData.Value(), {victim});
                return;
            }

            AbilityEventData event;
            event.tag = scene.world.Tag("Event.Hit");
            event.targetData.Emplace(*scene.world.world);
            AddActors(event.targetData.Value(), {victim});
            const auto asked = scene.Abilities().TryActivate(ability, event);
            CHECK(asked && asked.Value().outcome == AbilityActivationOutcome::Deferred);
        });
    REQUIRE(heard);
    scene.probe.onContext = Move(heard.Value());
    CHECK(scene.Started(ability) && activations == 2 && carried);
    scene.probe.onContext.Reset();
}

// 이벤트에 실린 대상을 능력이 이름으로 쓴다. 자신은 몸 Actor다.
TEST(AbilityTargets_TravelWithTheEvent) {
    AbilityListScene scene;
    const ObjectHandle definition = scene.Definition();
    const ObjectHandle hurt = scene.assets.Effect();
    scene.assets.Modifier(hurt, "health", AttributeOp::Add, scene.assets.Leveled(hurt, Damage));
    scene.assets.AddEffect(definition, "Hurt", hurt);
    const AbilityHandle ability = scene.Give(definition);
    const ObjectHandle victim = scene.world.Spawn();
    const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
    const ObjectHandle other = scene.world.Give(victim, Span<const SetSpec>(&vitals, 1));
    REQUIRE(scene.world.Frame());

    const ObjectHandle self = scene.Abilities().AvatarActor();
    AbilityEventData event;
    event.tag = scene.world.Tag("Event.Hit");
    event.targetData.Emplace(*scene.world.world);
    AddActors(event.targetData.Value(), {self, victim, victim});
    uint32 applied = 0;
    auto heard = decltype(scene.probe.onContext)::TryCreate(
        scene.world.system,
        [&](TestAbilityCall call, const AbilityActivationContext& context) noexcept {
            if (call != TestAbilityCall::Activate || context.event == nullptr) {
                return;
            }

            TestAbility& object = scene.Object(ability);
            AbilityTargetFilter filter;
            filter.self = AbilityTargetSelf::ExceptSelf;
            const auto targets = object.FilterTargets(context.event->targetData.Value(), filter);
            if (targets) {
                const auto done =
                    object.ApplyEffectToTargets(targets.Value(), scene.assets.Text("Hurt"));
                applied = done ? done.Value() : 0;
            }
        });
    REQUIRE(heard);
    scene.probe.onContext = Move(heard.Value());
    CHECK(scene.Abilities().TryActivate(ability, event) && applied == 2);
    CHECK(scene.world.Current(other, AttributeKey::Of<TestVitalsSet>("health")) == 80.0f);

    // 이벤트의 사본도 싣는다.
    const auto copy = event.TryClone(scene.world.system);
    REQUIRE(copy && copy.Value().targetData.HasValue());
    CHECK(Holds(copy.Value().targetData.Value(), {self, victim, victim}));

    TestAbility& object = scene.Object(ability);
    const AbilityTargetData& data = event.targetData.Value();
    CHECK(object.ApplyEffectToTargets(data, scene.assets.Text("Miss")).Error() ==
          ErrorCode::NotFound);
    REQUIRE(scene.Abilities().RemoveAbility(ability));
    CHECK(object.ApplyEffectToTargets(data, scene.assets.Text("Hurt")).Error() ==
          ErrorCode::NotReady);
    CHECK(object.FilterTargets(data, {}).Error() == ErrorCode::NotReady);
    scene.probe.onContext.Reset();
}

} // namespace ability_target_tests_file

} // namespace rocks::test
