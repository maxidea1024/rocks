#include "AbilityTestSupport.h"

#include <Base/NumericLimits.h>

// 능력 컴포넌트의 태그 시험이다(Docs/Design/Abilities 2.5절).
namespace rocks::test {

namespace ability_tag_tests_file {

namespace {

using namespace ability_test;

struct TagLog {
    uint32 calls = 0;
    TagCountChange last{};
};

template <class Function>
AbilityWatchHandle Watch(AbilityScene& scene, ObjectHandle component, tags::TagId tag,
                         TagWatchKind kind, Function function) noexcept {
    auto made = AbilitySystemComponent::TagWatcher::TryCreate(scene.system, Move(function));
    if (!made) {
        platform::Fatal("Test watcher could not be made");
    }

    auto watch = scene.Abilities(component).WatchTag(tag, kind, Move(made.Value()));
    if (!watch) {
        platform::Fatal("Test watcher could not be added");
    }

    return Move(watch.Value());
}

AbilityWatchHandle Record(AbilityScene& scene, ObjectHandle component, tags::TagId tag,
                          TagWatchKind kind, TagLog& log) noexcept {
    return Watch(scene, component, tag, kind, [&log](const TagCountChange& change) noexcept {
        ++log.calls;
        log.last = change;
    });
}

} // namespace

TEST(AbilityTags_LooseTags) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    AbilitySystemComponent& abilities = scene.Abilities(scene.Make());
    const tags::TagId state = scene.Tag("State");
    const tags::TagId stunned = scene.Tag("State.Stunned");
    REQUIRE(abilities.OwnedTags() != nullptr && abilities.OwnedTags()->IsEmpty());
    REQUIRE(abilities.AddLooseTag(stunned, 2));
    CHECK(abilities.TagCount(stunned) == 2 && abilities.TagCount(state) == 2);
    CHECK(abilities.OwnedTags()->Has(state) && abilities.OwnedTags()->HasExact(stunned));
    REQUIRE(abilities.RemoveLooseTag(stunned));
    CHECK(abilities.TagCount(stunned) == 1 && logs.Took(0));

    // 건 것보다 많이 풀면 알리고 건 만큼 푼다.
    REQUIRE(abilities.RemoveLooseTag(stunned, 3));
    CHECK(abilities.TagCount(stunned) == 0 && abilities.OwnedTags()->IsEmpty());
    CHECK(logs.Took(0, 1, "remove the loose tag State.Stunned 3 times, but it was added 1 times"));
    REQUIRE(abilities.RemoveLooseTag(state));
    CHECK(logs.Took(0, 1, "added 0 times"));
}

TEST(AbilityTags_Errors) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    AbilitySystemComponent& abilities = scene.Abilities(scene.Make());
    const tags::TagId team = scene.Tag("Team");
    const tags::TagId unknown{scene.dictionary.Count() + 1};
    CHECK(abilities.AddLooseTag({}).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.AddLooseTag(unknown).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.RemoveLooseTag(unknown).Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.TagCount(unknown) == 0 && abilities.TagCount({}) == 0);
    CHECK(abilities.WatchTag(team, TagWatchKind::Count, {}).Error() == ErrorCode::InvalidArgument);
    auto made = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.system, [](const TagCountChange&) noexcept {});
    REQUIRE(made);
    CHECK(abilities.WatchTag(unknown, TagWatchKind::Count, Move(made.Value())).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(abilities.AddLooseTag(team, NumericLimits<uint32>::Max()));
    CHECK(abilities.AddLooseTag(team).Error() == ErrorCode::Overflow);
}

TEST(AbilityTags_NoDictionary) {
    AbilityScene scene(WorldKind::Game, false);
    REQUIRE(scene.Ready());
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    const tags::TagId team = scene.Tag("Team");
    CHECK(abilities.OwnedTags() == nullptr && abilities.TagCount(team) == 0);
    CHECK(abilities.AddLooseTag(team).Error() == ErrorCode::Unsupported);
    CHECK(abilities.RemoveLooseTag(team).Error() == ErrorCode::Unsupported);
    CHECK(abilities.WatchTag(team, TagWatchKind::Count, {}).Error() == ErrorCode::Unsupported);
    // 수치는 태그 사전 없이도 쓴다.
    CHECK(abilities.SetAttributeBase(VitalKeys{}.mana, 1.0f));
    CHECK(scene.Current(component, VitalKeys{}.mana) == 1.0f);
}

