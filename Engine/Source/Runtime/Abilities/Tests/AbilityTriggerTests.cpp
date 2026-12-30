#include "AbilityListTestSupport.h"

#include <Abilities/AbilityActivationContext.h>
#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilityFailure.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/AttributeInitial.generated.h>
#include <Abilities/AttributeInitial.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Abilities/SendAbilityEvent.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <Tags/TagDictionary.h>
#include <Tags/Tests/TagsTestSupport.h>

// 이벤트와 태그로 스스로 시작하는 능력의 시험이다(Docs/Design/Abilities 6.6절).
namespace rocks::test {

namespace ability_trigger_tests_file {

namespace {

using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::EffectScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestVitalsSet;

constexpr StringView HitTag = "Event.Hit";
constexpr StringView CriticalTag = "Event.Hit.Critical";
constexpr StringView StunnedTag = "State.Stunned";

// effects의 정의에 항목을 더한다.
void AddTrigger(EffectScene& assets, ObjectHandle definition, AbilityTriggerKind kind,
                StringView tag) noexcept {
    AbilityTrigger trigger;
    trigger.kind = kind;
    trigger.tag = assets.Tag(tag);
    if (!assets.EditDefinition(definition).triggers.TryPushBack(trigger)) {
        platform::Fatal("Test trigger could not be added");
    }
}

struct TriggerScene : AbilityListScene {
    TriggerScene() noexcept {
        auto heard = decltype(probe.onContext)::TryCreate(
            world.system,
            [this](TestAbilityCall, const AbilityActivationContext& context) noexcept {
                last = context.event;
                if (context.event != nullptr) {
                    lastTag = context.event->tag;
                    lastMagnitude = context.event->magnitude;
                    lastInstigator = context.event->instigator;
                    lastTarget = context.event->target;
                }
            });
        if (!heard) {
            platform::Fatal("Test function could not be made");
        }

        probe.onContext = Move(heard.Value());
    }

    // kind와 tag로 시작하는 능력이다.
    ObjectHandle Triggered(AbilityTriggerKind kind, StringView tag) noexcept {
        const ObjectHandle definition = Definition();
        AddTrigger(assets, definition, kind, tag);
        return definition;
    }

    AbilityEventData Event(StringView tag, float magnitude = 0.0f) noexcept {
        AbilityEventData event;
        event.tag = world.Tag(tag);
        event.magnitude = magnitude;
        return event;
    }

    // 시작한 수다. 오류면 Fatal이다.
    uint32 Send(const AbilityEventData& event) noexcept {
        const auto sent = Abilities().SendEvent(event);
        if (!sent) {
            platform::Fatal("Test event could not be sent");
        }

        return sent.Value();
    }

    uint32 Send(StringView tag) noexcept {
        return Send(Event(tag));
    }

    void RemoveOwned(StringView tag) noexcept {
        if (!Abilities().RemoveLooseTag(world.Tag(tag))) {
            platform::Fatal("Test tag could not be removed");
        }
    }

    bool IsActive(const AbilityHandle& ability) noexcept {
        return Abilities().IsAbilityActive(ability);
    }

    // 능력 체계가 있고 tag를 가진 Actor다.
    ObjectHandle ActorWith(StringView tag) noexcept {
        const ObjectHandle actor = world.Spawn();
        if (!world.Abilities(world.Give(actor)).AddLooseTag(world.Tag(tag))) {
            platform::Fatal("Test tag could not be added");
        }

        return actor;
    }

    // component의 태그 tag가 바뀔 때 function을 부른다.
    template <class Function>
    AbilityWatchHandle OnTag(StringView tag, Function function) noexcept {
        auto made = AbilitySystemComponent::TagWatcher::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test tag watcher could not be made");
        }

        auto watch =
            Abilities().WatchTag(world.Tag(tag), TagWatchKind::Presence, Move(made.Value()));
        if (!watch) {
            platform::Fatal("Test tag watcher could not be added");
        }

        return Move(watch.Value());
    }

