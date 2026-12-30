#include "AbilityCalculationTestSupport.h"
#include "AbilityPreloadTestSupport.h"

#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/EffectCue.generated.h>
#include <Abilities/EffectCue.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Gameplay/GameplayTypes.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>

// 태그의 수에 따라 거는 효과다(Docs/Design/Abilities 5.7절).
namespace rocks::test {
namespace {
namespace ability_tag_effect_tests_file {

using ability_test::AbilityLogs;
using ability_test::AddAbilities;
using ability_test::AssetVersion;
using ability_test::EffectScene;
using ability_test::PreloadScene;
using ability_test::SetSpec;
using ability_test::StartingSpec;
using ability_test::TestCalculationProbe;
using ability_test::TestVitalsSet;
using Kind = TagEffectIssue::Kind;

constexpr EffectDurationPolicy Infinite = EffectDurationPolicy::Infinite;
constexpr StringView Haste = "State.Stunned";
constexpr StringView LongHaste = "State.Stunned.Long";
constexpr StringView Slow = "State.Rooted";
constexpr StringView Other = "Team";
constexpr StringView Dash = "Ability.Dash";
// 매니페스트에 없는 에셋이다.
constexpr uint64 MissingPackage = 0x3f;
// 효과를 거는 깊이의 한도다(detail::AbilityWorldState::MaxDepth).
constexpr uint32 DeepestApplication = 16;

// 첫 패키지가 테이블이고 그 뒤가 효과다. 효과는 만든 차례의 번호로 부른다.
struct TagEffectScene : PreloadScene {
    static constexpr uint64 TableOrder = 1;

    TagEffectScene() noexcept : table(assets.TagTable()) {
    }

    // 끝없이 붙는 새 효과다.
    ObjectHandle Buff() noexcept {
        const ObjectHandle effect = assets.Effect();
        assets.Edit(effect).durationPolicy = Infinite;
        return effect;
    }

    // tag를 주는 새 효과다.
    ObjectHandle Granting(StringView tag) noexcept {
        const ObjectHandle effect = Buff();
        assets.AddTag(assets.AddRule<EffectGrantedTags>(effect).tags, tag);
        return effect;
    }

    // 지금까지 만든 것을 내고, 테이블을 고른 컴포넌트를 시작한다.
    void Start(Span<const StartingSpec> effects = {}) noexcept {
        Publish();
        Give(effects);
        Settle();
        if (!world.Frame()) {
            platform::Fatal("Test world did not tick");
        }
    }

    void Give(Span<const StartingSpec> effects = {}) noexcept {
        const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
        target = AddAbilities(*world.world, world.Spawn(), Span<const SetSpec>(&vitals, 1), effects,
                              Id(TableOrder));
    }

    AbilitySystemComponent& Target() noexcept {
        return world.Abilities(target);
    }

    void Add(StringView tag, uint32 count = 1) noexcept {
        CHECK(Target().AddLooseTag(world.Tag(tag), count));
    }

    void Remove(StringView tag, uint32 count = 1) noexcept {
        CHECK(Target().RemoveLooseTag(world.Tag(tag), count));
    }

    // order번째 패키지의 효과가 붙은 레벨이다. 없으면 0이다. 둘 이상 붙으면 시험의 실패다.
    float Level(uint64 order) noexcept {
        float level = 0.0f;
        uint32 count = 0;
        (void)world.State(target).Effects().ForEach([&](const detail::ActiveEffect& effect) {
            if (effect.Spec().Effect().asset == Id(order)) {
                level = effect.Spec().level;
                ++count;
            }

            return Result<void>::Success();
        });
        CHECK(count <= 1);
        return level;
    }

    AbilityEffectHandle Handle(uint64 order) noexcept {
        AbilityEffectHandle found;
        const detail::ActiveEffectList& effects = world.State(target).Effects();
        (void)effects.ForEach([&](const detail::ActiveEffect& effect) {
            if (effect.Spec().Effect().asset == Id(order)) {
                found = effects.HandleOf(effect);
            }

            return Result<void>::Success();
        });
        return found;
    }

    // 효과를 대상에 건다.
    AbilityEffectHandle Apply(const SharedPtr<const AbilityTemplateSet>& effect) noexcept {
        const auto spec = Target().MakeEffectSpec(effect, AbilityTemplateSet::Root, 1.0f);
        const auto applied = spec ? Target().ApplyEffect(spec.Value())
                                  : Result<AbilityEffectApplied>::Failure(spec.Error());
        if (!applied) {
            platform::Fatal("Test effect could not be applied");
        }

        return applied.Value().effect;
    }

    // 대상의 효과 알림에 function을 건다.
    template <class Function>
    AbilityWatchHandle Watch(Function function) noexcept {
        auto made = AbilitySystemComponent::EffectWatcher::TryCreate(world.system, Move(function));
        auto watch = made ? Target().WatchEffects(Move(made.Value()))
                          : Result<AbilityWatchHandle>::Failure(made.Error());
        if (!watch) {
            platform::Fatal("Test watcher could not be added");
        }

        return Move(watch.Value());
    }

