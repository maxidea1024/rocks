#include "../Private/AbilityWorldState.h"
#include "AbilityActiveTestSupport.h"

#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagRequirements.h>

// 붙은 효과를 고르고, 읽고, 골라서 지우는 시험이다(Docs/Design/Abilities 4.6·5.4절).
namespace rocks::test {
namespace {
namespace ability_effect_query_tests_file {

using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::ActiveScene;
using ability_test::EffectEvents;
using ability_test::TestVitalsSet;
using Kind = AbilityEffectEventKind;

struct QueryScene : ActiveScene {
    // 끝없이 붙는 효과다. own은 효과 자신의 태그, granted는 대상에 주는 태그다. 빈 이름이면 없다.
    ObjectHandle Lasting(StringView own = {}, StringView granted = {}) noexcept {
        const ObjectHandle data = assets.Effect();
        (void)MakeInfinite(data);
        if (!own.IsEmpty()) {
            assets.AddTag(assets.AddRule<EffectAssetTags>(data).tags, own);
        }

        if (!granted.IsEmpty()) {
            assets.AddTag(assets.AddRule<EffectGrantedTags>(data).tags, granted);
        }

        return data;
    }

    AbilityEffectHandle Attach(ObjectHandle data, uint32 stacks = 1) noexcept {
        AbilityEffectSpec spec = SpecOf(data, source);
        CHECK(spec.SetStackCount(stacks));
        return Apply(spec).effect;
    }

    AbilityEffectQuery Query() noexcept {
        auto made = Target().MakeEffectQuery();
        if (!made) {
            platform::Fatal("Test effect query could not be made");
        }

        return Move(made.Value());
    }