    // 마지막으로 받은 문맥의 이벤트다. 부른 뒤에는 가리키는 것을 읽지 않는다.
    const AbilityEventData* last = nullptr;
    tags::TagId lastTag{};
    float lastMagnitude = 0.0f;
    ObjectHandle lastInstigator{};
    ObjectHandle lastTarget{};
};

} // namespace

// 상위 태그를 듣는 능력도 받는다. 맞는 항목이 여럿이어도 한 번이다.
TEST(AbilityEvent_StartsWhoHears) {
    TriggerScene scene;
    const AbilityHandle hit = scene.Give(scene.Triggered(AbilityTriggerKind::Event, HitTag));
    const AbilityHandle critical =
        scene.Give(scene.Triggered(AbilityTriggerKind::Event, CriticalTag));
    const AbilityHandle deaf = scene.Give(scene.Definition());
    const ObjectHandle twice = scene.Triggered(AbilityTriggerKind::Event, HitTag);
    AddTrigger(scene.assets, twice, AbilityTriggerKind::Event, CriticalTag);
    scene.Edit(twice).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle both = scene.Give(twice);
    // 태그로 시작하는 능력은 이벤트를 듣지 않는다.
    const AbilityHandle tagged = scene.Give(scene.Triggered(AbilityTriggerKind::TagAdded, HitTag));
    scene.journal.Clear();
    CHECK(scene.Send(CriticalTag) == 3);
    CHECK(scene.journal.Took("can1 Activated1 activate1 can2 Activated2 activate2 "
                             "can4 Activated4 activate4"));
    CHECK(!scene.IsActive(deaf) && !scene.IsActive(tagged));
    for (const AbilityHandle& ability : {hit, critical, both}) {
        REQUIRE(scene.Abilities().CancelAbility(ability));
    }

    scene.journal.Clear();
    CHECK(scene.Send(HitTag) == 2);
    CHECK(scene.journal.Took("can1 Activated1 activate1 can4 Activated4 activate4"));
    CHECK(scene.Send("Event") == 0 && scene.journal.Took(""));
    // 도는 능력은 막히고 까닭을 알린다. 시작마다 객체를 만드는 능력은 하나 더 돈다.
    CHECK(scene.Send(HitTag) == 1);
    CHECK(scene.journal.Took("Failed1AlreadyActive can4 Activated4 activate4"));
}

TEST(AbilityEvent_CarriesItsData) {
    TriggerScene scene;
    const AbilityHandle ability = scene.Give(scene.Triggered(AbilityTriggerKind::Event, HitTag));
    AbilityEventData event = scene.Event(CriticalTag, 12.0f);
    event.instigator = scene.world.Spawn();
    event.target = scene.world.Spawn();
    CHECK(scene.Send(event) == 1);
    // 베끼지 않고 보낸 것을 그대로 준다.
    CHECK(scene.last == &event && scene.lastTag == event.tag && scene.lastMagnitude == 12.0f);
    CHECK(scene.lastInstigator == event.instigator && scene.lastTarget == event.target);
    REQUIRE(scene.Abilities().CancelAbility(ability));
    CHECK(scene.Started(ability) && scene.last == nullptr);

    // 고른 능력을 이벤트로 시작하는 일은 triggers와 상관없다.
    const AbilityHandle deaf = scene.Give(scene.Definition());
    const auto activated = scene.Abilities().TryActivate(deaf, event);
    CHECK(activated && activated.Value().IsStarted() && scene.last == &event);
}

// 양쪽의 태그는 이벤트로 시작할 때만 본다.
TEST(AbilityEvent_ChecksBothSides) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::Event, HitTag);
    scene.assets.AddTag(scene.Edit(definition).source.required, "Team");
    scene.assets.AddTag(scene.Edit(definition).target.ignored, StunnedTag);
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.Give(definition);
    CHECK(scene.Started(ability));
    scene.journal.Clear();
    // 일으킨 쪽이 없거나 태그를 가질 수 없으면 태그가 없는 것이다.
    AbilityEventData event = scene.Event(HitTag);
    CHECK(scene.Send(event) == 0 && scene.journal.Took("Failed1TagsMissing"));
    event.instigator = scene.world.Spawn();
    CHECK(scene.Send(event) == 0 && scene.journal.Took("Failed1TagsMissing"));
    event.instigator = scene.ActorWith("Team");
    CHECK(scene.Send(event) == 1);
    // 이벤트에 적은 태그가 지금 태그보다 먼저다.
    event.instigatorTags.Emplace(scene.Tags({}));
    scene.journal.Clear();
    CHECK(scene.Send(event) == 0 && scene.journal.Took("Failed1TagsMissing"));
    event.instigator = {};
    event.instigatorTags.Emplace(scene.Tags({"Team"}));
    CHECK(scene.Send(event) == 1);

    // 당한 쪽을 적지 않으면 받은 쪽이다.
    scene.AddOwned("State.Stunned.Long");
    scene.journal.Clear();
    CHECK(scene.Send(event) == 0 && scene.journal.Took("Failed1TagsBlocked"));
    event.targetTags.Emplace(scene.Tags({}));
    CHECK(scene.Send(event) == 1);
    event.targetTags.Reset();
    event.target = scene.world.Spawn();
    CHECK(scene.Send(event) == 1);
    event.target = scene.ActorWith(StunnedTag);
    scene.journal.Clear();
    CHECK(scene.Send(event) == 0 && scene.journal.Took("Failed1TagsBlocked"));
    CHECK(scene.Started(ability));
}

TEST(AbilityEvent_RefusesBadEvents) {
    TriggerScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityHandle ability = scene.Give(scene.Triggered(AbilityTriggerKind::Event, HitTag));
    CHECK(abilities.SendEvent({}).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.TryActivate(ability, AbilityEventData{}).Error() == ErrorCode::InvalidArgument);
    AbilityEventData unknown;
    unknown.tag = tags::TagId{static_cast<uint32>(scene.world.dictionary.Count()) + 1u};
    CHECK(abilities.SendEvent(unknown).Error() == ErrorCode::InvalidArgument);
    // 다른 사전의 태그다.
    tags::TagDictionary other(scene.world.system);
    StringBuilder<256> report(scene.world.system);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.world.system,
                                             R"({ tags: [ { name: "Team" } ] })", other, report));
    AbilityEventData foreign = scene.Event(HitTag);
    foreign.instigatorTags.Emplace(other, scene.world.system);
    CHECK(abilities.SendEvent(foreign).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.TryActivate({}, scene.Event(HitTag)).Error() == ErrorCode::NotFound);

    uint32 asked = 0;
    auto whileAsked = decltype(scene.probe.whileAsked)::TryCreate(
        scene.world.system, [&](const TestAbility&) noexcept {
            ++asked;
            CHECK(abilities.SendEvent(scene.Event(HitTag)).Error() == ErrorCode::Busy);
        });
    REQUIRE(whileAsked);
    scene.probe.whileAsked = Move(whileAsked.Value());
    CHECK(scene.Send(HitTag) == 1 && asked == 1);
    scene.probe.whileAsked.Reset();
}

