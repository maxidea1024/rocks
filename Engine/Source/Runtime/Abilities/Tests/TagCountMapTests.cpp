#include "../Private/TagCountMap.h"

#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Tags/Tests/TagsTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 태그를 받은 수를 세는 시험이다(Docs/Design/Abilities 2.5절).
namespace rocks::test {

namespace tag_count_map_tests_file {

namespace {

using detail::TagCountMap;
using detail::TagGrant;

struct CountScene {
    CountScene() noexcept : memory(system), dictionary(system) {
        StringBuilder<256> report(system);
        ready =
            tags::tagstest::TryBuildFromText(
                system, R"({ tags: [ { name: "State.Stunned.Long" }, { name: "State.Rooted" } ] })",
                dictionary, report)
                .IsOk();
    }

    tags::TagId Tag(StringView name) const noexcept {
        return dictionary.Find(name);
    }

    SystemAllocator system;
    NFailAllocator memory;
    tags::TagDictionary dictionary;
    bool ready = false;
};

// 다음 알림이 tag의 old → now인지다.
bool Popped(TagCountMap& map, tags::TagId tag, uint32 old, uint32 now) noexcept {
    const Optional<TagCountChange> change = map.PopChange();
    return change.HasValue() && change.Value().tag == tag && change.Value().old == old &&
           change.Value().now == now;
}

} // namespace

// 태그 하나를 받으면 조상의 수도 오른다. 두 몫은 따로 센다.
TEST(TagCountMap_CountsParentsAndGrants) {
    CountScene scene;
    REQUIRE(scene.ready);
    TagCountMap map(scene.dictionary, scene.system);
    const tags::TagId state = scene.Tag("State");
    const tags::TagId stunned = scene.Tag("State.Stunned");
    const tags::TagId longStun = scene.Tag("State.Stunned.Long");
    const tags::TagId rooted = scene.Tag("State.Rooted");
    CHECK(map.Count(state) == 0 && map.Remove(stunned, TagGrant::Loose) == 0);
    REQUIRE(map.TryAdd(longStun, TagGrant::Effect, 2));
    REQUIRE(map.TryAdd(stunned, TagGrant::Loose));
    REQUIRE(map.TryAdd(rooted, TagGrant::Loose, 0));
    CHECK(map.Count(state) == 3 && map.Count(stunned) == 3 && map.Count(longStun) == 2);
    CHECK(map.Count(rooted) == 0 && !map.Owned().Has(rooted));
    CHECK(map.GrantedCount(longStun, TagGrant::Effect) == 2);
    CHECK(map.GrantedCount(longStun, TagGrant::Loose) == 0);
    CHECK(map.GrantedCount(stunned, TagGrant::Loose) == 1);
    CHECK(map.GrantedCount(state, TagGrant::Loose) == 0);
    CHECK(map.Owned().HasExact(longStun) && map.Owned().Has(state) && !map.Owned().HasExact(state));

    // 코드는 효과가 준 것을 빼지 못한다. 준 것보다 많이 빼면 준 만큼만 뺀다.
    CHECK(map.Remove(longStun, TagGrant::Loose, 5) == 0 && map.Count(longStun) == 2);
    CHECK(map.Remove(stunned, TagGrant::Loose, 5) == 1 && map.Count(stunned) == 2);
    CHECK(!map.Owned().HasExact(stunned) && map.Owned().Has(stunned));

    // 두 몫을 다 가진 태그는 둘 다 빠져야 없어진다.
    REQUIRE(map.TryAdd(longStun, TagGrant::Loose));
    CHECK(map.Remove(longStun, TagGrant::Effect, 2) == 2 && map.Owned().HasExact(longStun));
    CHECK(map.Remove(longStun, TagGrant::Loose) == 1 && map.Owned().IsEmpty());
    CHECK(map.Count(state) == 0 && map.Count(longStun) == 0);
}

// 집합이 그대로여도 수가 바뀌면 CountRevision이 오른다.
TEST(TagCountMap_RevisionsFollowTheSetAndTheCounts) {
    CountScene scene;
    REQUIRE(scene.ready);
    TagCountMap map(scene.dictionary, scene.system);
    const tags::TagId rooted = scene.Tag("State.Rooted");
    auto moved = [&, tags = map.Revision(),
                  counts = map.CountRevision()](bool set, bool count) mutable noexcept {
        const bool matches =
            (map.Revision() != tags) == set && (map.CountRevision() != counts) == count;
        tags = map.Revision();
        counts = map.CountRevision();
        return matches;
    };
    REQUIRE(map.TryAdd(rooted, TagGrant::Loose));
    CHECK(moved(true, true));
    REQUIRE(map.TryAdd(rooted, TagGrant::Effect, 2));
    CHECK(moved(false, true));
    REQUIRE(map.TryAdd(rooted, TagGrant::Effect, 0));
    CHECK(map.Remove(rooted, TagGrant::Loose, 0) == 0 && moved(false, false));
    CHECK(map.Remove(rooted, TagGrant::Loose) == 1 && moved(false, true));
    CHECK(map.Remove(rooted, TagGrant::Loose) == 0 && moved(false, false));
    CHECK(map.Remove(rooted, TagGrant::Effect, 5) == 2 && moved(true, true));
}

// 알림은 바뀐 순서대로 태그마다 하나다. 원래 수로 돌아온 태그는 빠진다.
TEST(TagCountMap_Changes) {
    CountScene scene;
    REQUIRE(scene.ready);
    TagCountMap map(scene.dictionary, scene.system);
    const tags::TagId state = scene.Tag("State");
    const tags::TagId stunned = scene.Tag("State.Stunned");
    const tags::TagId longStun = scene.Tag("State.Stunned.Long");
    const tags::TagId rooted = scene.Tag("State.Rooted");
    CHECK(!map.PopChange().HasValue());
    REQUIRE(map.TryAdd(stunned, TagGrant::Loose) && map.TryAdd(rooted, TagGrant::Effect));
    CHECK(Popped(map, stunned, 0, 1) && Popped(map, state, 0, 2) && Popped(map, rooted, 0, 1));
    CHECK(!map.PopChange().HasValue());

    // 다른 태그로 바꾸면 조상의 수는 그대로다.
    REQUIRE(map.TryAdd(longStun, TagGrant::Effect));
    CHECK(map.Remove(rooted, TagGrant::Effect) == 1);
    CHECK(Popped(map, longStun, 0, 1) && Popped(map, stunned, 1, 2) && Popped(map, rooted, 1, 0));
    CHECK(!map.PopChange().HasValue());

    // 버린 알림은 다시 오지 않고, 그 뒤는 지금 수부터 센다.
    REQUIRE(map.TryAdd(rooted, TagGrant::Loose, 3));
    map.DropChanges();
    CHECK(!map.PopChange().HasValue());
    CHECK(map.Remove(rooted, TagGrant::Loose) == 1 && Popped(map, rooted, 3, 2));
    CHECK(Popped(map, state, 5, 4) && !map.PopChange().HasValue());

    const TagCountChange appears{rooted, 0, 2};
    const TagCountChange grows{rooted, 1, 2};
    CHECK(appears.ChangesPresence() && !grows.ChangesPresence());
}

// 조상의 수가 넘쳐도 아무것도 바뀌지 않는다.
TEST(TagCountMap_Overflow) {
    CountScene scene;
    REQUIRE(scene.ready);
    TagCountMap map(scene.dictionary, scene.system);
    const tags::TagId state = scene.Tag("State");
    const tags::TagId stunned = scene.Tag("State.Stunned");
    const tags::TagId rooted = scene.Tag("State.Rooted");
    constexpr uint32 Most = NumericLimits<uint32>::Max();
    REQUIRE(map.TryAdd(stunned, TagGrant::Loose, Most));
    CHECK(map.TryAdd(rooted, TagGrant::Loose).Error() == ErrorCode::Overflow);
    CHECK(map.TryAdd(stunned, TagGrant::Effect).Error() == ErrorCode::Overflow);
    CHECK(map.Count(rooted) == 0 && !map.Owned().Has(rooted) && map.Count(state) == Most);
    CHECK(map.Remove(stunned, TagGrant::Loose, Most) == Most && map.Count(state) == 0);
    CHECK(map.TryAdd(rooted, TagGrant::Loose, Most));
}

TEST(TagCountMap_AddSurvivesAllocationFailure) {
    CountScene scene;
    REQUIRE(scene.ready);
    constexpr uint64 MaxAttempts = 32;
    const tags::TagId state = scene.Tag("State");
    const tags::TagId longStun = scene.Tag("State.Stunned.Long");
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished && attempt < MaxAttempts; ++attempt) {
        TagCountMap map(scene.dictionary, scene.memory);
        scene.memory.FailOnAttempt(attempt);
        const auto added = map.TryAdd(longStun, TagGrant::Effect);
        finished = added.IsOk();
        scene.memory.DisableFailure();
        if (!added) {
            ++failures;
            CHECK(added.Error() == ErrorCode::OutOfMemory);
            CHECK(map.Count(state) == 0 && map.Count(longStun) == 0 && map.Owned().IsEmpty());
            CHECK(!map.PopChange().HasValue());
            REQUIRE(map.TryAdd(longStun, TagGrant::Effect));
        }

        CHECK(map.Count(state) == 1 && map.Owned().HasExact(longStun));
    }

    CHECK(finished && failures > 0);
}

} // namespace tag_count_map_tests_file

} // namespace rocks::test