    // 알림을 받는 가운데 컴포넌트가 World를 떠난다.
    void LeaveNow() noexcept {
        if (!world.world->DestroyComponent(target) || !world.world->Settle()) {
            platform::Fatal("Test component did not leave the World");
        }
    }

    ObjectHandle table;
    ObjectHandle target{};
};

// 많은 쪽의 효과가 차이만큼의 레벨로 붙는다. 같으면 둘 다 없다.
TEST(AbilityTagEffect_TheDifferenceIsTheLevel) {
    TagEffectScene scene;
    AbilityLogs logs;
    const ObjectHandle haste = scene.Buff();
    const ObjectHandle slow = scene.Buff();
    (void)scene.assets.AddTagEntry(scene.table, Haste, haste, Slow, slow);
    scene.Start();
    CHECK(scene.Level(2) == 0.0f && scene.Level(3) == 0.0f);
    scene.Add(Haste, 3);
    CHECK(scene.Level(2) == 3.0f && scene.Level(3) == 0.0f);
    const AbilityEffectHandle attached = scene.Handle(2);
    scene.Add(Slow, 2);
    // 다시 붙이지 않고 레벨만 바꾼다.
    CHECK(scene.Level(2) == 1.0f && scene.Level(3) == 0.0f && scene.Handle(2) == attached);
    scene.Add(Slow);
    CHECK(scene.Level(2) == 0.0f && scene.Level(3) == 0.0f);
    scene.Add(Slow, 2);
    CHECK(scene.Level(2) == 0.0f && scene.Level(3) == 2.0f);
    // 한 번에 부호가 바뀐다.
    scene.Add(Haste, 5);
    CHECK(scene.Level(2) == 3.0f && scene.Level(3) == 0.0f);
    scene.Remove(Haste, 8);
    scene.Remove(Slow, 5);
    CHECK(scene.Level(2) == 0.0f && scene.Level(3) == 0.0f && logs.Took(0));
}

TEST(AbilityTagEffect_AppliesEveryEffectOfTheEntry) {
    TagEffectScene scene;
    const ObjectHandle first = scene.Buff();
    const ObjectHandle second = scene.Buff();
    TagEffectEntry& entry = scene.assets.AddTagEntry(scene.table, Haste, first);
    scene.assets.Append<TagEffectEntry>(entry.Handle(), entry.effects, second);
    // 다른 항목이 같은 태그를 세도 된다.
    (void)scene.assets.AddTagEntry(scene.table, "State", scene.Buff());
    scene.Start();
    scene.Add(Haste, 2);
    scene.Add(Slow);
    CHECK(scene.Level(2) == 2.0f && scene.Level(3) == 2.0f && scene.Level(4) == 3.0f);
    scene.Remove(Haste, 2);
    CHECK(scene.Level(2) == 0.0f && scene.Level(3) == 0.0f && scene.Level(4) == 1.0f);
}

// 항목이 거는 효과의 신호를 모두 미리 읽는다.
TEST(AbilityTagEffect_CollectsTheCues) {
    TagEffectScene scene;
    const ObjectHandle haste = scene.Buff();
    const ObjectHandle slow = scene.Buff();
    const auto sends = [&](ObjectHandle effect, StringView tag) noexcept {
        const ObjectHandle signal = scene.assets.Sub<EffectCue>(effect);
        scene.assets.AddTag(scene.assets.Get<EffectCue>(signal).tags, tag);
        scene.assets.Append<AbilityEffect>(effect, scene.assets.Edit(effect).cues, signal);
    };
    sends(haste, Other);
    // 항목이 세는 태그의 신호는 보낼 수 없다.
    sends(slow, Dash);
    (void)scene.assets.AddTagEntry(scene.table, Haste, haste, Slow, slow);
    const auto built = scene.assets.BuildTable(scene.table);
    REQUIRE(built);
    const tags::TagIdSet& cues = built.Value()->CueTags();
    const tags::TagDictionary& dictionary = scene.assets.dictionary;
    CHECK(cues.Count() == 2 && cues.HasExact(dictionary.Find(Other)) &&
          cues.HasExact(dictionary.Find(Dash)));
}

// 하위 태그도 세고, 한도보다 많이 세지 않는다.
TEST(AbilityTagEffect_CountsChildrenUpToTheLimit) {
    TagEffectScene scene;
    const ObjectHandle haste = scene.Buff();
    const ObjectHandle slow = scene.Buff();
    TagEffectEntry& entry = scene.assets.AddTagEntry(scene.table, Haste, haste, Slow, slow);
    entry.countLimit = 3;
    entry.opposingCountLimit = 1;
    scene.Start();
    scene.Add(LongHaste, 2);
    CHECK(scene.Level(2) == 2.0f);
    scene.Add(Haste, 2);
    CHECK(scene.Level(2) == 3.0f);
    scene.Add(Slow, 10);
    CHECK(scene.Level(2) == 2.0f);
    scene.Remove(LongHaste, 2);
    scene.Remove(Haste, 2);
    CHECK(scene.Level(2) == 0.0f && scene.Level(3) == 1.0f);
}

// 효과가 준 태그는 그 효과가 쌓인 수만큼이다. 억제된 효과의 것은 세지 않는다.
TEST(AbilityTagEffect_CountsStacks) {
    TagEffectScene scene;
    AbilityLogs logs;
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Buff());
    const ObjectHandle potion = scene.Granting(LongHaste);
    scene.assets.Edit(potion).stacking = EffectStacking::ByTarget;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(potion).ongoing.ignored, Other);
    scene.Start();
    const AbilityTemplateLease lease = scene.Preload(scene.target, PreloadScene::Id(3));
    scene.Settle();
    const AbilityEffectHandle drunk = scene.Apply(lease.Templates());
    CHECK(scene.Level(2) == 1.0f);
    CHECK(scene.Apply(lease.Templates()) == drunk && scene.Apply(lease.Templates()) == drunk);
    CHECK(scene.Level(2) == 3.0f);
    scene.Add(Haste);
    CHECK(scene.Level(2) == 4.0f);
    REQUIRE(scene.Target().RemoveEffect(drunk, 1));
    CHECK(scene.Level(2) == 3.0f);
    scene.Add(Other);
    CHECK(scene.Level(2) == 1.0f);
    scene.Remove(Other);
    CHECK(scene.Level(2) == 3.0f);
    REQUIRE(scene.Target().RemoveEffect(drunk));
    CHECK(scene.Level(2) == 1.0f && logs.Took(0));
}

// 붙지 못한 효과는 다음에 셀 때 다시 건다.
TEST(AbilityTagEffect_TriesARefusedEffectAgain) {
    TagEffectScene scene;
    AbilityLogs logs;
    const ObjectHandle haste = scene.Buff();
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(haste).application.required,
                        Other);
    (void)scene.assets.AddTagEntry(scene.table, Haste, haste);
    scene.Start();
    scene.Add(Haste, 2);
    CHECK(scene.Level(2) == 0.0f);
    scene.Add(Other);
    CHECK(scene.Level(2) == 2.0f && logs.Took(0));
}