TEST(AbilityEvent_ReachesActors) {
    TriggerScene scene;
    const AbilityHandle ability = scene.Give(scene.Triggered(AbilityTriggerKind::Event, HitTag));
    World& world = *scene.world.world;
    const auto sent = SendAbilityEvent(world, scene.Abilities().GetOwner(), scene.Event(HitTag));
    CHECK(sent && sent.Value() == 1 && scene.IsActive(ability));
    REQUIRE(scene.Abilities().CancelAbility(ability));
    CHECK(SendAbilityEvent(world, scene.component, scene.Event(HitTag)) && scene.IsActive(ability));
    CHECK(SendAbilityEvent(world, scene.world.Spawn(), scene.Event(HitTag)).Error() ==
          ErrorCode::NotFound);
    CHECK(SendAbilityEvent(world, {}, scene.Event(HitTag)).Error() == ErrorCode::NotFound);
}

// 자신을 부르는 함수 안에서 온 이벤트는 베껴 두었다가 뒤에 쓴다. 여러 번 와도 첫 이벤트다.
TEST(AbilityEvent_DeferredStartKeepsACopy) {
    TriggerScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::Event, HitTag);
    scene.Edit(definition).retrigger = true;
    const AbilityHandle ability = scene.Give(definition);
    bool restarted = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate && !restarted) {
            restarted = true;
            AbilityEventData first = scene.Event(CriticalTag, 3.0f);
            first.instigatorTags.Emplace(scene.Tags({"Team"}));
            CHECK(first.context.custom.Emplace<AttributeInitial>(scene.world.types,
                                                                 scene.world.system));
            const auto activated = scene.Abilities().TryActivate(ability, first);
            CHECK(activated && activated.Value().outcome == AbilityActivationOutcome::Deferred);
            CHECK(scene.Send(scene.Event(HitTag, 4.0f)) == 0);
        }
    });
    CHECK(scene.Send(scene.Event(HitTag, 1.0f)) == 1);
    CHECK(scene.Object(ability).activations == 2 && scene.IsActive(ability));
    CHECK(scene.lastMagnitude == 3.0f && scene.lastTag == scene.world.Tag(CriticalTag));
    CHECK(logs.Took(0));
}

// 하나가 컴포넌트를 World에서 빼면 나머지는 시작하지 않는다.
TEST(AbilityEvent_MayLeaveTheWorld) {
    TriggerScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::Event, HitTag);
    (void)scene.Give(definition);
    (void)scene.Give(definition);
    scene.journal.Clear();
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate) {
            scene.LeaveNow();
        }
    });
    CHECK(scene.Send(HitTag) == 1 && logs.Took(0));
    CHECK(scene.journal.Took("can1 Activated1 activate1 end1! Ended1! removed1 Removed1 "
                             "removed2 Removed2"));
}

TEST(AbilityEvent_CloneIsWholeOrNothing) {
    AbilityScene scene;
    AbilityEventData event;
    event.tag = scene.Tag(HitTag);
    event.magnitude = 5.0f;
    event.instigator = scene.Spawn();
    event.target = scene.Spawn();
    event.object = scene.Spawn();
    event.object2 = scene.Spawn();
    event.instigatorTags.Emplace(scene.dictionary, scene.system);
    REQUIRE(event.instigatorTags.Value().TryAdd(scene.Tag("Team")));
    event.targetTags.Emplace(scene.dictionary, scene.system);
    REQUIRE(event.targetTags.Value().TryAdd(scene.Tag(StunnedTag)));
    REQUIRE(event.context.custom.Emplace<AttributeInitial>(scene.types, scene.system));
    event.context.causer = event.object;
    event.targetData.Emplace(*scene.world);
    REQUIRE(event.targetData.Value().AddActors(Span<const ObjectHandle>(&event.target, 1)));
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        const auto cloned = event.TryClone(scene.memory);
        finished = scene.memory.Attempts() < attempt;
        scene.memory.DisableFailure();
        REQUIRE(finished || cloned.Error() == ErrorCode::OutOfMemory);
        failures += finished ? 0u : 1u;
        if (!finished) {
            continue;
        }

        REQUIRE(cloned);
        const AbilityEventData& copy = cloned.Value();
        CHECK(copy.tag == event.tag && copy.magnitude == 5.0f);
        CHECK(copy.instigator == event.instigator && copy.target == event.target);
        CHECK(copy.object == event.object && copy.object2 == event.object2);
        CHECK(copy.context.causer == event.object);
        CHECK(copy.context.custom.Data() != nullptr &&
              copy.context.custom.Data() != event.context.custom.Data());
        REQUIRE(copy.instigatorTags.HasValue() && copy.targetTags.HasValue());
        CHECK(copy.instigatorTags.Value().HasExact(scene.Tag("Team")));
        CHECK(copy.targetTags.Value().HasExact(scene.Tag(StunnedTag)));
        CHECK(copy.targetData.HasValue() && copy.targetData.Value().Size() == 1);
    }

    CHECK(failures > 1);
}

