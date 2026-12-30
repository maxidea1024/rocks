#include "TagsTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Tags/TagQuery.generated.h>
#include <Tags/TagQueryBuilder.h>
#include <Tags/TagValues.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace tag_query_tests_file {

using namespace rocks::tags;
using namespace rocks::tags::tagstest;

// 태그 질의 시험이다(Docs/Design/TagDictionary.ko.md 8절): 식마다의 답, 빈 목록, 겹친 식, 사전에
// 없는 태그, 깨진 질의, 잘못 쓴 builder, 할당 실패. 저장 값과 실행 값으로 견준 답은 늘 같다.

namespace {

using Type = TagQueryExpressionType;

constexpr StringView QuerySource =
    R"({ tags: [ { name: "Status.Stunned" }, { name: "Status.Slowed" }, { name: "Team.Red" }, { name: "Team.Blue" } ] })";
// 사전에 없는 태그다.
constexpr Tag UnknownTag{Guid{7, 7}};

// 집합 {Status.Stunned, Team.Red}와 그 저장 값이다.
struct QueryScene {
    QueryScene() noexcept {
        StringBuilder<256> report(allocator);
        ready = static_cast<bool>(TryBuildFromText(allocator, QuerySource, dictionary, report));
        stunned = Of("Status.Stunned");
        slowed = Of("Status.Slowed");
        status = Of("Status");
        red = Of("Team.Red");
        blue = Of("Team.Blue");
        ready = ready && stored.tags.TryPushBack(stunned) && stored.tags.TryPushBack(red) &&
                TryToTagIdSet(dictionary, stored, live);
    }

    Tag Of(StringView name) const noexcept {
        return FromTagId(dictionary, dictionary.Find(name));
    }

    // 실행 값과 저장 값으로 견준 답이 같아야 한다.
    bool Ask(const TagQuery& query) const noexcept {
        const bool answer = MatchesQuery(query, live);
        CHECK(MatchesQuery(dictionary, query, stored) == answer);
        return answer;
    }

    bool Ask(Type type, Span<const Tag> tags) noexcept {
        TagQuery query(allocator);
        const bool made = TryMakeTagQuery(type, tags, query).IsOk();
        CHECK(made && IsWellFormed(query));
        return made && Ask(query);
    }

    SystemAllocator allocator;
    TagDictionary dictionary{allocator};
    TagSet stored{allocator};
    TagIdSet live{dictionary, allocator};
    Tag stunned;
    Tag slowed;
    Tag status;
    Tag red;
    Tag blue;
    bool ready = false;
};

struct TypeRow {
    Type type;
    // 태그가 없을 때의 답이다.
    bool empty;
    // 가진 것 하나, 가진 것과 없는 것, 없는 것 하나의 답이다.
    bool held;
    bool mixed;
    bool missing;
    // 하위 태그만 가진 부모 태그의 답이다.
    bool parent;
};

constexpr TypeRow TypeRows[] = {{Type::AnyTagsMatch, false, true, true, false, true},
                                {Type::AllTagsMatch, true, true, false, false, true},
                                {Type::NoTagsMatch, true, false, false, true, false},
                                {Type::AnyTagsExactMatch, false, true, true, false, false},
                                {Type::AllTagsExactMatch, true, true, false, false, false}};

} // namespace

TEST(TagQuery_TagExpressions) {
    QueryScene scene;
    REQUIRE(scene.ready);
    for (const TypeRow& row : TypeRows) {
        const Tag mixed[] = {scene.blue, scene.red};
        CHECK(scene.Ask(row.type, {}) == row.empty);
        CHECK(scene.Ask(row.type, Span<const Tag>(&scene.red, 1)) == row.held);
        CHECK(scene.Ask(row.type, mixed) == row.mixed);
        CHECK(scene.Ask(row.type, Span<const Tag>(&scene.blue, 1)) == row.missing);
        CHECK(scene.Ask(row.type, Span<const Tag>(&scene.status, 1)) == row.parent);
        // 사전에 없는 태그는 아무도 갖지 않은 것이다.
        CHECK(scene.Ask(row.type, Span<const Tag>(&UnknownTag, 1)) == row.missing);
    }
}

// 안쪽 식 둘의 답(참·거짓)을 모두 짝지어 본다.
TEST(TagQuery_ExpressionLists) {
    QueryScene scene;
    REQUIRE(scene.ready);
    for (const bool left : {false, true}) {
        for (const bool right : {false, true}) {
            for (const Type type : {Type::AnyExprMatch, Type::AllExprMatch, Type::NoExprMatch}) {
                TagQuery query(scene.allocator);
                REQUIRE(TagQueryBuilder(query)
                            .Begin(type)
                            .Begin(Type::AnyTagsMatch)
                            .Add(left ? scene.red : scene.blue)
                            .End()
                            .Begin(Type::AnyTagsMatch)
                            .Add(right ? scene.stunned : scene.slowed)
                            .End()
                            .End()
                            .Finish());
                const bool expected = type == Type::AnyExprMatch   ? left || right
                                      : type == Type::AllExprMatch ? left && right
                                                                   : !left && !right;
                CHECK(scene.Ask(query) == expected);
            }
        }
    }

    for (const Type type : {Type::AnyExprMatch, Type::AllExprMatch, Type::NoExprMatch}) {
        TagQuery query(scene.allocator);
        REQUIRE(TagQueryBuilder(query).Begin(type).End().Finish());
        CHECK(scene.Ask(query) == (type != Type::AnyExprMatch));
    }
}