// 거절된 효과를 한 번 바뀔 때 거듭 걸지 않는다. 걸 때마다 넘침 효과가 붙기 때문이다.
TEST(AbilityTagEffect_TriesARefusedEffectOnce) {
    TagEffectScene scene;
    AbilityLogs logs;
    const ObjectHandle full = scene.Buff();
    AbilityEffect& data = scene.assets.Edit(full);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 1;
    data.denyOverflow = true;
    scene.assets.Append<AbilityEffect>(full, data.overflowEffects, scene.Buff());
    (void)scene.assets.AddTagEntry(scene.table, Haste, full);
    scene.Start();
    const AbilityTemplateLease lease = scene.Preload(scene.target, PreloadScene::Id(2));
    scene.Settle();
    (void)scene.Apply(lease.Templates());
    CHECK(scene.Level(2) == 1.0f && scene.Level(3) == 0.0f);
    // 레벨 2로 걸려다 넘쳐 거절된다. 넘침 효과는 하나다.
    scene.Add(Haste, 2);
    CHECK(scene.Level(2) == 1.0f && scene.Level(3) == 2.0f && logs.Took(0));
}

// 같은 항목의 뒤 효과가 준 태그를 앞 효과가 기다린다. 한 번 바뀔 때 둘 다 붙는다.
TEST(AbilityTagEffect_TriesAgainWhenTheOwnedTagsChange) {
    TagEffectScene scene;
    const ObjectHandle waiting = scene.Buff();
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(waiting).application.required,
                        Other);
    const ObjectHandle giving = scene.Granting(Other);
    TagEffectEntry& entry = scene.assets.AddTagEntry(scene.table, Haste, waiting);
    scene.assets.Append<TagEffectEntry>(entry.Handle(), entry.effects, giving);
    scene.Start();
    scene.Add(Haste);
    CHECK(scene.Level(2) == 1.0f && scene.Level(3) == 1.0f);
}

// 너무 깊어 떼지 못한 효과를 잊지 않는다. 다음에 태그가 바뀌면 뗀다.
TEST(AbilityTagEffect_TakesAwayWhatItCouldNotTakeAway) {
    TagEffectScene scene;
    AbilityLogs logs;
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Buff());
    scene.Start();
    scene.Add(Haste);
    CHECK(scene.Level(2) == 1.0f);
    const SharedPtr<const AbilityTemplateSet> hit = scene.assets.Built(scene.assets.Effect());
    uint32 depth = 0;
    float deepest = 0.0f;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEffectEvent& event) noexcept {
        if (event.kind != AbilityEffectEventKind::Executed || depth >= DeepestApplication) {
            return;
        }

        ++depth;
        if (depth < DeepestApplication) {
            (void)scene.Apply(hit);
        } else {
            scene.Remove(Haste);
            deepest = scene.Level(2);
        }
    });
    (void)scene.Apply(hit);
    CHECK(depth == DeepestApplication && deepest == 1.0f);
    CHECK(logs.Took(2, 0, "could not take away an effect"));
    scene.Add(Other);
    CHECK(scene.Level(2) == 0.0f && logs.Took(0));
}