// 베끼지 못하면 시작하지 않고 기다리지도 않는다.
TEST(AbilityEvent_DeferredStartSurvivesOutOfMemory) {
    TriggerScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::Event, HitTag);
    scene.Edit(definition).retrigger = true;
    const AbilityHandle ability = scene.Give(definition);
    AbilityEventData event = scene.Event(HitTag, 3.0f);
    event.instigatorTags.Emplace(scene.Tags({"Team"}));
    ErrorCode error = ErrorCode::None;
    bool restarted = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate && !restarted) {
            restarted = true;
            scene.world.memory.FailOnAttempt(1);
            error = scene.Abilities().TryActivate(ability, event).Error();
            scene.world.memory.DisableFailure();
        }
    });
    CHECK(scene.Started(ability) && error == ErrorCode::OutOfMemory);
    CHECK(scene.Object(ability).activations == 1 && logs.Took(0));
    // 다음에는 다시 미룬다.
    restarted = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate && !restarted) {
            restarted = true;
            CHECK(scene.Abilities().TryActivate(ability, event));
        }
    });
    CHECK(scene.Started(ability) && scene.Object(ability).activations == 3);
    CHECK(scene.lastMagnitude == 3.0f);
}

// 수가 바뀌는 것은 듣지 않는다. 잃어도 그대로 돈다.
TEST(AbilityTagTrigger_StartsWhenGained) {
    TriggerScene scene;
    const AbilityHandle ability =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagAdded, StunnedTag));
    scene.journal.Clear();
    scene.AddOwned("State.Stunned.Long");
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    const ObjectHandle owner = scene.Abilities().OwnerActor();
    CHECK(scene.lastTag == scene.world.Tag(StunnedTag) && scene.lastMagnitude == 1.0f);
    CHECK(scene.lastInstigator == owner && scene.lastTarget == owner);
    scene.AddOwned(StunnedTag);
    scene.RemoveOwned("State.Stunned.Long");
    CHECK(scene.journal.Took(""));
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.IsActive(ability) && scene.journal.Took(""));
    // 도는 가운데 또 얻으면 막힌 것을 알린다.
    scene.AddOwned(StunnedTag);
    CHECK(scene.journal.Took("Failed1AlreadyActive"));
    REQUIRE(scene.Object(ability).End());
    scene.RemoveOwned(StunnedTag);
    scene.AddOwned(StunnedTag);
    CHECK(scene.IsActive(ability));
}

TEST(AbilityTagTrigger_RunsWhilePresent) {
    TriggerScene scene;
    const AbilityHandle ability =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
    scene.journal.Clear();
    scene.AddOwned(StunnedTag);
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.journal.Took("end1! Ended1!"));
    // 스스로 끝났거나 막혔으면 다시 얻을 때까지 시작하지 않는다.
    scene.AddOwned(StunnedTag);
    REQUIRE(scene.Object(ability).End());
    scene.AddOwned("State.Stunned.Long");
    CHECK(!scene.IsActive(ability));
    REQUIRE(scene.Abilities().RemoveLooseTag(scene.world.Tag("State.Stunned.Long")));
    scene.RemoveOwned(StunnedTag);
    scene.probe.allows = false;
    scene.journal.Clear();
    scene.AddOwned(StunnedTag);
    CHECK(scene.journal.Took("can1 Failed1Rejected"));
    scene.probe.allows = true;
    scene.RemoveOwned(StunnedTag);
    // 코드가 먼저 시작시킨 것은 태그를 얻어도 그대로이고, 잃으면 취소된다.
    CHECK(scene.Started(ability));
    scene.journal.Clear();
    scene.AddOwned(StunnedTag);
    CHECK(scene.journal.Took(""));
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.journal.Took("end1! Ended1!"));
    // 취소되지 않기로 한 능력은 남는다.
    scene.AddOwned(StunnedTag);
    REQUIRE(scene.Object(ability).SetCancelable(false));
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.IsActive(ability));
}

// 받을 때 이미 가진 태그로 시작하는 것은 TagPresent뿐이다.
TEST(AbilityTagTrigger_TagMayComeFirst) {
    TriggerScene scene;
    scene.AddOwned(StunnedTag);
    scene.journal.Clear();
    const AbilityHandle present =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
    CHECK(scene.journal.Took("granted1 Granted1 can1 Activated1 activate1"));
    CHECK(scene.lastTag == scene.world.Tag(StunnedTag) && scene.lastMagnitude == 1.0f);
    const AbilityHandle added =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagAdded, StunnedTag));
    CHECK(scene.IsActive(present) && !scene.IsActive(added));
}

// 컴포넌트가 시작하기 전의 태그는 처음부터 있던 것이다.
TEST(AbilityTagTrigger_WaitsForTheStart) {
    AbilityScene world;
    EffectScene assets(&world.dictionary);
    const ObjectHandle component = world.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = world.Abilities(component);
    const auto give = [&](AbilityTriggerKind kind) noexcept {
        const ObjectHandle definition = assets.Definition();
        AddTrigger(assets, definition, kind, StunnedTag);
        const auto built = assets.BuildDefinition(definition);
        const auto given = built ? abilities.GiveAbility(built.Value())
                                 : Result<AbilityHandle>::Failure(built.Error());
        if (!given) {
            platform::Fatal("Test ability could not be given");
        }

        return given.Value();
    };
    const AbilityHandle added = give(AbilityTriggerKind::TagAdded);
    const AbilityHandle present = give(AbilityTriggerKind::TagPresent);
    REQUIRE(abilities.AddLooseTag(world.Tag(StunnedTag)));
    CHECK(!abilities.IsAbilityActive(added) && !abilities.IsAbilityActive(present));
    REQUIRE(world.Frame());
    CHECK(!abilities.IsAbilityActive(added) && abilities.IsAbilityActive(present));
    world.End();
}