    // query가 고르는 것이 정확히 expected이고 순서도 같은지다.
    bool Finds(const AbilityEffectQuery& query,
               std::initializer_list<AbilityEffectHandle> expected) noexcept {
        Array<AbilityEffectHandle> found(world.system);
        bool matched =
            Target().ActiveEffects(query, found).IsOk() && found.Size() == expected.size();
        usize index = 0;
        for (const AbilityEffectHandle& effect : expected) {
            matched = matched && found[index] == effect;
            ++index;
        }

        return matched;
    }
};

// --- 칸 ---

TEST(AbilityEffectQuery_EmptySelectsNothing) {
    QueryScene scene;
    const AbilityEffectHandle first = scene.Attach(scene.Lasting());
    const AbilityEffectHandle second = scene.Attach(scene.Lasting("Team"));
    AbilityEffectQuery query = scene.Query();
    CHECK(query.IsEmpty() && scene.Finds(query, {}));
    CHECK(scene.Target().RemoveEffects(query).Value() == 0 && scene.Count() == 2);
    // 뺄 것만 적은 질의도 고르는 조건이 없다.
    REQUIRE(query.ignored.TryPushBack(first));
    CHECK(query.IsEmpty() && scene.Finds(query, {}));

    AbilityEffectQuery all = AbilityEffectQuery::All(scene.world.dictionary, scene.world.system);
    CHECK(!all.IsEmpty() && scene.Finds(all, {first, second}));
    REQUIRE(all.ignored.TryPushBack(first));
    CHECK(scene.Finds(all, {second}));
    // 채운 칸은 그래도 만족해야 한다.
    scene.Require(all.assetTags, "State");
    CHECK(scene.Finds(all, {}));
}

TEST(AbilityEffectQuery_LooksAtTheTagsOfTheEffect) {
    QueryScene scene;
    const AbilityEffectHandle own = scene.Attach(scene.Lasting("State.Stunned.Long"));
    const AbilityEffectHandle granting = scene.Attach(scene.Lasting({}, "State.Stunned"));
    const AbilityEffectHandle both = scene.Attach(scene.Lasting("Team", "State.Rooted"));
    (void)scene.Attach(scene.Lasting());
    {
        AbilityEffectQuery query = scene.Query();
        scene.Require(query.owningTags, "State.Stunned");
        CHECK(scene.Finds(query, {own, granting}));
        scene.Require(query.owningTags, "State");
        CHECK(scene.Finds(query, {own, granting, both}));
        // 자신의 태그와 주는 태그를 합쳐 본다.
        tags::TagRequirements requirements(scene.world.system);
        scene.assets.AddTag(requirements.required, "Team");
        scene.assets.AddTag(requirements.required, "State.Rooted");
        REQUIRE(query.owningTags.Read(requirements));
        CHECK(scene.Finds(query, {both}));
    }

    AbilityEffectQuery query = scene.Query();
    scene.Require(query.assetTags, "State");
    CHECK(scene.Finds(query, {own}));
    tags::TagRequirements requirements(scene.world.system);
    scene.assets.AddTag(requirements.required, "State");
    scene.assets.AddTag(requirements.ignored, "State.Stunned");
    REQUIRE(query.owningTags.Read(requirements));
    scene.Require(query.assetTags, {});
    CHECK(scene.Finds(query, {both}));
}

// 적용 값에만 더한 태그도 그 효과의 태그다.
TEST(AbilityEffectQuery_LooksAtTheTagsAddedToTheSpec) {
    QueryScene scene;
    const ObjectHandle data = scene.Lasting("Team");
    (void)scene.Attach(data);
    AbilityEffectSpec spec = scene.SpecOf(data, scene.source);
    REQUIRE(spec.AddAssetTag(scene.world.Tag("State.Rooted")));
    REQUIRE(spec.AddGrantedTag(scene.world.Tag("State.Stunned")));
    const AbilityEffectHandle added = scene.Apply(spec).effect;
    AbilityEffectQuery query = scene.Query();
    scene.Require(query.assetTags, "State.Rooted");
    CHECK(scene.Finds(query, {added}));
    scene.Require(query.assetTags, "State.Stunned");
    CHECK(scene.Finds(query, {}));
    scene.Require(query.assetTags, "Team");
    scene.Require(query.owningTags, "State.Stunned");
    CHECK(scene.Finds(query, {added}));
    scene.Require(query.owningTags, "State.Rooted");
    CHECK(scene.Finds(query, {added}));
}

// 원본의 태그는 처음 쏜 때의 것이고 효과 자신의 태그도 든다.
TEST(AbilityEffectQuery_LooksAtTheSourceTags) {
    QueryScene scene;
    const ObjectHandle data = scene.Lasting();
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    const AbilityEffectHandle teamed = scene.Attach(data);
    REQUIRE(scene.Source().RemoveLooseTag(scene.world.Tag("Team")));
    (void)scene.Attach(data);
    const AbilityEffectHandle own = scene.Attach(scene.Lasting("Team"));
    (void)scene.Attach(scene.Lasting({}, "Team"));
    AbilityEffectQuery query = scene.Query();
    scene.Require(query.sourceTags, "Team");
    CHECK(scene.Finds(query, {teamed, own}));
}

TEST(AbilityEffectQuery_LooksAtTheEffectAndItsContext) {
    QueryScene scene;
    const ObjectHandle strong = scene.Lasting();
    (void)scene.Change(strong, "maxHealth", AttributeOp::Add, 10.0f);
    (void)scene.Change(strong, "mana", AttributeOp::Add, 1.0f);
    const ObjectHandle quick = scene.Lasting();
    (void)scene.Change(quick, "mana", AttributeOp::Add, 1.0f);
    const AbilityEffectHandle first = scene.Attach(strong);
    const AbilityEffectHandle second = scene.Attach(quick);
    AbilityEffectSpec spec = scene.SpecOf(quick, scene.target);
    spec.Context().sourceObject = scene.source;
    const AbilityEffectHandle self = scene.Apply(spec).effect;

    AbilityEffectQuery query = scene.Query();
    query.attribute = scene.keys.mana;
    CHECK(scene.Finds(query, {first, second, self}));
    query.attribute = scene.keys.maxHealth;
    CHECK(scene.Finds(query, {first}));
    query.effect = scene.assets.Edit(quick).Id();
    CHECK(scene.Finds(query, {}));
    query.attribute = {};
    CHECK(scene.Finds(query, {second, self}));
    query.instigator = scene.Source().OwnerActor();
    CHECK(scene.Finds(query, {second}));
    query.instigator = scene.Target().OwnerActor();
    CHECK(scene.Finds(query, {self}));
    query = scene.Query();
    query.sourceObject = scene.source;
    CHECK(scene.Finds(query, {self}));
    query.sourceObject = scene.target;
    CHECK(scene.Finds(query, {}));
}

// --- 오류 ---

TEST(AbilityEffectQuery_OtherDictionariesAreRejected) {
    QueryScene scene;
    AbilityScene other;
    REQUIRE(other.Ready());
    const auto rejects = [&]() noexcept {
        for (tags::ResolvedTagRequirements AbilityEffectQuery::* const field :
             {&AbilityEffectQuery::owningTags, &AbilityEffectQuery::assetTags,
              &AbilityEffectQuery::sourceTags}) {
            AbilityEffectQuery query(other.dictionary, other.system);
            tags::TagRequirements requirements(other.system);
            scene.assets.AddTag(requirements.required, "Team");
            REQUIRE((query.*field).Read(requirements));
            Array<AbilityEffectHandle> found(scene.world.system);
            CHECK(scene.Target().ActiveEffects(query, found).Error() == ErrorCode::InvalidArgument);
            CHECK(scene.Target().RemoveEffects(query).Error() == ErrorCode::InvalidArgument);
            CHECK(found.IsEmpty());
        }

        const tags::TagIdSet tags(other.dictionary, other.system);
        CHECK(scene.Target().RemoveEffectsWithTags(tags).Error() == ErrorCode::InvalidArgument);
    };
    // 붙은 효과가 없어도 답이 같다.
    rejects();
    const AbilityEffectHandle attached = scene.Attach(scene.Lasting("Team"));
    rejects();
    CHECK(scene.Count() == 1);
    // 태그 조건이 없으면 사전은 상관없다.
    CHECK(scene.Finds(AbilityEffectQuery::All(other.dictionary, other.system), {attached}));
}

TEST(AbilityEffectQuery_NeedsARegisteredComponent) {
    QueryScene scene;
    const AbilityEffectQuery all =
        AbilityEffectQuery::All(scene.world.dictionary, scene.world.system);
    const tags::TagIdSet tags(scene.world.dictionary, scene.world.system);
    AbilitySystemComponent fresh(scene.world.system);
    CHECK(fresh.MakeEffectQuery().Error() == ErrorCode::NotReady);
    Array<AbilityEffectHandle> found(scene.world.system);
    CHECK(fresh.ActiveEffects(all, found).Error() == ErrorCode::NotReady);
    CHECK(fresh.EffectData({}) == nullptr && fresh.EffectContext({}) == nullptr);
    CHECK(fresh.RemoveEffects(all).Error() == ErrorCode::NotReady);
    CHECK(fresh.RemoveEffectsWithTags(tags).Error() == ErrorCode::NotReady);

    AbilityScene tagless(WorldKind::Game, false);
    REQUIRE(tagless.Ready());
    AbilitySystemComponent& plain = tagless.Abilities(tagless.Make());
    CHECK(plain.MakeEffectQuery().Error() == ErrorCode::Unsupported);
    CHECK(plain.RemoveEffectsWithTags(tags).Error() == ErrorCode::Unsupported);
    CHECK(plain.RemoveEffects(all).Value() == 0);
    // 사전이 없는 World에는 어떤 태그 조건도 맞지 않는다.
    AbilityEffectQuery tagged(scene.world.dictionary, scene.world.system);
    scene.Require(tagged.assetTags, "Team");
    CHECK(plain.ActiveEffects(tagged, found).Error() == ErrorCode::InvalidArgument);
}

// 고르다가 실패하면 아무것도 바뀌지 않는다.
TEST(AbilityEffectQuery_FailedSelectionChangesNothing) {
    QueryScene scene;
    AbilityEffectSpec spec = scene.SpecOf(scene.Lasting("Team"), scene.source);
    REQUIRE(spec.AddAssetTag(scene.world.Tag("State.Rooted")));
    REQUIRE(spec.AddGrantedTag(scene.world.Tag("State.Stunned")));
    const AbilityEffectHandle effect = scene.Apply(spec).effect;
    AbilityEffectQuery query(scene.world.dictionary, scene.world.system);
    scene.Require(query.owningTags, "State.Stunned");
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        Array<AbilityEffectHandle> found(scene.world.system);
        scene.world.memory.FailOnAttempt(attempt);
        const auto selected = scene.Target().ActiveEffects(query, found);
        scene.world.memory.DisableFailure();
        finished = selected.IsOk();
        CHECK(finished ? attempt > 2 && found.Size() == 1
                       : selected.Error() == ErrorCode::OutOfMemory && found.IsEmpty());
    }

