#include "AbilityTaskTestSupport.h"

#include <Abilities/Tasks/WaitEventTask.h>
#include <Abilities/Tasks/WaitTagCountTask.h>
#include <Abilities/Tasks/WaitTagQueryTask.h>
#include <Abilities/Tasks/WaitTagTask.h>
#include <Base/InitializerList.h>
#include <Tags/TagQueryBuilder.h>

// 이벤트와 태그를 기다리는 능력 task다(Docs/Design/Abilities 7.2절).
namespace rocks::test {

namespace ability_wait_task_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityTaskScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using tags::TagQueryExpressionType;

constexpr StringView HitTag = "Event.Hit";
constexpr StringView CriticalTag = "Event.Hit.Critical";
constexpr StringView StunnedTag = "State.Stunned";
constexpr StringView LongTag = "State.Stunned.Long";
constexpr StringView RootedTag = "State.Rooted";
constexpr tags::TagId UnknownTag{1000000};

struct WaitScene : AbilityTaskScene {
    void SendTo(ObjectHandle system, StringView tag) noexcept {
        AbilityEventData event;
        event.tag = world.Tag(tag);
        if (!world.Abilities(system).SendEvent(event)) {
            platform::Fatal("Test event could not be sent");
        }
    }

    // word를 적는, 이벤트를 받는 함수다.
    auto Hearing(StringView word) noexcept {
        return [this, word](const AbilityEventData&) noexcept { Note(word); };
    }
};

} // namespace

// --- 이벤트 ---

TEST(WaitEventTask_HearsOnceByDefault) {
    WaitScene scene;
    float magnitude = 0.0f;
    auto task = WaitEventTask::Start(scene.Running(), {.tag = scene.world.Tag(HitTag)},
                                     [&](const AbilityEventData& event) noexcept {
                                         magnitude = event.magnitude;
                                         scene.Note("hit");
                                         // 함수 안에서 또 보내도 다시 듣지 않는다.
                                         scene.Send(HitTag);
                                     });
    REQUIRE(task);
    scene.Send("Event");
    CHECK(scene.Noted(""));
    AbilityEventData event;
    event.tag = scene.world.Tag(CriticalTag);
    event.magnitude = 7.0f;
    REQUIRE(scene.Abilities().SendEvent(event));
    CHECK(scene.Noted("hit") && magnitude == 7.0f && task.Value()->IsFinished());
    scene.Send(HitTag);
    CHECK(scene.Noted(""));
}

TEST(WaitEventTask_MayKeepListening) {
    WaitScene scene;
    auto any = WaitEventTask::Start(
        scene.Running(), {.tag = scene.world.Tag(HitTag), .once = false}, scene.Hearing("any"));
    auto exact = WaitEventTask::Start(
        scene.Running(), {.tag = scene.world.Tag(HitTag), .exact = true, .once = false},
        scene.Hearing("exact"));
    REQUIRE(any && exact);
    scene.Send(CriticalTag);
    CHECK(scene.Noted("any"));
    scene.Send(HitTag);
    CHECK(scene.Noted("any exact"));
    any.Value()->EndTask();
    scene.Send(HitTag);
    CHECK(scene.Noted("exact"));
    REQUIRE(scene.Running().Cancel());
    scene.Send(HitTag);
    CHECK(scene.Noted(""));
}

TEST(WaitEventTask_ListensToOthers) {
    WaitScene scene;
    const ObjectHandle other = scene.Other();
    REQUIRE(WaitEventTask::Start(scene.Running(),
                                 {.tag = scene.world.Tag(HitTag), .target = other, .once = false},
                                 scene.Hearing("other")));
    scene.Send(HitTag);
    CHECK(scene.Noted(""));
    scene.SendTo(scene.otherSystem, HitTag);
    CHECK(scene.Noted("other"));
    CHECK(WaitEventTask::Start(scene.Running(),
                               {.tag = scene.world.Tag(HitTag), .target = scene.world.Spawn()},
                               scene.Hearing("bad"))
              .Error() == ErrorCode::NotFound);
    CHECK(
        WaitEventTask::Start(scene.Running(), {.tag = UnknownTag}, scene.Hearing("bad")).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(WaitEventTask::Start(scene.Running(), {}, scene.Hearing("bad")).Error() ==
          ErrorCode::InvalidArgument);
    // 대상이 떠나면 더 올 것이 없다. 기다리는 능력은 그대로 돈다.
    REQUIRE(scene.world.world->DestroyActor(other) && scene.world.world->Settle());
    scene.Frame();
    CHECK(scene.Noted("") && scene.Running().IsActive());
    REQUIRE(scene.Running().End());
}

// 이벤트로 시작한 능력이 같은 이벤트를 기다리면 다음 것부터 듣는다. 전부터 기다리던 함수는 능력이
// 시작한 뒤에 듣는다.
TEST(WaitEventTask_DoesNotHearWhatStartedIt) {
    WaitScene scene;
    REQUIRE(WaitEventTask::Start(scene.Running(), {.tag = scene.world.Tag(HitTag), .once = false},
                                 scene.Hearing("before")));
    const ObjectHandle definition = scene.Definition();
    AbilityTrigger trigger;
    trigger.kind = AbilityTriggerKind::Event;
    trigger.tag = scene.assets.Tag(HitTag);
    REQUIRE(scene.Edit(definition).triggers.TryPushBack(trigger));
    const AbilityHandle combo = scene.Give(definition);
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Activate && ability.GrantHandle() == combo) {
            scene.Note("start");
            CHECK(WaitEventTask::Start(ability, {.tag = scene.world.Tag(HitTag)},
                                       scene.Hearing("second")));
        }
    });
    scene.Send(HitTag);
    CHECK(scene.Noted("start before"));
    scene.Send(HitTag);
    CHECK(scene.Noted("before second"));
    scene.probe.hook.Reset();
}