// 여럿이면 모두 잃어야 취소된다.
TEST(AbilityTagTrigger_AnyOfSeveralTagsIsEnough) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag);
    AddTrigger(scene.assets, definition, AbilityTriggerKind::TagPresent, "State.Rooted");
    const AbilityHandle ability = scene.Give(definition);
    scene.AddOwned("State.Rooted");
    scene.journal.Clear();
    scene.AddOwned(StunnedTag);
    scene.RemoveOwned("State.Rooted");
    CHECK(scene.IsActive(ability) && scene.journal.Took(""));
    scene.RemoveOwned(StunnedTag);
    CHECK(!scene.IsActive(ability) && scene.journal.Took("end1! Ended1!"));
}

// 효과가 준 태그도 같다. 태그의 감시자는 능력이 시작한 뒤를 본다.
TEST(AbilityTagTrigger_WatchersSeeTheAbility) {
    TriggerScene scene;
    const AbilityHandle ability =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
    uint32 heard = 0;
    const AbilityWatchHandle watch =
        scene.OnTag(StunnedTag, [&](const TagCountChange& change) noexcept {
            ++heard;
            CHECK(scene.IsActive(ability) == (change.now != 0));
        });
    const ObjectHandle effect = scene.assets.Effect();
    scene.assets.SetDuration(effect, 1.0f);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(effect).tags, StunnedTag);
    const auto spec = scene.Abilities().MakeEffectSpec(scene.assets.Built(effect),
                                                       AbilityTemplateSet::Root, 1.0f);
    REQUIRE(spec);
    REQUIRE(scene.Abilities().ApplyEffect(spec.Value()));
    CHECK(heard == 1 && scene.IsActive(ability));
    REQUIRE(scene.world.Frame(1.1));
    CHECK(heard == 2 && !scene.IsActive(ability));
}

// 알리기 전에 사라진 태그로는 시작하지 않는다. 그 사이에 받은 능력도 그렇다.
TEST(AbilityTagTrigger_ShortTagsAreNotHeard) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag);
    (void)scene.Give(definition);
    scene.journal.Clear();
    const AbilityWatchHandle watch = scene.OnTag("Team", [&](const TagCountChange&) noexcept {
        scene.AddOwned(StunnedTag);
        (void)scene.Give(definition);
        scene.RemoveOwned(StunnedTag);
    });
    scene.AddOwned("Team");
    CHECK(scene.journal.Took("granted2 Granted2"));
    CHECK(!scene.IsActive(AbilityHandle{scene.component, 2}));
}

// 미룬 시작을 기다리는 사이에 태그를 잃으면 시작하지 않는다.
TEST(AbilityTagTrigger_LostWhileWaiting) {
    for (const bool loses : {true, false}) {
        TriggerScene scene;
        const AbilityHandle ability =
            scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
        scene.AddOwned(StunnedTag);
        scene.journal.Clear();
        bool ended = false;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == TestAbilityCall::End && !ended) {
                ended = true;
                scene.RemoveOwned(StunnedTag);
                scene.AddOwned(StunnedTag);
                if (loses) {
                    scene.RemoveOwned(StunnedTag);
                }
            }
        });
        REQUIRE(scene.Object(ability).End());
        CHECK(ended && scene.IsActive(ability) == !loses);
        CHECK(scene.journal.Took(loses ? "end1 Ended1" : "end1 Ended1 can1 Activated1 activate1"));
    }
}

// 빼기로 한 능력은 태그로도 이벤트로도 다시 시작하지 않는다.
TEST(AbilityTagTrigger_RemovedAbilitiesDoNotStart) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagAdded, StunnedTag);
    AddTrigger(scene.assets, definition, AbilityTriggerKind::Event, HitTag);
    const AbilityHandle ability = scene.Give(definition);
    CHECK(scene.Started(ability));
    REQUIRE(scene.Abilities().RemoveAbility(ability, AbilityRemoval::WhenEnded));
    scene.journal.Clear();
    scene.AddOwned(StunnedTag);
    CHECK(scene.Send(HitTag) == 0);
    CHECK(scene.journal.Took(""));
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.journal.Took("end1 Ended1 removed1 Removed1"));
}