    scene.world.memory.FailOnAttempt(1);
    const auto removed = scene.Target().RemoveEffects(query);
    scene.world.memory.DisableFailure();
    CHECK(removed.Error() == ErrorCode::OutOfMemory && scene.Target().HasEffect(effect));
}

TEST(AbilityEffectQuery_BusyWhileAttributesAreCalculated) {
    QueryScene scene;
    const AbilityEffectHandle effect = scene.Attach(scene.Lasting("Team"));
    const AbilityEffectQuery all =
        AbilityEffectQuery::All(scene.world.dictionary, scene.world.system);
    const tags::TagIdSet tags(scene.world.dictionary, scene.world.system);
    struct Probe {
        const AbilityEffectQuery* query = nullptr;
        const tags::TagIdSet* tags = nullptr;
        ErrorCode queryError = ErrorCode::None;
        ErrorCode tagsError = ErrorCode::None;
    } probe{&all, &tags};
    TestVitalsSet& set = scene.world.Attached<TestVitalsSet>(scene.target);
    set.hookData = &probe;
    set.clampHook = [](const TestVitalsSet& vitals, const AttributeKey&) noexcept {
        Probe& data = *static_cast<Probe*>(vitals.hookData);
        data.queryError = vitals.AbilitySystem()->RemoveEffects(*data.query).Error();
        data.tagsError = vitals.AbilitySystem()->RemoveEffectsWithTags(*data.tags).Error();
    };
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 1.0f));
    set.clampHook = nullptr;
    CHECK(probe.queryError == ErrorCode::Busy && probe.tagsError == ErrorCode::Busy);
    CHECK(scene.Target().HasEffect(effect));
}

