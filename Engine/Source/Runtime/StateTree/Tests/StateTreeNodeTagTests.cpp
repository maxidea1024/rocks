#include "StateTreeCompileMessages.h"
#include "StateTreeNodeTestSupport.h"
#include "StateTreeTagTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Conditions/StateTreeTagMatchCondition.generated.h>
#include <StateTree/Conditions/StateTreeTagMatchCondition.h>
#include <StateTree/Conditions/StateTreeTagQueryCondition.generated.h>
#include <StateTree/Conditions/StateTreeTagQueryCondition.h>
#include <StateTree/Conditions/StateTreeTagSetMatchCondition.generated.h>
#include <StateTree/Conditions/StateTreeTagSetMatchCondition.h>
#include <StateTree/Conditions/StateTreeTagSingleMatchCondition.generated.h>
#include <StateTree/Conditions/StateTreeTagSingleMatchCondition.h>
#include <Tags/TagQueryBuilder.h>

// 태그 condition의 시험이다(Docs/Design/StateTree 11.10절, SR5b).
namespace rocks::test {

namespace state_tree_node_tag_tests_file {

namespace {

using namespace state_tree_node_test;
using state_tree_tag_test::TestDictionary;
using tags::TagMatchType;
using tags::TagQueryExpressionType;

constexpr const char* NoDictionaryError =
    "State Tree ({Asset}) needs a tag dictionary to match tags ({Code})";
constexpr const char* MatchTypeError =
    "State Tree ({Asset}) node ({Node}) has an unknown tag match type";
constexpr const char* BrokenQueryError =
    "State Tree ({Asset}) node ({Node}) has a broken tag query";
// 사전에 없는 태그의 이름이다.
constexpr StringView Unknown = "?";
constexpr Guid UnknownId{0x5352356274000000ull, 1};
constexpr TagMatchType UnknownMatchType = static_cast<TagMatchType>(2);
constexpr uint64 PackageTreeId = 5;

// 이름의 태그다. 빈 이름은 빈 태그다.
tags::Tag TagOf(const TestDictionary& dictionary, StringView name) noexcept {
    tags::Tag tag;
    if (name == Unknown) {
        tag.id = UnknownId;
    } else if (!name.IsEmpty()) {
        tag.id = dictionary.Id(name);
    }

    return tag;
}

void Fill(const TestDictionary& dictionary, tags::TagSet& set,
          Span<const StringView> names) noexcept {
    for (const StringView name : names) {
        CHECK(set.tags.TryPushBack(TagOf(dictionary, name)));
    }
}

// configure가 채운 노드의 답이 expected이고, 뒤집으면 그 반대인지다.
template <class T, class Fn>
bool Answers(const TestDictionary& dictionary, bool expected, Fn&& configure) noexcept {
    for (const bool invert : {false, true}) {
        ConditionTree<T> tree([&](T& node) noexcept {
            configure(node);
            node.invert = invert;
        });
        tree.tags = &dictionary.dictionary;
        if (!tree.Feed() || tree.Ask() != AnswerOf(expected != invert)) {
            return false;
        }
    }

    return true;
}

bool SingleIs(const TestDictionary& dictionary, StringView left, StringView right, bool exact,
              bool expected) noexcept {
    return Answers<StateTreeTagSingleMatchCondition>(
        dictionary, expected, [&](StateTreeTagSingleMatchCondition& node) noexcept {
            node.instance.left = TagOf(dictionary, left);
            node.instance.right = TagOf(dictionary, right);
            node.exactMatch = exact;
        });
}

bool MatchIs(const TestDictionary& dictionary, Span<const StringView> held, StringView tag,
             bool exact, bool expected) noexcept {
    return Answers<StateTreeTagMatchCondition>(dictionary, expected,
                                               [&](StateTreeTagMatchCondition& node) noexcept {
                                                   Fill(dictionary, node.instance.tags, held);
                                                   node.instance.tag = TagOf(dictionary, tag);
                                                   node.exactMatch = exact;
                                               });
}

bool SetIs(const TestDictionary& dictionary, Span<const StringView> held,
           Span<const StringView> other, TagMatchType type, bool exact, bool expected) noexcept {
    return Answers<StateTreeTagSetMatchCondition>(
        dictionary, expected, [&](StateTreeTagSetMatchCondition& node) noexcept {
            Fill(dictionary, node.instance.tags, held);
            Fill(dictionary, node.instance.otherTags, other);
            node.matchType = type;
            node.exactMatch = exact;
        });
}

// Game이고 Other는 아니라는 질의다.
bool MakeQuery(const TestDictionary& dictionary, tags::TagQuery& query) noexcept {
    return tags::TagQueryBuilder(query)
        .Begin(TagQueryExpressionType::AllExprMatch)
        .Begin(TagQueryExpressionType::AllTagsMatch)
        .Add(TagOf(dictionary, "Game"))
        .End()
        .Begin(TagQueryExpressionType::NoTagsMatch)
        .Add(TagOf(dictionary, "Other"))
        .End()
        .End()
        .Finish()
        .IsOk();
}

bool QueryIs(const TestDictionary& dictionary, Span<const StringView> held, bool empty,
             bool expected) noexcept {
    return Answers<StateTreeTagQueryCondition>(
        dictionary, expected, [&](StateTreeTagQueryCondition& node) noexcept {
            Fill(dictionary, node.instance.tags, held);
            CHECK(empty || MakeQuery(dictionary, node.query));
        });
}

// 사전 없는 문맥은 시작하지 못한다.
template <class T>
void CheckNeedsDictionary() noexcept {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ConditionTree<T> tree([](T&) noexcept {});
    REQUIRE(tree.Feed());
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->NeedsTagDictionary() && !templ->NeedsObjectAccess());
    CHECK(tree.Ask() == Answer::Error);
    CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == 1);
}

} // namespace