// 크기를 셈하지 못해도 쌓인 수가 바뀐 것은 듣는다.
TEST(AbilityTagEffect_CountsStacksWhoseMagnitudeFails) {
    TestCalculationProbe probe;
    TagEffectScene scene;
    AbilityLogs logs;
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Buff());
    scene.Start();
    const ObjectHandle potion = scene.Granting(Haste);
    scene.assets.Edit(potion).stacking = EffectStacking::ByTarget;
    (void)scene.assets.Modifier(potion, "maxHealth", AttributeOp::Add,
                                ability_test::Calculated(scene.assets, potion, &probe));
    bool fails = false;
    ability_test::Calculate(probe, [&](const EffectCalculationContext&,
                                       EffectCaptureIndex) noexcept {
        return fails ? Result<float>::Failure(ErrorCode::NotReady) : Result<float>::Success(1.0f);
    });
    const SharedPtr<const AbilityTemplateSet> built = scene.assets.Built(potion);
    const AbilityEffectHandle drunk = scene.Apply(built);
    CHECK(scene.Apply(built) == drunk && scene.Apply(built) == drunk && scene.Level(2) == 3.0f);
    fails = true;
    REQUIRE(scene.Target().RemoveEffect(drunk, 1));
    CHECK(scene.Level(2) == 2.0f && logs.Took(1, 0, "its calculation failed with NotReady"));
    scene.EndWorld();
}

// 다른 쪽이 지운 효과는 수가 0이 되기 전에는 다시 걸지 않는다.
TEST(AbilityTagEffect_DoesNotBringBackWhatOthersRemoved) {
    TagEffectScene scene;
    AbilityLogs logs;
    const ObjectHandle haste = scene.Buff();
    const ObjectHandle slow = scene.Buff();
    (void)scene.assets.AddTagEntry(scene.table, Haste, haste, Slow, slow);
    scene.Start();
    scene.Add(Haste);
    REQUIRE(scene.Target().RemoveEffect(scene.Handle(2)));
    CHECK(scene.Level(2) == 0.0f);
    scene.Add(Haste);
    CHECK(scene.Level(2) == 0.0f);
    scene.Remove(Haste, 2);
    scene.Add(Haste);
    CHECK(scene.Level(2) == 1.0f);

    // 부호가 바뀌어도 새로 건다.
    REQUIRE(scene.Target().RemoveEffect(scene.Handle(2)));
    scene.Add(Slow, 2);
    CHECK(scene.Level(3) == 1.0f);
    scene.Add(Haste, 2);
    CHECK(scene.Level(2) == 1.0f && scene.Level(3) == 0.0f && logs.Took(0));
}

// 감시자가 볼 때는 효과가 이미 맞춰져 있다.
TEST(AbilityTagEffect_WatchersSeeTheResult) {
    TagEffectScene scene;
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Buff());
    scene.Start();
    float seen = 0.0f;
    uint32 told = 0;
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept {
            seen = scene.Level(2);
            ++told;
        });
    REQUIRE(function);
    auto watch = scene.Target().WatchTag(scene.world.Tag(Haste), TagWatchKind::Count,
                                         Move(function.Value()));
    REQUIRE(watch);
    scene.Add(Haste, 2);
    CHECK(seen == 2.0f && told == 1);
    scene.Add(Haste);
    CHECK(seen == 3.0f && told == 2);
}

// 테이블도 다 읽어야 시작한다. 처음 효과가 준 태그부터 센다.
TEST(AbilityTagEffect_StartsAfterTheStartingEffects) {
    TagEffectScene scene;
    AbilityLogs logs;
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Buff());
    (void)scene.Granting(Haste);
    scene.Publish();
    const StartingSpec effect{PreloadScene::Id(3)};
    scene.Give(Span<const StartingSpec>(&effect, 1));
    // 시작하기 전에 받은 태그도 센다.
    scene.Add(Haste);
    CHECK(!scene.Target().IsReadyToStart() && scene.Level(2) == 0.0f);
    CHECK(scene.Target().TagEffects().asset == PreloadScene::Id(1));
    REQUIRE(scene.world.Frame());
    CHECK(scene.Level(2) == 0.0f);
    scene.Settle();
    CHECK(scene.Target().IsReadyToStart() && scene.Level(2) == 0.0f);
    REQUIRE(scene.world.Frame());
    CHECK(scene.Level(2) == 2.0f && logs.Took(0));
}