// 알림이 무엇이 시작시켰는지 말한다.
TEST(AbilityTrigger_EventsTellTheCause) {
    TriggerScene scene;
    Array<AbilityStartCause> causes(scene.world.system);
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Activated || event.kind == AbilityEventKind::Failed) {
            CHECK(causes.TryPushBack(event.cause));
        }
    });
    const auto took = [&](AbilityStartCause started, AbilityStartCause failed) noexcept {
        const bool matched = causes.Size() == 2 && causes[0] == started && causes[1] == failed;
        causes.Clear();
        return matched;
    };
    const AbilityHandle hit = scene.Give(scene.Triggered(AbilityTriggerKind::Event, HitTag));
    CHECK(scene.Send(HitTag) == 1 && scene.Send(HitTag) == 0);
    CHECK(took(AbilityStartCause::Event, AbilityStartCause::Event));
    REQUIRE(scene.Object(hit).End());
    // 코드가 이벤트를 넘겨도 코드가 시작시킨 것이다.
    CHECK(scene.Abilities().TryActivate(hit, scene.Event(HitTag)) && !scene.Started(hit));
    CHECK(took(AbilityStartCause::Code, AbilityStartCause::Code));
    (void)scene.Give(scene.Triggered(AbilityTriggerKind::TagAdded, StunnedTag));
    scene.AddOwned(StunnedTag);
    scene.RemoveOwned(StunnedTag);
    scene.AddOwned(StunnedTag);
    CHECK(took(AbilityStartCause::TagAdded, AbilityStartCause::TagAdded));

    const ObjectHandle passive = scene.Definition();
    scene.Edit(passive).passive = true;
    (void)scene.Give(passive);
    scene.probe.allows = false;
    (void)scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
    CHECK(took(AbilityStartCause::Passive, AbilityStartCause::TagPresent));
}

// 태그로 시작할 때는 상대가 없으므로 source와 target을 보지 않는다.
TEST(AbilityTagTrigger_HasNoOtherSide) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagAdded, StunnedTag);
    AddTrigger(scene.assets, definition, AbilityTriggerKind::Event, HitTag);
    scene.assets.AddTag(scene.Edit(definition).source.required, "Team");
    scene.assets.AddTag(scene.Edit(definition).target.required, "Team");
    const AbilityHandle ability = scene.Give(definition);
    CHECK(scene.Send(HitTag) == 0 && !scene.IsActive(ability));
    scene.AddOwned(StunnedTag);
    CHECK(scene.IsActive(ability));
}

// 미룬 시작은 할 때의 태그를 본다. 처음 얻은 태그를 잃어도 다른 태그가 있으면 시작한다.
TEST(AbilityTagTrigger_AnotherTagKeepsTheWaitingStart) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag);
    AddTrigger(scene.assets, definition, AbilityTriggerKind::TagPresent, "State.Rooted");
    const AbilityHandle ability = scene.Give(definition);
    scene.AddOwned(StunnedTag);
    bool ended = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End && !ended) {
            ended = true;
            scene.RemoveOwned(StunnedTag);
            scene.AddOwned(StunnedTag);
            scene.AddOwned("State.Rooted");
            scene.RemoveOwned(StunnedTag);
        }
    });
    REQUIRE(scene.Object(ability).End());
    CHECK(ended && scene.IsActive(ability) && scene.lastTag == scene.world.Tag("State.Rooted"));
    scene.RemoveOwned("State.Rooted");
    CHECK(!scene.IsActive(ability));
}

// 태그를 기다리는 시작에 코드의 시작이 겹치면, 태그를 잃어도 코드의 시작은 한다.
TEST(AbilityTagTrigger_RequestedStartsAreNotLost) {
    for (const bool sendsEvent : {false, true}) {
        TriggerScene scene;
        const AbilityHandle ability =
            scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
        scene.AddOwned(StunnedTag);
        bool ended = false;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call != TestAbilityCall::End || ended) {
                return;
            }

            ended = true;
            scene.RemoveOwned(StunnedTag);
            scene.AddOwned(StunnedTag);
            const auto asked =
                sendsEvent ? scene.Abilities().TryActivate(ability, scene.Event(HitTag, 4.0f))
                           : scene.Abilities().TryActivate(ability);
            CHECK(asked && asked.Value().outcome == AbilityActivationOutcome::Deferred);
            scene.RemoveOwned(StunnedTag);
        });
        scene.journal.Clear();
        REQUIRE(scene.Object(ability).End());
        CHECK(ended && scene.IsActive(ability));
        CHECK(scene.journal.Took("end1 Ended1 can1 Activated1 activate1"));
        CHECK((scene.last != nullptr) == sendsEvent);
        CHECK(!sendsEvent || scene.lastMagnitude == 4.0f);
    }
}

// 기다리는 사이에 다른 길로 시작했으면 그대로 둔다. 다시 시작하지도, 실패를 알리지도 않는다.
TEST(AbilityTagTrigger_WaitingStartFindsItRunning) {
    for (const bool retrigger : {false, true}) {
        TriggerScene scene;
        const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag);
        scene.Edit(definition).retrigger = retrigger;
        const AbilityHandle ability = scene.Give(definition);
        const AbilityHandle other = scene.Give(scene.Definition());
        scene.AddOwned(StunnedTag);
        bool ended = false;
        scene.OnCall([&](TestAbilityCall call, TestAbility& object) noexcept {
            if (call == TestAbilityCall::End && object.GrantHandle() == ability && !ended) {
                ended = true;
                scene.RemoveOwned(StunnedTag);
                scene.AddOwned(StunnedTag);
            } else if (call == TestAbilityCall::Activate && object.GrantHandle() == other) {
                CHECK(scene.Object(ability).End());
                CHECK(scene.Started(ability));
                scene.journal.Clear();
            }
        });
        CHECK(scene.Started(other) && ended && scene.IsActive(ability));
        CHECK(scene.journal.Took(""));
    }
}

