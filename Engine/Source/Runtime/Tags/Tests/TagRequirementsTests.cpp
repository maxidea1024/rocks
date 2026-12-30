#include "TagsTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagQuery.generated.h>
#include <Tags/TagQueryBuilder.h>
#include <Tags/TagRequirements.generated.h>
#include <Tags/TagRequirements.h>
#include <Tags/TagValues.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace tag_requirements_tests_file {

using namespace rocks::tags;
using namespace rocks::tags::tagstest;

// 태그 조건 시험이다(Docs/Design/TagDictionary.ko.md 8절): 세 칸의 양성과 음성, 빈 조건, 사전에
// 없는 태그의 수, 깨진 질의, 할당 실패.

namespace {

constexpr StringView RequirementSource =
    R"({ tags: [ { name: "Status.Stunned" }, { name: "Status.Slowed" }, { name: "Team.Red" }, { name: "Team.Blue" } ] })";
// 사전에 없는 태그다.
constexpr Tag UnknownTag{Guid{7, 7}};

struct RequirementScene {
    RequirementScene() noexcept {
        StringBuilder<256> report(allocator);
        ready =
            static_cast<bool>(TryBuildFromText(allocator, RequirementSource, dictionary, report));
    }

    Tag Of(StringView name) const noexcept {
        return FromTagId(dictionary, dictionary.Find(name));
    }

    bool Hold(StringView name) noexcept {
        return live.TryAdd(dictionary.Find(name)).IsOk();
    }

    // stored를 풀어 live와 견준다. 푸는 데 실패하면 시험 실패다.
    bool Ask() noexcept {
        ResolvedTagRequirements resolved(dictionary, allocator);
        const auto unknown = resolved.Read(stored);
        CHECK(unknown && unknown.Value() == 0);
        CHECK(resolved.IsEmpty() == stored.IsEmpty());
        return resolved.Matches(live);
    }

    SystemAllocator allocator;
    TagDictionary dictionary{allocator};
    TagRequirements stored{allocator};
    TagIdSet live{dictionary, allocator};
    bool ready = false;
};

} // namespace

TEST(TagRequirements_EmptyAlwaysMatches) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Ask());
    REQUIRE(scene.Hold("Team.Red"));
    CHECK(scene.Ask());
}

TEST(TagRequirements_RequiredNeedsEveryTag) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    // 부모 태그는 하위 태그가 있으면 있는 것이다.
    REQUIRE(scene.stored.required.tags.TryPushBack(scene.Of("Status")));
    REQUIRE(scene.stored.required.tags.TryPushBack(scene.Of("Team.Red")));
    CHECK(!scene.Ask());
    REQUIRE(scene.Hold("Status.Stunned"));
    CHECK(!scene.Ask());
    REQUIRE(scene.Hold("Team.Red"));
    CHECK(scene.Ask());
}

TEST(TagRequirements_IgnoredRejectsAnyTag) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.stored.ignored.tags.TryPushBack(scene.Of("Status")));
    REQUIRE(scene.stored.ignored.tags.TryPushBack(scene.Of("Team.Blue")));
    REQUIRE(scene.Hold("Team.Red"));
    CHECK(scene.Ask());
    REQUIRE(scene.Hold("Status.Slowed"));
    CHECK(!scene.Ask());
}

TEST(TagRequirements_QueryJoinsTheOtherConditions) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    const Tag slowed = scene.Of("Status.Slowed");
    REQUIRE(TryMakeTagQuery(TagQueryExpressionType::AnyTagsMatch, Span<const Tag>(&slowed, 1),
                            scene.stored.query));
    CHECK(!scene.Ask());
    REQUIRE(scene.Hold("Status.Slowed"));
    CHECK(scene.Ask());
    REQUIRE(scene.stored.ignored.tags.TryPushBack(scene.Of("Status.Slowed")));
    CHECK(!scene.Ask());
}

TEST(TagRequirements_CopyOfItselfKeepsEverything) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.stored.required.tags.TryPushBack(scene.Of("Team.Red")));
    TagQueryBuilder builder(scene.stored.query);
    REQUIRE(
        builder.Begin(TagQueryExpressionType::AnyTagsMatch).Add(scene.Of("Status")).End().Finish());
    ResolvedTagRequirements resolved(scene.dictionary, scene.allocator);
    REQUIRE(resolved.Read(scene.stored));
    REQUIRE(resolved.TryCopyFrom(resolved));
    REQUIRE(scene.Hold("Team.Red"));
    CHECK(!resolved.Matches(scene.live));
    REQUIRE(scene.Hold("Status.Stunned"));
    CHECK(resolved.Matches(scene.live));
}

TEST(TagRequirements_CountsUnknownTags) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.stored.required.tags.TryPushBack(UnknownTag));
    REQUIRE(scene.stored.ignored.tags.TryPushBack(UnknownTag));
    REQUIRE(TryMakeTagQuery(TagQueryExpressionType::NoTagsMatch, Span<const Tag>(&UnknownTag, 1),
                            scene.stored.query));
    ResolvedTagRequirements resolved(scene.dictionary, scene.allocator);
    const auto unknown = resolved.Read(scene.stored);
    REQUIRE(unknown);
    CHECK(unknown.Value() == 3);
}

TEST(TagRequirements_RejectsMalformedQuery) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    // 태그가 하나 있다고 적고 태그가 없다.
    REQUIRE(scene.stored.query.expressions.TryPushBack(
        TagQueryExpression{TagQueryExpressionType::AnyTagsMatch, 1}));
    ResolvedTagRequirements resolved(scene.dictionary, scene.allocator);
    const auto unknown = resolved.Read(scene.stored);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::InvalidArgument);
}

TEST(TagRequirements_ReadReplacesTheOldConditions) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.stored.required.tags.TryPushBack(scene.Of("Team.Red")));
    ResolvedTagRequirements resolved(scene.dictionary, scene.allocator);
    REQUIRE(resolved.Read(scene.stored));
    CHECK(!resolved.Matches(scene.live));

    const TagRequirements empty(scene.allocator);
    REQUIRE(resolved.Read(empty));
    CHECK(resolved.IsEmpty());
    CHECK(resolved.Matches(scene.live));
}

TEST(TagRequirements_ReportsAllocationFailure) {
    RequirementScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.stored.required.tags.TryPushBack(scene.Of("Team.Red")));
    REQUIRE(scene.stored.ignored.tags.TryPushBack(scene.Of("Team.Blue")));
    const Tag slowed = scene.Of("Status.Slowed");
    REQUIRE(TryMakeTagQuery(TagQueryExpressionType::AnyTagsMatch, Span<const Tag>(&slowed, 1),
                            scene.stored.query));
    test::NFailAllocator memory(scene.allocator);
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        memory.FailOnAttempt(attempt);
        ResolvedTagRequirements resolved(scene.dictionary, memory);
        const auto read = resolved.Read(scene.stored);
        finished = read.IsOk();
        CHECK(finished ? attempt > 1 : read.Error() == ErrorCode::OutOfMemory);
        memory.DisableFailure();
    }
}

} // namespace tag_requirements_tests_file