// 읽지 못하면 Error를 남기고 테이블 없이 시작한다.
TEST(AbilityTagEffect_StartsWithoutABrokenTable) {
    AbilityLogs logs;
    {
        TagEffectScene scene;
        const ObjectHandle haste = scene.assets.Effect();
        (void)scene.assets.AddTagEntry(scene.table, Haste, haste);
        scene.Start();
        CHECK(logs.Took(3, 0, "starts without Tag Effect Table"));
        scene.Add(Haste);
        CHECK(scene.Level(2) == 0.0f && logs.Took(0));
    }

    TagEffectScene scene;
    scene.Publish();
    const ObjectHandle target = AddAbilities(*scene.world.world, scene.world.Spawn(), {}, {},
                                             PreloadScene::Id(MissingPackage));
    CHECK(logs.Took(1, 0, "starts without Tag Effect Table"));
    CHECK(scene.world.Abilities(target).IsReadyToStart());
    REQUIRE(scene.world.Frame());
    CHECK(logs.Took(0));
}

// 게임 규칙을 정하지 않는 클라이언트는 테이블을 읽지 않는다.
TEST(AbilityTagEffect_OnlyTheAuthorityResponds) {
    AbilityLogs logs;
    for (const NetMode mode : {NetMode::Standalone, NetMode::DedicatedServer, NetMode::Client}) {
        TagEffectScene scene;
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
        (void)AddAbilities(world, actor.Value(), {}, {}, PreloadScene::Id(MissingPackage));
        CHECK(logs.Took(mode == NetMode::Client ? 0 : 1));
    }
}

// 여러 효과를 거쳐 도는 것은 데이터로 알 수 없다. 멈추고 알린다.
TEST(AbilityTagEffect_StopsAnEndlessCircle) {
    TagEffectScene scene;
    AbilityLogs logs;
    const ObjectHandle first = scene.Granting(Other);
    const ObjectHandle second = scene.Granting(Slow);
    (void)scene.assets.AddTagEntry(scene.table, Haste, first, Slow);
    (void)scene.assets.AddTagEntry(scene.table, Other, second);
    scene.Start();
    scene.Add(Haste);
    CHECK(logs.Took(1, 0, "removed and applied each other more than"));
    // 고리를 끊으면 다시 맞춘다.
    scene.Add(Haste);
    CHECK(logs.Took(0) && scene.Level(2) == 1.0f && scene.Level(3) == 1.0f);
}

// 효과가 부른 게임 코드가 컴포넌트를 World에서 뺀다. 남은 효과는 걸지 않는다.
TEST(AbilityTagEffect_ComponentMayLeave) {
    TagEffectScene scene;
    AbilityLogs logs;
    const ObjectHandle first = scene.Buff();
    TagEffectEntry& entry = scene.assets.AddTagEntry(scene.table, Haste, first);
    scene.assets.Append<TagEffectEntry>(entry.Handle(), entry.effects, scene.Buff());
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Buff());
    scene.Start();
    uint32 applied = 0;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEffectEvent& event) noexcept {
        if (event.kind == AbilityEffectEventKind::Applied) {
            ++applied;
            scene.LeaveNow();
        }
    });
    scene.Add(Haste);
    CHECK(applied == 1 && logs.Took(0));
    CHECK(!scene.world.world->Resolve<AbilitySystemComponent>(scene.target));
}

// 면역의 알림에서 떠난다. 걸지 못한 것은 오류가 아니다.
TEST(AbilityTagEffect_ComponentMayLeaveWhenAnEffectIsBlocked) {
    TagEffectScene scene;
    AbilityLogs logs;
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Granting(Other));
    scene.Start();
    const ObjectHandle shield = scene.Buff();
    scene.assets.AddTag(scene.assets.AddQuery(scene.assets.AddRule<EffectImmunity>(shield).queries)
                            .owningTags.required,
                        Other);
    (void)scene.Apply(scene.assets.Built(shield));
    uint32 blocked = 0;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEffectEvent& event) noexcept {
        if (event.kind == AbilityEffectEventKind::Blocked) {
            ++blocked;
            scene.LeaveNow();
        }
    });
    scene.Add(Haste);
    CHECK(blocked == 1 && logs.Took(0));
    CHECK(!scene.world.world->Resolve<AbilitySystemComponent>(scene.target));
    scene.EndWorld();
}

// 처음 효과가 부른 게임 코드가 Actor를 없앴다. 프레임이 끝나기 전이어도 테이블을 듣지 않는다.
TEST(AbilityTagEffect_DoesNotStartOnADyingActor) {
    TagEffectScene scene;
    AbilityLogs logs;
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Buff());
    (void)scene.Granting(Haste);
    scene.Publish();
    const StartingSpec effect{PreloadScene::Id(3)};
    scene.Give(Span<const StartingSpec>(&effect, 1));
    scene.Settle();
    uint32 applied = 0;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEffectEvent& event) noexcept {
        if (event.kind == AbilityEffectEventKind::Applied) {
            ++applied;
            CHECK(scene.world.world->DestroyComponent(scene.target));
        }
    });
    REQUIRE(scene.world.Frame());
    CHECK(applied == 1 && logs.Took(0));
}