// 다시 시작시켜 끝나는 가운데 부탁한 시작은 지금 하려는 시작으로 된다. 태그를 기다리는 시작이 이미
// 있어도 한 번 더 돌지 않는다.
TEST(AbilityTagTrigger_RestartTakesTheRequestOfTheEnd) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag);
    scene.Edit(definition).retrigger = true;
    const AbilityHandle ability = scene.Give(definition);
    const AbilityHandle other = scene.Give(scene.Definition());
    scene.AddOwned(StunnedTag);
    uint32 ends = 0;
    scene.OnCall([&](TestAbilityCall call, TestAbility& object) noexcept {
        if (call == TestAbilityCall::End && object.GrantHandle() == ability) {
            ++ends;
            if (ends == 1) {
                scene.RemoveOwned(StunnedTag);
                scene.AddOwned(StunnedTag);
            } else {
                const auto asked = scene.Abilities().TryActivate(ability);
                CHECK(asked && asked.Value().outcome == AbilityActivationOutcome::Deferred);
            }
        } else if (call == TestAbilityCall::Activate && object.GrantHandle() == other) {
            CHECK(scene.Object(ability).End());
            CHECK(scene.Started(ability) && scene.Started(ability));
            scene.journal.Clear();
        }
    });
    CHECK(scene.Started(other) && ends == 2 && scene.IsActive(ability));
    CHECK(scene.journal.Took(""));
}

// 알림을 기다리는 태그는 아직 얻지 않은 것이다. 그사이 받은 능력은 알림이 올 때 시작한다.
TEST(AbilityTagTrigger_PendingTagStartsANewAbility) {
    TriggerScene scene;
    AbilityHandle ability;
    const AbilityWatchHandle watch = scene.OnTag("Team", [&](const TagCountChange&) noexcept {
        scene.AddOwned(StunnedTag);
        ability = scene.Give(scene.Triggered(AbilityTriggerKind::TagAdded, StunnedTag));
        CHECK(!scene.IsActive(ability));
    });
    scene.AddOwned("Team");
    CHECK(scene.IsActive(ability));
}

// 막힌 동안 얻은 태그의 능력과 스스로 시작하는 능력은 풀 때 시작한다. 잃은 태그의 것은 아니다.
TEST(AbilityTagTrigger_StartsWhenActivationIsReleased) {
    TriggerScene scene;
    const AbilityHandle stunned =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
    const AbilityHandle rooted =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, "State.Rooted"));
    const AbilityHandle added =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagAdded, StunnedTag));
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).passive = true;
    const AbilityHandle passive = scene.Give(definition);
    scene.AddOwned(StunnedTag);
    scene.AddOwned("State.Rooted");
    scene.RemoveOwned("State.Rooted");
    CHECK(!scene.IsActive(stunned) && !scene.IsActive(passive));
    REQUIRE(scene.Abilities().SetActivationInhibited(false));
    CHECK(scene.IsActive(stunned) && scene.IsActive(passive));
    CHECK(!scene.IsActive(rooted) && !scene.IsActive(added));
    // 스스로 끝난 것은 다시 막았다 풀어도 시작하지 않는다.
    REQUIRE(scene.Object(passive).End());
    REQUIRE(scene.Object(stunned).End());
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    REQUIRE(scene.Abilities().SetActivationInhibited(false));
    CHECK(!scene.IsActive(stunned) && !scene.IsActive(passive));
}

// 능력이 시작하며 건 태그로도 효과가 정리된 뒤에 감시자가 태그를 받는다.
TEST(AbilityTagTrigger_WatchersSeeSettledEffects) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag);
    scene.assets.AddTag(scene.Edit(definition).ownedTags, "State.Rooted");
    const AbilityHandle ability = scene.Give(definition);
    const ObjectHandle effect = scene.assets.Effect();
    scene.assets.SetDuration(effect, 10.0f);
    scene.assets.Modifier(effect, "maxHealth", AttributeOp::Add,
                          scene.assets.Leveled(effect, 50.0f));
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(effect).ongoing.ignored,
                        "State.Rooted");
    const auto spec = scene.Abilities().MakeEffectSpec(scene.assets.Built(effect),
                                                       AbilityTemplateSet::Root, 1.0f);
    REQUIRE(spec);
    const AttributeKey maxHealth = AttributeKey::Of<TestVitalsSet>("maxHealth");
    const float plain = scene.world.Current(scene.component, maxHealth);
    REQUIRE(scene.Abilities().ApplyEffect(spec.Value()));
    CHECK(scene.world.Current(scene.component, maxHealth) == plain + 50.0f);
    uint32 heard = 0;
    const AbilityWatchHandle watch =
        scene.OnTag(StunnedTag, [&](const TagCountChange& change) noexcept {
            ++heard;
            const bool present = change.now != 0;
            CHECK(scene.IsActive(ability) == present);
            CHECK(scene.world.Current(scene.component, maxHealth) ==
                  (present ? plain : plain + 50.0f));
        });
    scene.AddOwned(StunnedTag);
    scene.RemoveOwned(StunnedTag);
    CHECK(heard == 2);
}