// 받은 이벤트를 되풀이해 보내면 한도에서 끊긴다.
TEST(WaitEventTask_StopsWhenTooDeep) {
    WaitScene scene;
    AbilityLogs logs;
    uint32 calls = 0;
    REQUIRE(WaitEventTask::Start(scene.Running(), {.tag = scene.world.Tag(HitTag), .once = false},
                                 [&](const AbilityEventData&) noexcept {
                                     ++calls;
                                     scene.Send(HitTag);
                                 }));
    scene.Send(HitTag);
    CHECK(calls == detail::AbilityWorldState::MaxDepth);
    CHECK(logs.Took(1, 0, "send each other too deep"));
}

// 능력 밖에서 듣는다.
TEST(AbilityEvent_CanBeWatched) {
    WaitScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto watcher = [&](StringView word) noexcept {
        auto made = AbilitySystemComponent::EventWatcher::TryCreate(scene.world.system,
                                                                    scene.Hearing(word));
        return made ? Move(made.Value()) : AbilitySystemComponent::EventWatcher{};
    };
    auto any = abilities.WatchEvents(scene.world.Tag(HitTag), watcher("any"));
    auto exact = abilities.WatchEvents(scene.world.Tag(HitTag), watcher("exact"), true);
    REQUIRE(any && exact);
    scene.Send(CriticalTag);
    CHECK(scene.Noted("any"));
    scene.Send(HitTag);
    CHECK(scene.Noted("any exact"));
    any.Value().Reset();
    scene.Send(HitTag);
    CHECK(scene.Noted("exact"));
    CHECK(abilities.WatchEvents(UnknownTag, watcher("bad")).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.WatchEvents(scene.world.Tag(HitTag), {}).Error() == ErrorCode::InvalidArgument);
    scene.LeaveNow();
    CHECK(!exact.Value().IsValid());
}

// --- 태그 ---

TEST(WaitTagTask_WaitsForPresence) {
    WaitScene scene;
    auto task = WaitTagTask::Start(scene.Running(), {.tag = scene.world.Tag(StunnedTag)},
                                   scene.Noting("stunned"));
    REQUIRE(task);
    scene.AddOwned(RootedTag);
    CHECK(scene.Noted(""));
    scene.AddOwned(LongTag);
    CHECK(scene.Noted("stunned") && task.Value()->IsFinished());
    // 이미 있으면 바로 부르고, 돌려받은 것은 끝난 것이다.
    auto ready = WaitTagTask::Start(scene.Running(), {.tag = scene.world.Tag(StunnedTag)},
                                    scene.Noting("already"));
    CHECK(ready && ready.Value()->IsFinished() && scene.Noted("already"));
}

TEST(WaitTagTask_WaitsForAbsence) {
    WaitScene scene;
    scene.AddOwned(LongTag);
    scene.AddOwned(LongTag);
    REQUIRE(WaitTagTask::Start(
        scene.Running(),
        {.tag = scene.world.Tag(StunnedTag), .until = WaitTagTask::Until::Absent, .once = false},
        scene.Noting("free")));
    scene.RemoveOwned(LongTag);
    CHECK(scene.Noted(""));
    scene.RemoveOwned(LongTag);
    CHECK(scene.Noted("free"));
    // 어긋났다가 다시 그렇게 될 때마다 부른다.
    scene.AddOwned(StunnedTag);
    CHECK(scene.Noted(""));
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.Noted("free"));
}