// 메모리가 모자라 걸지 못한 것은 다음에 셀 때 맞춘다.
TEST(AbilityTagEffect_RecoversFromAllocationFailure) {
    TagEffectScene scene;
    AbilityLogs logs;
    const ObjectHandle haste = scene.Buff();
    (void)scene.assets.Modifier(haste, "maxHealth", AttributeOp::Add,
                                scene.assets.Leveled(haste, 10.0f));
    (void)scene.assets.AddTagEntry(scene.table, Haste, haste);
    scene.Start();
    uint32 failed = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        const tags::TagId tag = scene.world.Tag(Haste);
        scene.world.memory.FailOnAttempt(attempt);
        const auto added = scene.Target().AddLooseTag(tag);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        failed += added && scene.Level(2) == 0.0f ? 1u : 0u;
        CHECK(!finished || (scene.Level(2) == 1.0f && logs.Took(0)));
        scene.Add(Other);
        CHECK(scene.Level(2) == (added ? 1.0f : 0.0f));
        CHECK(scene.world.Current(scene.target, scene.keys.maxHealth) == (added ? 110.0f : 100.0f));
        scene.Remove(Other);
        if (added) {
            scene.Remove(Haste);
        }

        CHECK(scene.Level(2) == 0.0f);
        (void)logs.Took(0);
    }

    CHECK(failed > 0);
}

// --- 에셋 ---

TEST(AbilityTagEffect_BuildsTheTable) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle table = scene.TagTable();
    const ObjectHandle haste = scene.Effect();
    const ObjectHandle slow = scene.Effect();
    const ObjectHandle linked = scene.Effect();
    scene.Edit(haste).durationPolicy = Infinite;
    scene.Edit(slow).durationPolicy = Infinite;
    // 효과가 가리키는 효과도 사본에 든다.
    AbilityEffect& data = scene.Edit(slow);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 1;
    scene.Append<AbilityEffect>(slow, data.overflowEffects, linked);
    TagEffectEntry& first = scene.AddTagEntry(table, Haste, haste, Slow, slow);
    first.countLimit = 4;
    (void)scene.AddTagEntry(table, Other, haste);
    const auto built = scene.BuildTable(table);
    REQUIRE(built);
    const AbilityTemplateSet& set = *built.Value();
    REQUIRE(set.TagEffects().Size() == 2 && set.Effects().Size() == 3);
    const auto assetOf = [&](const TagEffectTemplate::Side& side) noexcept {
        return side.effects.Size() == 1 ? set.Effect(side.effects[0]).asset : AssetId{};
    };
    const TagEffectTemplate& entry = set.TagEffects()[0];
    CHECK(entry.positive.tag == scene.dictionary.Find(Haste) && entry.positive.countLimit == 4);
    CHECK(entry.opposing.tag == scene.dictionary.Find(Slow));
    CHECK(entry.opposing.countLimit == TagEffectTemplate::Side::NoLimit);
    CHECK(assetOf(entry.positive) == scene.Edit(haste).Id());
    CHECK(assetOf(entry.opposing) == scene.Edit(slow).Id());
    const TagEffectTemplate& second = set.TagEffects()[1];
    CHECK(second.positive.effects[0] == entry.positive.effects[0]);
    CHECK(!second.opposing.tag.IsValid() && second.opposing.effects.IsEmpty());
    CHECK(scene.Built(haste)->TagEffects().IsEmpty() && logs.Took(0));
}

// 테이블의 잘못과 효과의 잘못을 모두 알린다.
TEST(AbilityTagEffect_ReportsEveryProblem) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle table = scene.TagTable();
    const ObjectHandle broken = scene.Effect();
    // 기간이 없다.
    scene.Edit(broken).durationPolicy = EffectDurationPolicy::Timed;
    (void)scene.AddTagEntry(table, "", broken);
    CHECK(scene.BuildTable(table).Error() == ErrorCode::InvalidArgument);
    // 태그가 없음, 태그 없는 쪽의 효과, 효과의 기간이 없음.
    CHECK(logs.Took(3, 0, "Ability Effect"));
    CHECK(scene.BuildTable(broken).Error() == ErrorCode::TypeMismatch && logs.Took(0));
}