// 감시자들의 고리로 알림을 버려도 태그를 가진 동안 도는 능력은 태그와 맞는다.
TEST(AbilityTagTrigger_FollowsDroppedNotifications) {
    for (const bool gains : {true, false}) {
        TriggerScene scene;
        AbilityLogs logs;
        const AbilityHandle ability =
            scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
        if (!gains) {
            scene.AddOwned(StunnedTag);
        }

        CHECK(scene.IsActive(ability) != gains);
        // Team과 Ability의 감시자가 서로의 태그를 끝없이 바꾼다. 기절은 마지막 알림 안에서 바꾸므로
        // 그 알림은 버려진다.
        uint32 heard = 0;
        const auto toggle = [&](StringView other) noexcept {
            ++heard;
            const tags::TagId tag = scene.world.Tag(other);
            const bool isLast = heard == detail::AbilitySystemState::MaxNotifications;
            if (isLast && gains) {
                scene.AddOwned(StunnedTag);
            } else if (isLast) {
                scene.RemoveOwned(StunnedTag);
            }

            if (scene.Abilities().TagCount(tag) == 0) {
                scene.AddOwned(other);
            } else {
                scene.RemoveOwned(other);
            }
        };
        const AbilityWatchHandle first =
            scene.OnTag("Team", [&](const TagCountChange&) noexcept { toggle("Ability"); });
        const AbilityWatchHandle second =
            scene.OnTag("Ability", [&](const TagCountChange&) noexcept { toggle("Team"); });
        scene.AddOwned("Team");
        CHECK(heard == detail::AbilitySystemState::MaxNotifications);
        CHECK(scene.IsActive(ability) == gains);
        CHECK(logs.Took(1, 0, "the remaining notifications are dropped"));
    }
}

// 잃은 알림만 버렸으면 남은 태그가 있어도 스스로 끝난 능력을 다시 시작하지 않는다.
TEST(AbilityTagTrigger_DroppedLossDoesNotRestart) {
    for (const bool endsBefore : {true, false}) {
        TriggerScene scene;
        AbilityLogs logs;
        const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag);
        AddTrigger(scene.assets, definition, AbilityTriggerKind::TagPresent, "State.Rooted");
        const AbilityHandle ability = scene.Give(definition);
        scene.AddOwned(StunnedTag);
        scene.AddOwned("State.Rooted");
        REQUIRE(scene.IsActive(ability));
        if (endsBefore) {
            REQUIRE(scene.Object(ability).End());
        }

        uint32 heard = 0;
        const AbilityWatchHandle watch = scene.OnTag("Team", [&](const TagCountChange&) noexcept {
            ++heard;
            if (heard == detail::AbilitySystemState::MaxNotifications) {
                scene.RemoveOwned(StunnedTag);
            }

            if (scene.Abilities().TagCount(scene.world.Tag("Team")) == 0) {
                scene.AddOwned("Team");
            } else {
                scene.RemoveOwned("Team");
            }
        });
        scene.AddOwned("Team");
        CHECK(heard == detail::AbilitySystemState::MaxNotifications);
        CHECK(scene.IsActive(ability) != endsBefore);
        CHECK(logs.Took(1, 0, "the remaining notifications are dropped"));
    }
}

// 시작하며 자기 태그를 지우고 끝나며 다시 거는 능력은 태그에 맞출 수 없다. 멈추고 알린다.
TEST(AbilityTagTrigger_EndlessCircleStops) {
    TriggerScene scene;
    AbilityLogs logs;
    const AbilityHandle ability =
        scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate) {
            scene.RemoveOwned(StunnedTag);
        } else if (call == TestAbilityCall::End) {
            scene.AddOwned(StunnedTag);
        }
    });
    scene.AddOwned(StunnedTag);
    CHECK(logs.Took(2, 0, "started and ended each other by tags"));
    // 능력을 빼면 끝난다.
    scene.OnCall([](TestAbilityCall, TestAbility&) noexcept {});
    CHECK(scene.Abilities().RemoveAbility(ability) && logs.Took(0));
}

// 시작마다 객체가 다른 능력도 태그를 잃으면 도는 것이 모두 취소된다.
TEST(AbilityTagTrigger_CancelsEveryExecution) {
    TriggerScene scene;
    const ObjectHandle definition = scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag);
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.Give(definition);
    scene.AddOwned(StunnedTag);
    CHECK(scene.Started(ability) && scene.IsActive(ability));
    scene.journal.Clear();
    scene.RemoveOwned(StunnedTag);
    CHECK(!scene.IsActive(ability) && scene.journal.Took("end1! Ended1! end1! Ended1!"));
}

// 태그로 시작하거나 취소되는 능력이 컴포넌트를 World에서 빼도 된다.
TEST(AbilityTagTrigger_ComponentMayLeave) {
    for (const TestAbilityCall when : {TestAbilityCall::Activate, TestAbilityCall::End}) {
        TriggerScene scene;
        AbilityLogs logs;
        (void)scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
        (void)scene.Give(scene.Triggered(AbilityTriggerKind::TagPresent, StunnedTag));
        if (when == TestAbilityCall::End) {
            scene.AddOwned(StunnedTag);
        }

        bool left = false;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == when && !left) {
                left = true;
                scene.LeaveNow();
            }
        });
        AbilitySystemComponent& abilities = scene.Abilities();
        const tags::TagId tag = scene.world.Tag(StunnedTag);
        if (when == TestAbilityCall::Activate) {
            (void)abilities.AddLooseTag(tag);
        } else {
            (void)abilities.RemoveLooseTag(tag);
        }

        CHECK(left && logs.Took(0));
    }
}

} // namespace ability_trigger_tests_file
} // namespace rocks::test