// 한 번만 듣는 것은 함수가 태그를 바꿔도 다시 부르지 않는다.
TEST(WaitTagTask_OnceIsOnce) {
    WaitScene scene;
    REQUIRE(
        WaitTagTask::Start(scene.Running(), {.tag = scene.world.Tag(RootedTag)}, [&]() noexcept {
            scene.Note("rooted");
            scene.RemoveOwned(RootedTag);
            scene.AddOwned(RootedTag);
        }));
    scene.AddOwned(RootedTag);
    CHECK(scene.Noted("rooted"));
}

TEST(WaitTagTask_WatchesOthers) {
    WaitScene scene;
    const ObjectHandle other = scene.Other();
    REQUIRE(WaitTagTask::Start(scene.Running(),
                               {.tag = scene.world.Tag(RootedTag), .target = other},
                               scene.Noting("other")));
    scene.AddOwned(RootedTag);
    CHECK(scene.Noted(""));
    REQUIRE(scene.world.Abilities(scene.otherSystem).AddLooseTag(scene.world.Tag(RootedTag)));
    CHECK(scene.Noted("other"));
    CHECK(WaitTagTask::Start(scene.Running(), {.tag = UnknownTag}, scene.Noting("bad")).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(WaitTagTask::Start(scene.Running(),
                             {.tag = scene.world.Tag(RootedTag), .target = scene.world.Spawn()},
                             scene.Noting("bad"))
              .Error() == ErrorCode::NotFound);
    CHECK(scene.Noted(""));
}

TEST(WaitTagCountTask_TellsEveryCount) {
    WaitScene scene;
    scene.AddOwned(LongTag);
    uint32 calls = 0;
    uint32 last = 0;
    auto task = WaitTagCountTask::Start(scene.Running(), {.tag = scene.world.Tag(StunnedTag)},
                                        [&](uint32 count) noexcept {
                                            ++calls;
                                            last = count;
                                        });
    REQUIRE(task);
    CHECK(calls == 0);
    scene.AddOwned(StunnedTag);
    CHECK(calls == 1 && last == 2);
    scene.RemoveOwned(LongTag);
    scene.RemoveOwned(StunnedTag);
    CHECK(calls == 3 && last == 0 && task.Value()->IsActive());
    CHECK(WaitTagCountTask::Start(scene.Running(), {.tag = UnknownTag}, [](uint32) noexcept {
          }).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.Running().End());
    scene.AddOwned(StunnedTag);
    CHECK(calls == 3);
}

// 태그가 붙어 시작한 능력은 시작하게 한 수를 이미 안다.
TEST(WaitTagCountTask_DoesNotHearWhatStartedIt) {
    WaitScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityTrigger trigger;
    trigger.kind = AbilityTriggerKind::TagAdded;
    trigger.tag = scene.assets.Tag(RootedTag);
    REQUIRE(scene.Edit(definition).triggers.TryPushBack(trigger));
    const AbilityHandle rooted = scene.Give(definition);
    uint32 calls = 0;
    uint32 last = 0;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Activate && ability.GrantHandle() == rooted) {
            scene.Note("start");
            CHECK(WaitTagCountTask::Start(ability, {.tag = scene.world.Tag(RootedTag)},
                                          [&](uint32 count) noexcept {
                                              ++calls;
                                              last = count;
                                          }));
        }
    });
    scene.AddOwned(RootedTag);
    CHECK(scene.Noted("start") && calls == 0);
    scene.AddOwned(RootedTag);
    CHECK(calls == 1 && last == 2);
    scene.probe.hook.Reset();
}

// 앞의 감시자가 도로 뗀 태그도 알린 것이면 듣는다. 질의는 그때의 태그를 본다.
TEST(WaitTagTask_HearsWhatWasUndone) {
    WaitScene scene;
    auto undo = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange& change) noexcept {
            if (change.now != 0) {
                scene.RemoveOwned(RootedTag);
            }
        });
    REQUIRE(undo);
    const auto watch = scene.Abilities().WatchTag(scene.world.Tag(RootedTag),
                                                  TagWatchKind::Presence, Move(undo.Value()));
    REQUIRE(watch);
    REQUIRE(WaitTagTask::Start(scene.Running(), {.tag = scene.world.Tag(RootedTag)},
                               scene.Noting("tag")));
    REQUIRE(WaitTagQueryTask::Start(scene.Running(),
                                    scene.Query(TagQueryExpressionType::AnyTagsMatch, {RootedTag}),
                                    {}, scene.Noting("query")));
    scene.AddOwned(RootedTag);
    CHECK(scene.Noted("tag"));
    CHECK(scene.Abilities().TagCount(scene.world.Tag(RootedTag)) == 0);
}