// 하위 태그도 맞는다. exactMatch는 그 태그만이다. 빈 태그와 모르는 태그는 맞지 않는다.
TEST(StateTreeNodeCondition_TagSingleMatch) {
    const TestDictionary dictionary;
    REQUIRE(dictionary.built);
    CHECK(SingleIs(dictionary, "Game.Mode", "Game", false, true));
    CHECK(SingleIs(dictionary, "Game.Mode", "Game", true, false));
    CHECK(SingleIs(dictionary, "Game", "Game.Mode", false, false));
    CHECK(SingleIs(dictionary, "Game.Mode", "Other", false, false));
    for (const bool exact : {false, true}) {
        CHECK(SingleIs(dictionary, "Game", "Game", exact, true));
        CHECK(SingleIs(dictionary, "", "Game", exact, false));
        CHECK(SingleIs(dictionary, "Game", "", exact, false));
        CHECK(SingleIs(dictionary, "", "", exact, false));
        CHECK(SingleIs(dictionary, Unknown, Unknown, exact, false));
    }
}

TEST(StateTreeNodeCondition_TagMatch) {
    const TestDictionary dictionary;
    REQUIRE(dictionary.built);
    constexpr StringView Held[] = {"Other", "Game.Mode"};
    CHECK(MatchIs(dictionary, Held, "Game", false, true));
    CHECK(MatchIs(dictionary, Held, "Game", true, false));
    CHECK(MatchIs(dictionary, Held, "Game.Mode.Fight", false, false));
    constexpr StringView Strange[] = {Unknown};
    for (const bool exact : {false, true}) {
        CHECK(MatchIs(dictionary, Held, "Other", exact, true));
        CHECK(MatchIs(dictionary, Held, "", exact, false));
        CHECK(MatchIs(dictionary, {}, "Game", exact, false));
        CHECK(MatchIs(dictionary, Strange, Unknown, exact, false));
    }
}

TEST(StateTreeNodeCondition_TagSetMatch) {
    const TestDictionary dictionary;
    REQUIRE(dictionary.built);
    constexpr StringView Held[] = {"Game.Mode"};
    constexpr StringView Mixed[] = {"Game", "Other"};
    constexpr StringView Parents[] = {"Game", "Game.Mode"};
    constexpr StringView Strange[] = {"Game.Mode", Unknown};
    CHECK(SetIs(dictionary, Held, Mixed, TagMatchType::Any, false, true));
    CHECK(SetIs(dictionary, Held, Mixed, TagMatchType::Any, true, false));
    CHECK(SetIs(dictionary, Held, Mixed, TagMatchType::All, false, false));
    CHECK(SetIs(dictionary, Held, Parents, TagMatchType::All, false, true));
    CHECK(SetIs(dictionary, Held, Parents, TagMatchType::All, true, false));
    CHECK(SetIs(dictionary, Held, Parents, TagMatchType::Any, true, true));
    for (const bool exact : {false, true}) {
        CHECK(SetIs(dictionary, Held, {}, TagMatchType::Any, exact, false));
        CHECK(SetIs(dictionary, Held, {}, TagMatchType::All, exact, true));
        CHECK(SetIs(dictionary, {}, Held, TagMatchType::Any, exact, false));
        CHECK(SetIs(dictionary, {}, Held, TagMatchType::All, exact, false));
        // 모르는 태그는 아무도 갖지 않았다.
        CHECK(SetIs(dictionary, Strange, Strange, TagMatchType::Any, exact, true));
        CHECK(SetIs(dictionary, Strange, Strange, TagMatchType::All, exact, false));
    }
}