// --- 지우기 ---

TEST(AbilityEffectQuery_RemovesWhatItSelects) {
    QueryScene scene;
    const ObjectHandle data = scene.Lasting("Team");
    AbilityEffect& edit = scene.assets.Edit(data);
    edit.stacking = EffectStacking::ByTarget;
    edit.stackLimit = 5;
    const AbilityEffectHandle stacked = scene.Attach(data, 3);
    const AbilityEffectHandle single = scene.Attach(scene.Lasting("Team"));
    const AbilityEffectHandle other = scene.Attach(scene.Lasting("State.Rooted"));
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    AbilityEffectQuery query = scene.Query();
    scene.Require(query.assetTags, "Team");
    CHECK(scene.Target().RemoveEffects(query, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(events.Took({}));
    CHECK(scene.Target().RemoveEffects(query, 1).Value() == 2);
    CHECK(events.Took({Kind::StacksChanged, Kind::Removed}));
    CHECK(events.seen[1].effect == single);
    CHECK(events.seen[1].removal == AbilityEffectRemoval::Removed);
    CHECK(scene.Target().EffectStackCount(stacked) == 2);
    CHECK(scene.Target().RemoveEffects(query).Value() == 1);
    CHECK(events.Took({Kind::Removed}));
    CHECK(scene.Count() == 1 && scene.Target().HasEffect(other));
    CHECK(scene.Target().RemoveEffects(query).Value() == 0);
}

// 먼저 모두 고르므로 지우는 동안 붙은 것은 남고, 게임 코드가 먼저 지운 것은 세지 않는다.
TEST(AbilityEffectQuery_SelectsBeforeItRemoves) {
    QueryScene scene;
    const ObjectHandle data = scene.Lasting("Team");
    (void)scene.Attach(data);
    const AbilityEffectHandle second = scene.Attach(data);
    AbilityEffectHandle late{};
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Removed && late.IsNull()) {
                late = scene.Attach(data);
                CHECK(scene.Target().RemoveEffect(second));
            }
        });
    AbilityEffectQuery query = scene.Query();
    scene.Require(query.assetTags, "Team");
    CHECK(scene.Target().RemoveEffects(query).Value() == 1);
    CHECK(scene.Finds(query, {late}));
}