// 답이 일찍 정해져도 뒤 식의 태그 자리가 어긋나지 않는다.
TEST(TagQuery_NestedSkipsDecidedParts) {
    QueryScene scene;
    REQUIRE(scene.ready);
    TagQuery query(scene.allocator);
    const Tag pair[] = {scene.red, scene.blue};
    REQUIRE(TagQueryBuilder(query)
                .Begin(Type::AllExprMatch)
                .Begin(Type::AnyExprMatch)
                .Begin(Type::AnyTagsMatch)
                .Add(pair)
                .End()
                .Begin(Type::NoExprMatch)
                .Begin(Type::AllTagsMatch)
                .Add(pair)
                .End()
                .End()
                .End()
                .Begin(Type::AllTagsExactMatch)
                .Add(scene.stunned)
                .End()
                .End()
                .Finish());
    CHECK(query.expressions.Size() == 6);
    CHECK(query.tags.Size() == 5);
    CHECK(IsWellFormed(query));
    CHECK(scene.Ask(query));

    // 마지막 태그만 바꾸면 답이 뒤집힌다.
    query.tags[4] = scene.slowed;
    CHECK(!scene.Ask(query));
}

TEST(TagQuery_EmptyMatchesNothing) {
    QueryScene scene;
    REQUIRE(scene.ready);
    TagQuery query(scene.allocator);
    CHECK(query.IsEmpty() && IsWellFormed(query) && !scene.Ask(query));
    REQUIRE(TagQueryBuilder(query).Finish());
    CHECK(query.IsEmpty());
}

TEST(TagQuery_MalformedMatchesNothing) {
    QueryScene scene;
    REQUIRE(scene.ready);
    struct Row {
        TagQueryExpression expressions[2];
        usize expressionCount;
        usize tagCount;
    };

    constexpr uint32 Huge = 0xFFFFFFFFu;
    // 답만 보면 모두 참이 될 식(NoTagsMatch·NoExprMatch)이라 거짓이 모양 때문임을 안다.
    const Row rows[] = {{{{Type::None, 0}, {}}, 1, 0},
                        {{{static_cast<Type>(200), 0}, {}}, 1, 0},
                        // 태그가 모자라거나 남는다.
                        {{{Type::NoTagsMatch, 2}, {}}, 1, 1},
                        {{{Type::NoTagsMatch, 0}, {}}, 1, 1},
                        {{{Type::NoTagsMatch, Huge}, {}}, 1, 1},
                        // 식이 모자라거나 남는다.
                        {{{Type::NoExprMatch, 1}, {}}, 1, 0},
                        {{{Type::NoExprMatch, Huge}, {}}, 1, 0},
                        {{{Type::NoTagsMatch, 0}, {Type::NoTagsMatch, 0}}, 2, 0},
                        {{{Type::NoExprMatch, 1}, {Type::None, 0}}, 2, 0},
                        // 식 없이 태그만 있다.
                        {{{}, {}}, 0, 1}};
    for (const Row& row : rows) {
        TagQuery query(scene.allocator);
        for (usize index = 0; index < row.expressionCount; ++index) {
            REQUIRE(query.expressions.TryPushBack(row.expressions[index]));
        }

        for (usize index = 0; index < row.tagCount; ++index) {
            REQUIRE(query.tags.TryPushBack(scene.blue));
        }

        CHECK(!IsWellFormed(query));
        CHECK(!scene.Ask(query));
    }
}

TEST(TagQuery_DepthLimit) {
    QueryScene scene;
    REQUIRE(scene.ready);
    for (const usize depth : {MaxTagQueryDepth, MaxTagQueryDepth + 1}) {
        const bool fits = depth <= MaxTagQueryDepth;
        TagQuery query(scene.allocator);
        TagQueryBuilder builder(query);
        for (usize index = 0; index < depth; ++index) {
            builder.Begin(Type::AllExprMatch);
        }

        for (usize index = 0; index < depth; ++index) {
            builder.End();
        }

        CHECK(static_cast<bool>(builder.Finish()) == fits);

        // builder를 거치지 않은 데이터도 같은 상한이다.
        query.expressions.Clear();
        for (usize index = 0; index < depth; ++index) {
            const uint32 inner = index + 1 < depth ? 1 : 0;
            REQUIRE(query.expressions.TryPushBack(TagQueryExpression{Type::AllExprMatch, inner}));
        }

        CHECK(IsWellFormed(query) == fits);
        CHECK(scene.Ask(query) == fits);
    }
}