TEST(AbilityTagEffect_FindsEachIssue) {
    const auto only = [](EffectScene& scene, ObjectHandle table, Kind kind) noexcept {
        const Array<TagEffectIssue> issues = scene.TableIssues(table);
        return issues.Size() == 1 && issues[0] == TagEffectIssue{kind, 0};
    };
    EffectScene scene;
    const auto buff = [&]() noexcept {
        const ObjectHandle effect = scene.Effect();
        scene.Edit(effect).durationPolicy = Infinite;
        return effect;
    };
    const ObjectHandle good = buff();
    const auto tableWith = [&](StringView tag, ObjectHandle effect, StringView opposingTag = {},
                               ObjectHandle opposingEffect = {}) noexcept {
        const ObjectHandle table = scene.TagTable();
        (void)scene.AddTagEntry(table, tag, effect, opposingTag, opposingEffect);
        return table;
    };
    CHECK(scene.TableIssues(tableWith(Haste, good)).IsEmpty());
    CHECK(scene.TableIssues(tableWith("", {}, Slow, good)).IsEmpty());
    // 한쪽만 효과가 있어도 된다.
    CHECK(scene.TableIssues(tableWith(Haste, good, Slow)).IsEmpty());

    const ObjectHandle empty = scene.TagTable();
    scene.Append<TagEffectTable>(empty, scene.Get<TagEffectTable>(empty).entries, ObjectHandle{});
    CHECK(only(scene, empty, Kind::UnreadableEntry));
    CHECK(only(scene, tableWith("", {}), Kind::MissingTag));
    CHECK(only(scene, tableWith(Haste, {}, Slow), Kind::MissingEffect));
    CHECK(only(scene, tableWith(Haste, good, "", good), Kind::EffectWithoutTag));
    CHECK(only(scene, tableWith(Haste, good, Haste), Kind::RelatedTags));
    CHECK(only(scene, tableWith(Haste, good, LongHaste), Kind::RelatedTags));
    CHECK(only(scene, tableWith(LongHaste, good, Haste), Kind::RelatedTags));
    CHECK(only(scene, tableWith(Haste, scene.Effect()), Kind::InstantEffect));

    const ObjectHandle unknown = scene.TagTable();
    scene.AddTagEntry(unknown, "", good).tag = tags::Tag{Guid{1, 2}};
    CHECK(only(scene, unknown, Kind::UnknownTag));

    const ObjectHandle missing = scene.TagTable();
    TagEffectEntry& entry = scene.AddTagEntry(missing, Haste, good);
    scene.Append<TagEffectEntry>(entry.Handle(), entry.effects, ObjectHandle{});
    CHECK(only(scene, missing, Kind::UnreadableEffect));

    const ObjectHandle inner = scene.Sub<AbilityEffect>(good);
    scene.Edit(inner).durationPolicy = Infinite;
    CHECK(only(scene, tableWith(Haste, inner), Kind::NotMainAsset));

    for (const StringView granted : {Haste, LongHaste, Slow}) {
        const ObjectHandle effect = buff();
        scene.AddTag(scene.AddRule<EffectGrantedTags>(effect).tags, granted);
        CHECK(only(scene, tableWith(Haste, effect, Slow), Kind::EffectGrantsItsTag));
        CHECK(scene.TableIssues(tableWith(Other, effect)).IsEmpty());
    }

    // 연출 신호의 태그도 대상이 갖는다.
    const ObjectHandle shown = buff();
    const ObjectHandle cue = scene.Sub<EffectCue>(shown);
    scene.AddTag(scene.Get<EffectCue>(cue).tags, LongHaste);
    scene.Append<AbilityEffect>(shown, scene.Edit(shown).cues, cue);
    CHECK(only(scene, tableWith(Haste, shown), Kind::EffectGrantsItsTag));

    for (uint32 kind = 0; kind <= static_cast<uint32>(Kind::EffectGrantsItsTag); ++kind) {
        CHECK(StringView(DescribeTagEffectIssue(static_cast<Kind>(kind))) !=
              StringView("unknown problem"));
    }
}

TEST(AbilityTagEffect_BuildReportsAllocationFailure) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle table = scene.TagTable();
    const ObjectHandle haste = scene.Effect();
    scene.Edit(haste).durationPolicy = Infinite;
    (void)scene.AddTagEntry(table, Haste, haste, Slow, haste);
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        const auto made = scene.BuildTable(table);
        scene.memory.DisableFailure();
        finished = made.Error() != ErrorCode::OutOfMemory;
        CHECK(!finished || (made.IsOk() && attempt > 1));
    }

    CHECK(logs.Took(0));
}

// 에셋 하나를 두 타입으로 읽을 수 없다.
TEST(AbilityTagEffect_TableIsNotAnEffect) {
    TagEffectScene scene;
    AbilityLogs logs;
    (void)scene.assets.AddTagEntry(scene.table, Haste, scene.Buff());
    scene.Publish();
    SoftObjectRef<TagEffectTable> table(scene.world.system);
    REQUIRE(table.TryAssign(PreloadScene::Id(1), StringView()));
    {
        auto wrong = scene.Subsystem().Preload(scene.Ref(PreloadScene::Id(1)));
        REQUIRE(wrong);
        CHECK(scene.Subsystem().Preload(table).Error() == ErrorCode::TypeMismatch);
        scene.Settle();
        CHECK(wrong.Value().Error() == ErrorCode::TypeMismatch);
        CHECK(logs.Took(1, 0, "could not be loaded"));

        // 잘못 읽은 것이 남아 있어도 맞는 타입으로는 읽는다.
        auto right = scene.Subsystem().Preload(table);
        REQUIRE(right);
        scene.Settle();
        CHECK(right.Value().IsReady() && right.Value().Templates()->TagEffects().Size() == 1);
        CHECK(!scene.Subsystem().FindTemplates(PreloadScene::Id(1)));
        CHECK(scene.Subsystem().Preload(scene.Ref(PreloadScene::Id(1))).Error() ==
              ErrorCode::TypeMismatch);
    }

    REQUIRE(table.TryAssign(PreloadScene::Id(1), "Inner"));
    CHECK(scene.Subsystem().Preload(table).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(0));
}