TEST(AbilityEffectQuery_RemovesByTags) {
    QueryScene scene;
    (void)scene.Attach(scene.Lasting("State.Stunned.Long"));
    (void)scene.Attach(scene.Lasting({}, "State.Stunned"));
    const AbilityEffectHandle rooted = scene.Attach(scene.Lasting("State.Rooted"));
    AbilityEffectSpec spec = scene.SpecOf(scene.Lasting(), scene.source);
    REQUIRE(spec.AddAssetTag(scene.world.Tag("Team")));
    (void)scene.Apply(spec);
    spec = scene.SpecOf(scene.Lasting(), scene.source);
    REQUIRE(spec.AddGrantedTag(scene.world.Tag("Team")));
    (void)scene.Apply(spec);

    tags::TagIdSet tags(scene.world.dictionary, scene.world.system);
    CHECK(scene.Target().RemoveEffectsWithTags(tags).Value() == 0);
    // 원본의 태그는 상관없다.
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("State.Stunned")));
    const AbilityEffectHandle plain = scene.Attach(scene.Lasting());
    REQUIRE(tags.TryAdd(scene.world.Tag("State.Stunned")));
    REQUIRE(tags.TryAdd(scene.world.Tag("Team")));
    CHECK(scene.Target().RemoveEffectsWithTags(tags).Value() == 4);
    CHECK(scene.Count() == 2 && scene.Target().HasEffect(rooted) &&
          scene.Target().HasEffect(plain));
}

// 지운 알림에서 또 지우기를 끝없이 되풀이하면 멈춘다.
TEST(AbilityEffectQuery_RemovalThatNeverSettlesIsStopped) {
    enum class Way : uint8 {
        Handle,
        Query,
        Tags
    };
    for (const Way way : {Way::Handle, Way::Query, Way::Tags}) {
        QueryScene scene;
        AbilityLogs logs;
        const AbilityEffectSpec spec = scene.SpecOf(scene.Lasting("Team"), scene.source);
        constexpr uint32 Limit = detail::AbilityWorldState::MaxDepth;
        constexpr uint32 Applied = Limit + 4;
        AbilityEffectHandle effects[Applied];
        for (AbilityEffectHandle& effect : effects) {
            effect = scene.Apply(spec).effect;
        }

        const AbilityEffectQuery all =
            AbilityEffectQuery::All(scene.world.dictionary, scene.world.system);
        tags::TagIdSet tags(scene.world.dictionary, scene.world.system);
        REQUIRE(tags.TryAdd(scene.world.Tag("Team")));
        uint32 rounds = 0;
        const auto remove = [&]() noexcept {
            switch (way) {
            case Way::Handle:
                return scene.Target().RemoveEffect(effects[rounds]).Error();
            case Way::Query:
                return scene.Target().RemoveEffects(all).Error();
            case Way::Tags:
                break;
            }

            return scene.Target().RemoveEffectsWithTags(tags).Error();
        };
        uint32 refused = 0;
        const AbilityWatchHandle watch =
            scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
                if (event.kind == Kind::Removed && refused == 0) {
                    ++rounds;
                    refused += remove() == ErrorCode::CapacityExceeded ? 1u : 0u;
                }
            });
        CHECK(remove() == ErrorCode::None);
        CHECK(refused == 1 && rounds == Limit && logs.Took(1, 0, "levels deep"));
        // 고른 것을 모두 지우는 두 길은 거절된 뒤에 남은 것을 마저 지운다.
        CHECK(scene.Count() == (way == Way::Handle ? Applied - Limit : 0u));
    }
}

// --- 읽기 ---

TEST(AbilityEffectQuery_ReadsAnAttachedEffect) {
    QueryScene scene;
    const ObjectHandle data = scene.Lasting({}, "State.Stunned");
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(data).ongoing.ignored, "Team");
    AbilityEffectSpec spec = scene.SpecOf(data, scene.source, 3.0f);
    spec.Context().sourceObject = scene.source;
    const AbilityEffectHandle effect = scene.Apply(spec).effect;
    const AbilitySystemComponent& target = scene.Target();
    REQUIRE(target.EffectData(effect) != nullptr && target.EffectContext(effect) != nullptr);
    CHECK(target.EffectData(effect)->asset == scene.assets.Edit(data).Id());
    CHECK(target.EffectContext(effect)->sourceObject == scene.source);
    CHECK(target.EffectContext(effect)->instigator == scene.Source().OwnerActor());
    CHECK(target.EffectLevel(effect).Value() == 3.0f && !target.IsEffectInhibited(effect));
    REQUIRE(scene.Target().AddLooseTag(scene.world.Tag("Team")));
    CHECK(target.IsEffectInhibited(effect));
    REQUIRE(scene.Target().SetEffectLevel(effect, 4.0f));
    CHECK(target.EffectLevel(effect).Value() == 4.0f);

    REQUIRE(scene.Target().RemoveEffect(effect));
    CHECK(target.EffectData(effect) == nullptr && target.EffectContext(effect) == nullptr);
    CHECK(!target.EffectLevel(effect).HasValue() && !target.IsEffectInhibited(effect));
}