TEST(TagQuery_BuilderMisuse) {
    QueryScene scene;
    REQUIRE(scene.ready);
    TagQuery query(scene.allocator);
    const auto refused = [&](auto&& build) noexcept {
        TagQueryBuilder builder(query);
        build(builder);
        const auto finished = builder.Finish();
        return !finished && finished.Error() == ErrorCode::InvalidArgument && query.IsEmpty();
    };

    CHECK(refused([](TagQueryBuilder& b) noexcept { b.Begin(Type::None).End(); }));
    // 둘째 뿌리.
    CHECK(refused([](TagQueryBuilder& b) noexcept {
        b.Begin(Type::NoTagsMatch).End().Begin(Type::NoTagsMatch).End();
    }));
    CHECK(refused([](TagQueryBuilder& b) noexcept {
        b.Begin(Type::NoTagsMatch).Begin(Type::NoTagsMatch).End().End();
    }));
    CHECK(refused(
        [&](TagQueryBuilder& b) noexcept { b.Begin(Type::AnyExprMatch).Add(scene.red).End(); }));
    CHECK(refused([&](TagQueryBuilder& b) noexcept { b.Add(scene.red); }));
    CHECK(
        refused([](TagQueryBuilder& b) noexcept { b.Begin(Type::AnyTagsMatch).Add(Tag{}).End(); }));
    CHECK(refused([](TagQueryBuilder& b) noexcept { b.Begin(Type::AnyTagsMatch); }));
    CHECK(refused([](TagQueryBuilder& b) noexcept { b.Begin(Type::AnyTagsMatch).End().End(); }));
    CHECK(!TryMakeTagQuery(Type::AnyExprMatch, Span<const Tag>(&scene.red, 1), query));

    // 새 builder는 앞 내용을 비운다.
    REQUIRE(TryMakeTagQuery(Type::AnyTagsMatch, Span<const Tag>(&scene.red, 1), query));
    REQUIRE(TryMakeTagQuery(Type::NoTagsMatch, Span<const Tag>(&scene.blue, 1), query));
    CHECK(query.expressions.Size() == 1 && query.tags.Size() == 1);
}

TEST(TagQuery_BuilderAllocationFailure) {
    QueryScene scene;
    REQUIRE(scene.ready);
    test::NFailAllocator failing(scene.allocator);
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(attempt < 16);
        TagQuery query(failing);
        failing.FailOnAttempt(attempt);
        const auto made =
            TryMakeTagQuery(Type::AnyTagsMatch, Span<const Tag>(&scene.red, 1), query);
        if (made) {
            CHECK(attempt > 1);
            break;
        }

        CHECK(made.Error() == ErrorCode::OutOfMemory);
        CHECK(query.IsEmpty());
    }
}

// 저장 값 판정 도우미다. 사전에 없는 태그는 서로 같아도 가진 것이 아니다.
TEST(TagQuery_StoredSetHelpers) {
    QueryScene scene;
    REQUIRE(scene.ready);
    const TagId status = scene.dictionary.Find("Status");
    CHECK(HasTag(scene.dictionary, scene.stored, status));
    CHECK(!HasTagExact(scene.dictionary, scene.stored, status));
    CHECK(HasTagExact(scene.dictionary, scene.stored, scene.dictionary.Find("Team.Red")));
    CHECK(!HasTagExact(scene.dictionary, scene.stored, TagId{}));

    TagSet other(scene.allocator);
    for (const bool exact : {false, true}) {
        other.tags.Clear();
        CHECK(!HasAnyTag(scene.dictionary, scene.stored, other, exact));
        CHECK(HasAllTags(scene.dictionary, scene.stored, other, exact));
        REQUIRE(other.tags.TryPushBack(scene.status));
        CHECK(HasAnyTag(scene.dictionary, scene.stored, other, exact) == !exact);
        CHECK(HasAllTags(scene.dictionary, scene.stored, other, exact) == !exact);
        REQUIRE(other.tags.TryPushBack(scene.red));
        CHECK(HasAnyTag(scene.dictionary, scene.stored, other, exact));
        CHECK(HasAllTags(scene.dictionary, scene.stored, other, exact) == !exact);
        REQUIRE(other.tags.TryPushBack(UnknownTag));
        CHECK(HasAnyTag(scene.dictionary, scene.stored, other, exact));
        CHECK(!HasAllTags(scene.dictionary, scene.stored, other, exact));
    }

    TagSet unknown(scene.allocator);
    REQUIRE(unknown.tags.TryPushBack(UnknownTag));
    CHECK(!HasAnyTag(scene.dictionary, unknown, unknown, true));
}

TEST(TagQuery_ReflectionSchemaShape) {
    const TypeSchema& query = TypeOf<TagQuery>();
    REQUIRE(query.fields.Size() == 2);
    CHECK(query.fields[0].value.kind == ValueKind::Array);
    CHECK(query.fields[1].value.kind == ValueKind::Array);
}

} // namespace tag_query_tests_file