// Presence는 생기고 사라질 때만, Count는 수가 바뀔 때마다 부른다. 부모 태그의 감시자도 듣는다.
TEST(AbilityTags_Watchers) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle component = scene.Make();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    const tags::TagId state = scene.Tag("State");
    const tags::TagId stunned = scene.Tag("State.Stunned");
    const tags::TagId rooted = scene.Tag("State.Rooted");
    TagLog presence;
    TagLog count;
    TagLog other;
    AbilityWatchHandle first = Record(scene, component, state, TagWatchKind::Presence, presence);
    const AbilityWatchHandle second = Record(scene, component, state, TagWatchKind::Count, count);
    const AbilityWatchHandle third = Record(scene, component, rooted, TagWatchKind::Count, other);
    REQUIRE(abilities.AddLooseTag(stunned));
    CHECK(presence.calls == 1 && presence.last.tag == state && presence.last.ChangesPresence());
    CHECK(count.calls == 1 && count.last.old == 0 && count.last.now == 1 && other.calls == 0);
    REQUIRE(abilities.AddLooseTag(rooted, 2));
    CHECK(presence.calls == 1 && count.calls == 2 && count.last.now == 3 && other.calls == 1);
    REQUIRE(abilities.RemoveLooseTag(rooted, 2) && abilities.RemoveLooseTag(stunned));
    CHECK(presence.calls == 2 && presence.last.old == 1 && presence.last.now == 0);
    CHECK(count.calls == 4 && other.calls == 2 && other.last.now == 0);
    first.Reset();
    REQUIRE(abilities.AddLooseTag(stunned));
    CHECK(presence.calls == 2 && count.calls == 5);
}

// 태그 감시자가 수치를, 수치 감시자가 태그를 바꿔도 차례로 모두 알린다.
TEST(AbilityTags_WatchersMayChangeAttributes) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const AttributeKey mana = VitalKeys{}.mana;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    const tags::TagId stunned = scene.Tag("State.Stunned");
    const tags::TagId team = scene.Tag("Team");
    TagLog log;
    const AbilityWatchHandle drain = Watch(
        scene, component, stunned, TagWatchKind::Presence, [&](const TagCountChange&) noexcept {
            CHECK(abilities.SetAttributeBase(mana, 0.0f) && abilities.TagCount(team) == 0);
        });
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.system, [&](const AttributeChange& change) noexcept {
            CHECK(change.now == 0.0f && abilities.AddLooseTag(team) && log.calls == 0);
        });
    REQUIRE(function);
    const auto empty = abilities.WatchAttribute(mana, Move(function.Value()));
    REQUIRE(empty);
    const AbilityWatchHandle joined = Record(scene, component, team, TagWatchKind::Count, log);
    REQUIRE(abilities.AddLooseTag(stunned));
    CHECK(scene.Current(component, mana) == 0.0f && log.calls == 1);
}

// 서로 넣고 빼는 감시자는 정한 횟수에서 멈춘다. 버린 알림은 나중에 오지 않는다.
TEST(AbilityTags_EndlessChangesStop) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle component = scene.Make();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    const tags::TagId team = scene.Tag("Team");
    uint32 calls = 0;
    bool endless = true;
    const AbilityWatchHandle watch = Watch(
        scene, component, team, TagWatchKind::Presence, [&](const TagCountChange& change) noexcept {
            ++calls;
            if (endless) {
                CHECK(change.now == 0 ? abilities.AddLooseTag(team).IsOk()
                                      : abilities.RemoveLooseTag(team).IsOk());
            }
        });
    REQUIRE(abilities.AddLooseTag(team));
    constexpr uint32 Limit = detail::AbilitySystemState::MaxNotifications;
    CHECK(calls == Limit && logs.Took(1, 0, "remaining notifications are dropped"));
    endless = false;
    const uint32 kept = abilities.TagCount(team);
    REQUIRE(abilities.AddLooseTag(team));
    CHECK(calls == Limit + (kept == 0 ? 1u : 0u) && logs.Took(0));
}

// 컴포넌트가 World를 떠나면 태그도 등록도 끝난다.
TEST(AbilityTags_EndWithTheComponent) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const tags::TagId team = scene.Tag("Team");
    const ObjectHandle component = scene.Make();
    TagLog log;
    const AbilityWatchHandle watch = Record(scene, component, team, TagWatchKind::Count, log);
    REQUIRE(scene.Abilities(component).AddLooseTag(team) && log.calls == 1);
    REQUIRE(scene.world->DestroyComponent(component));
    CHECK(scene.Frame() && !watch.IsValid() && log.calls == 1);
}

} // namespace ability_tag_tests_file

} // namespace rocks::test