TEST(StateTreeNodeCondition_TagQuery) {
    const TestDictionary dictionary;
    REQUIRE(dictionary.built);
    constexpr StringView Playing[] = {"Game.Mode.Fight"};
    constexpr StringView Both[] = {"Game", "Other"};
    CHECK(QueryIs(dictionary, Playing, false, true));
    CHECK(QueryIs(dictionary, Both, false, false));
    CHECK(QueryIs(dictionary, {}, false, false));
    // 빈 질의에는 아무것도 맞지 않는다.
    CHECK(QueryIs(dictionary, Playing, true, false));
}

TEST(StateTreeNodeCondition_TagNeedsDictionary) {
    CheckNeedsDictionary<StateTreeTagSingleMatchCondition>();
    CheckNeedsDictionary<StateTreeTagMatchCondition>();
    CheckNeedsDictionary<StateTreeTagSetMatchCondition>();
    CheckNeedsDictionary<StateTreeTagQueryCondition>();
}

TEST(StateTreeNodeCondition_TagErrors) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ConditionTree<StateTreeTagSetMatchCondition> match(
        [](StateTreeTagSetMatchCondition& node) noexcept { node.matchType = UnknownMatchType; });
    REQUIRE(match.ready);
    CHECK(match.Build().Get() == nullptr);
    CHECK(logs.Count(LogLevel::Error, MatchTypeError) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::CantCreateTemplate) == 1);
    ConditionTree<StateTreeTagQueryCondition> query([](StateTreeTagQueryCondition& node) noexcept {
        tags::TagQueryExpression expression;
        expression.type = TagQueryExpressionType::AllTagsMatch;
        // 태그 목록은 비었다.
        expression.count = 1;
        CHECK(node.query.expressions.TryPushBack(expression));
    });
    REQUIRE(query.ready);
    CHECK(query.Build().Get() == nullptr);
    CHECK(logs.Count(LogLevel::Error, BrokenQueryError) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::CantCreateTemplate) == 2);
}

TEST(StateTreeNodeCondition_TagPackageRoundTrip) {
    const TestDictionary dictionary;
    state_tree_test::TreeScene scene;
    REQUIRE(dictionary.built && scene.registered);
    const ObjectHandle tree = scene.Tree(PackageTreeId);
    const ObjectHandle state = scene.State(tree, "Root");
    const ObjectHandle query = scene.Node<StateTreeTagQueryCondition>(tree, "Q");
    const ObjectHandle match = scene.Node<StateTreeTagSetMatchCondition>(tree, "M");
    REQUIRE(scene.AddRoot(tree, state) && scene.AddEnterCondition(state, query) &&
            scene.AddEnterCondition(state, match));
    REQUIRE(MakeQuery(dictionary, scene.Get<StateTreeTagQueryCondition>(query)->query));
    StateTreeTagSetMatchCondition* const source = scene.Get<StateTreeTagSetMatchCondition>(match);
    source->matchType = TagMatchType::All;
    source->exactMatch = true;
    constexpr StringView Others[] = {"Game", "Other"};
    Fill(dictionary, source->instance.otherTags, Others);
    RootRef<Object> root;
    const StateTreeState* const loaded = ReloadRootState(scene, root);
    REQUIRE(loaded != nullptr && loaded->enterConditions.Size() == 2);
    ObjectRegistry& target = *scene.env.target;
    const auto* const loadedQuery =
        asset_test::Pointer<StateTreeTagQueryCondition>(target, loaded->enterConditions[0]);
    REQUIRE(loadedQuery != nullptr && tags::IsWellFormed(loadedQuery->query));
    REQUIRE(loadedQuery->query.expressions.Size() == 3 && loadedQuery->query.tags.Size() == 2);
    CHECK(loadedQuery->query.expressions[2].type == TagQueryExpressionType::NoTagsMatch);
    CHECK(loadedQuery->query.tags[1] == TagOf(dictionary, "Other"));
    const auto* const loadedMatch =
        asset_test::Pointer<StateTreeTagSetMatchCondition>(target, loaded->enterConditions[1]);
    REQUIRE(loadedMatch != nullptr && loadedMatch->instance.otherTags.tags.Size() == 2);
    CHECK(loadedMatch->matchType == TagMatchType::All && loadedMatch->exactMatch);
    CHECK(loadedMatch->instance.otherTags.tags[0] == TagOf(dictionary, "Game"));
}

} // namespace state_tree_node_tag_tests_file

} // namespace rocks::test