// 대상이 떠나도 기다리는 능력은 그대로다.
TEST(WaitTagTasks_OutliveTheirTarget) {
    WaitScene scene;
    const ObjectHandle other = scene.Other();
    REQUIRE(WaitTagTask::Start(scene.Running(),
                               {.tag = scene.world.Tag(RootedTag), .target = other},
                               scene.Noting("bad")));
    REQUIRE(WaitTagCountTask::Start(scene.Running(),
                                    {.tag = scene.world.Tag(RootedTag), .target = other},
                                    [&](uint32) noexcept { scene.Note("bad"); }));
    REQUIRE(WaitTagQueryTask::Start(scene.Running(),
                                    scene.Query(TagQueryExpressionType::AnyTagsMatch, {RootedTag}),
                                    {.target = other}, scene.Noting("bad")));
    REQUIRE(scene.world.world->DestroyActor(other) && scene.world.world->Settle());
    scene.Frame();
    scene.AddOwned(RootedTag);
    CHECK(scene.Noted("") && scene.Running().IsActive());
}

// --- 질의 ---

TEST(WaitTagQueryTask_FollowsTheQuery) {
    WaitScene scene;
    const tags::TagQuery free =
        scene.Query(TagQueryExpressionType::NoTagsMatch, {StunnedTag, RootedTag});
    REQUIRE(WaitTagQueryTask::Start(scene.Running(), free, {.once = false}, scene.Noting("free")));
    CHECK(scene.Noted("free"));
    REQUIRE(WaitTagQueryTask::Start(
        scene.Running(), free, {.until = WaitTagQueryTask::Until::Fails}, scene.Noting("held")));
    CHECK(scene.Noted(""));
    scene.AddOwned("Team");
    CHECK(scene.Noted(""));
    scene.AddOwned(LongTag);
    CHECK(scene.Noted("held"));
    scene.AddOwned(RootedTag);
    scene.RemoveOwned(LongTag);
    CHECK(scene.Noted(""));
    scene.RemoveOwned(RootedTag);
    CHECK(scene.Noted("free"));
}

// 정확히 견주는 질의는 상위 태그의 수가 그대로여도 달라진다.
TEST(WaitTagQueryTask_SeesExactChanges) {
    WaitScene scene;
    scene.AddOwned(StunnedTag);
    const tags::TagQuery exact =
        scene.Query(TagQueryExpressionType::AllTagsExactMatch, {StunnedTag});
    REQUIRE(WaitTagQueryTask::Start(
        scene.Running(), exact, {.until = WaitTagQueryTask::Until::Fails}, scene.Noting("gone")));
    CHECK(scene.Noted(""));
    // 한 처리 안에서 상위 태그가 하위 태그로 바뀐다. State.Stunned의 수는 1 그대로다.
    detail::AbilitySystemState& state = scene.world.State(scene.component);
    REQUIRE(state.Tags()->TryAdd(scene.world.Tag(LongTag), detail::TagGrant::Loose));
    CHECK(state.Tags()->Remove(scene.world.Tag(StunnedTag), detail::TagGrant::Loose) == 1);
    state.Flush();
    CHECK(scene.Noted("gone"));
}

TEST(WaitTagQueryTask_RefusesBadQueries) {
    WaitScene scene;
    const auto start = [&](const tags::TagQuery& query, ObjectHandle target = {}) noexcept {
        return WaitTagQueryTask::Start(scene.Running(), query, {.target = target},
                                       scene.Noting("bad"))
            .Error();
    };
    CHECK(start(tags::TagQuery(scene.world.system)) == ErrorCode::InvalidArgument);
    tags::TagQuery broken = scene.Query(TagQueryExpressionType::AnyTagsMatch, {RootedTag});
    REQUIRE(broken.tags.TryPushBack(scene.assets.Tag(RootedTag)));
    CHECK(start(broken) == ErrorCode::InvalidArgument);
    tags::TagQuery unknown(scene.world.system);
    REQUIRE(tags::TagQueryBuilder(unknown)
                .Begin(TagQueryExpressionType::NoTagsMatch)
                .Add(tags::Tag{Guid{3, 4}})
                .End()
                .Finish());
    CHECK(start(unknown) == ErrorCode::InvalidArgument);
    const tags::TagQuery good = scene.Query(TagQueryExpressionType::NoTagsMatch, {RootedTag});
    CHECK(start(good, scene.world.Spawn()) == ErrorCode::NotFound);
    CHECK(scene.Noted(""));
    // 다른 Actor의 태그를 본다.
    const ObjectHandle other = scene.Other();
    REQUIRE(WaitTagQueryTask::Start(scene.Running(), good,
                                    {.until = WaitTagQueryTask::Until::Fails, .target = other},
                                    scene.Noting("other")));
    scene.AddOwned(RootedTag);
    CHECK(scene.Noted(""));
    REQUIRE(scene.world.Abilities(scene.otherSystem).AddLooseTag(scene.world.Tag(RootedTag)));
    CHECK(scene.Noted("other"));
}

} // namespace ability_wait_task_tests_file
} // namespace rocks::test