// 기간은 시작부터 끝까지고, 크기는 쌓인 만큼이다.
TEST(AbilityEffectQuery_ReadsDurationAndMagnitude) {
    QueryScene scene;
    const ObjectHandle timed = scene.assets.Effect();
    (void)scene.MakeTimed(timed, 4.0f);
    (void)scene.Change(timed, "mana", AttributeOp::Add, 5.0f);
    (void)scene.Change(timed, "maxHealth", AttributeOp::Multiply, 2.0f);
    (void)scene.Change(timed, "mana", AttributeOp::Add, 7.0f);
    const AbilityEffectHandle effect = scene.Attach(timed, 3);
    const AbilitySystemComponent& target = scene.Target();
    scene.Advance(1.0);
    CHECK(target.EffectDuration(effect).Value() == 4.0f);
    CHECK(target.EffectRemaining(effect).Value() == 3.0f);
    // 같은 수치를 두 번 바꾸면 첫째다.
    CHECK(target.EffectMagnitude(effect, scene.keys.mana).Value() == 15.0f);
    CHECK(!target.EffectMagnitude(effect, scene.keys.health).HasValue());
    CHECK(!target.EffectMagnitude(effect, AttributeKey{}).HasValue());

    const AbilityEffectHandle endless = scene.Attach(scene.Lasting());
    CHECK(!target.EffectDuration(endless).HasValue());
    REQUIRE(scene.Target().RemoveEffect(effect));
    CHECK(!target.EffectDuration(effect).HasValue());
    CHECK(!target.EffectMagnitude(effect, scene.keys.mana).HasValue());
}

// 태그 조건이 있는 변경은 이 컴포넌트의 태그 대신 준 태그로 본다.
TEST(AbilityEffectQuery_ReadsAnAttributeForOtherTags) {
    QueryScene scene;
    const ObjectHandle data = scene.assets.Effect();
    (void)scene.MakeInfinite(data);
    (void)scene.Change(data, "mana", AttributeOp::Add, 1.0f);
    scene.assets.AddTag(scene.Change(data, "mana", AttributeOp::Add, 10.0f).targetTags.required,
                        "State.Stunned");
    scene.assets.AddTag(scene.Change(data, "mana", AttributeOp::Add, 100.0f).sourceTags.required,
                        "Team");
    (void)scene.Attach(data);
    const auto tagged = [&](StringView name) noexcept {
        tags::TagIdSet made(scene.world.dictionary, scene.world.system);
        CHECK(made.TryAdd(scene.world.Tag(name)));
        return made;
    };
    const tags::TagIdSet none(scene.world.dictionary, scene.world.system);
    const tags::TagIdSet team = tagged("Team");
    const tags::TagIdSet stunned = tagged("State.Stunned.Long");
    const AbilitySystemComponent& target = scene.Target();
    const AttributeKey& mana = scene.keys.mana;
    CHECK(target.AttributeWithTags(mana, none, none).Value() == 51.0f);
    CHECK(target.AttributeWithTags(mana, none, stunned).Value() == 61.0f);
    CHECK(target.AttributeWithTags(mana, team, none).Value() == 151.0f);
    CHECK(target.AttributeWithTags(mana, team, stunned).Value() == 161.0f);
    // 자리를 바꾸면 듣지 않는다.
    CHECK(target.AttributeWithTags(mana, stunned, team).Value() == 51.0f);
    // 지금 값은 이 컴포넌트의 태그로 센 것 그대로다.
    CHECK(scene.Mana() == 51.0f);

    CHECK(!target.AttributeWithTags(AttributeKey{}, none, none).HasValue());
    // 다른 사전의 태그는 번호가 다르다.
    AbilityScene other;
    const tags::TagIdSet foreign(other.dictionary, other.system);
    CHECK(!target.AttributeWithTags(mana, foreign, none).HasValue());
    CHECK(!target.AttributeWithTags(mana, none, foreign).HasValue());
}

} // namespace ability_effect_query_tests_file
} // namespace
} // namespace rocks::test