// --- 다시 저장한 테이블(3.7절) ---

namespace {

// Haste가 셋째 패키지의 효과를 거는 판이다. 첫 판은 둘째 것을 건다.
struct NextTable : AssetVersion {
    NextTable() noexcept {
        const ObjectHandle table = assets.TagTable();
        for (ObjectHandle& effect : effects) {
            effect = assets.Effect();
            assets.Edit(effect).durationPolicy = Infinite;
        }

        (void)assets.AddTagEntry(table, Haste, effects[1]);
    }

    ObjectHandle effects[2];
};

// NextTable이 이어받을 첫 판이다.
struct SavedTableScene : TagEffectScene {
    SavedTableScene() noexcept {
        cooked.refreshable = true;
        (void)assets.AddTagEntry(table, Haste, Buff());
        (void)Buff();
        Start();
    }

    // 컴포넌트가 새 판을 보게 한다.
    void Tick() noexcept {
        if (!world.Frame()) {
            platform::Fatal("Test world did not tick");
        }
    }
};

} // namespace

// 건 효과를 떼고 새 테이블로 다시 센다.
TEST(AbilityTagEffect_FollowsASavedTable) {
    NextTable next;
    SavedTableScene scene;
    AbilityLogs logs;
    scene.Add(Haste, 2);
    CHECK(scene.Level(2) == 2.0f && scene.Level(3) == 0.0f);
    next.Refresh(scene, TagEffectScene::TableOrder);
    scene.Tick();
    CHECK(scene.Level(2) == 0.0f && scene.Level(3) == 2.0f);
    scene.Add(Haste);
    CHECK(scene.Level(3) == 3.0f);
    scene.Remove(Haste, 3);
    CHECK(scene.Level(3) == 0.0f && logs.Took(0));
}

// 테이블이 가리키는 효과만 저장해도 새 효과로 다시 건다.
TEST(AbilityTagEffect_FollowsASavedEffect) {
    AssetVersion next;
    (void)next.assets.TagTable();
    (void)PreloadScene::AddMaxHealthTo(next.assets, 25.0f, Infinite);
    SavedTableScene scene;
    AbilityLogs logs;
    scene.Add(Haste);
    const AbilityEffectHandle old = scene.Handle(2);
    next.Refresh(scene, 2);
    scene.Tick();
    CHECK(scene.Level(2) == 1.0f && !(scene.Handle(2) == old));
    CHECK(scene.world.Current(scene.target, scene.keys.maxHealth) == 125.0f && logs.Took(0));
}

// 새 테이블로 옮기며 떼는 가운데 컴포넌트가 World를 떠난다.
TEST(AbilityTagEffect_MayLeaveWhileFollowingASavedTable) {
    NextTable next;
    SavedTableScene scene;
    AbilityLogs logs;
    scene.Add(Haste);
    bool left = false;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEffectEvent& event) noexcept {
        if (event.kind == AbilityEffectEventKind::Removed && !left) {
            left = true;
            // World의 Tick 안이라 그 프레임이 끝날 때 떠난다.
            CHECK(scene.world.world->DestroyComponent(scene.target));
        }
    });
    next.Refresh(scene, TagEffectScene::TableOrder);
    scene.Tick();
    CHECK(left && logs.Took(0));
}

// 어느 할당이 실패해도 한 효과만 걸려 있고, 다음 처리에 바로 선다.
TEST(AbilityTagEffect_FollowsASavedTableOutOfMemory) {
    constexpr usize MaxAttempts = 200;
    NextTable next;
    usize attempt = 1;
    for (; attempt < MaxAttempts; ++attempt) {
        SavedTableScene scene;
        AbilityLogs logs;
        scene.Add(Haste);
        next.Refresh(scene, TagEffectScene::TableOrder);
        scene.world.memory.FailOnAttempt(attempt);
        const bool ticked = scene.world.Frame();
        scene.world.memory.DisableFailure();
        REQUIRE(ticked);
        CHECK(scene.Level(2) + scene.Level(3) <= 1.0f);
        (void)logs.logs.Pump();
        const bool failed = logs.sink.errors != 0;
        scene.Add(Haste);
        scene.Tick();
        // 새 테이블을 만들지 못했으면 옛것으로, 아니면 새것으로 센다.
        CHECK(scene.Level(2) + scene.Level(3) == 2.0f);
        if (!failed) {
            CHECK(scene.Level(3) == 2.0f);
            break;
        }
    }

    CHECK(attempt > 3 && attempt < MaxAttempts);
}

} // namespace ability_tag_effect_tests_file
} // namespace
} // namespace rocks::test
