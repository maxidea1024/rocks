#include "InteractionNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayInteractions/Conditions/IsSlotHandleValidCondition.generated.h>
#include <GameplayInteractions/Conditions/IsSlotHandleValidCondition.h>
#include <GameplayInteractions/Conditions/SlotTagQueryCondition.generated.h>
#include <GameplayInteractions/Conditions/SlotTagQueryCondition.h>
#include <GameplayInteractions/Conditions/SlotTagsMatchCondition.generated.h>
#include <GameplayInteractions/Conditions/SlotTagsMatchCondition.h>
#include <GameplayInteractions/InteractionSlotTagSource.h>
#include <Tags/TagMatchType.h>
#include <Tags/TagQueryBuilder.h>

// 자리를 보는 condition 노드의 시험이다(Docs/Design/SmartObject 6.5절).
namespace rocks::test {

namespace interaction_condition_tests_file {

namespace {

using namespace interaction_test;
using Source = InteractionSlotTagSource;
using Status = StateTreeRunStatus;

constexpr const char* BrokenQueryError =
    "State Tree ({Asset}) node ({Node}) has a broken tag query";

// condition이 보는 자리다.
enum class Look : uint8 {
    OwnSlot,
    StaleSlot,
    NoSlot
};

// Root[T]의 자식 A[AT]가 condition N을 달고, 뒤에 B[BT]가 있는 tree다. 자리의 실행 태그는
// State.Sitting.Cross, 활동 태그는 Activity.Sit.Bench다.
template <class Node>
struct ConditionScene : InteractionScene {
    using Data = RemoveCvT<decltype(Node::instance)>;

    explicit ConditionScene(Look look) noexcept
        : made(tree.scene.Node<Node>(tree.tree, "N")), node(*tree.Get<Node>(made)) {
        const ObjectHandle a = tree.Child(tree.root, "A");
        const ObjectHandle b = tree.Child(tree.root, "B");
        SmartObjectSlotDefinition& slot = definition.AddSlot();
        ready = ready && tree.scene.AddEnterCondition(a, made) && !tree.Task(a, "AT").IsNull() &&
                !tree.Task(b, "BT").IsNull() &&
                slot.runtimeTags.tags.TryPushBack(Tag("State.Sitting.Cross")).IsOk() &&
                slot.activityTags.tags.TryPushBack(Tag("Activity.Sit.Bench")).IsOk() && Point(look);
    }

    bool Point(Look look) noexcept {
        return look == Look::OwnSlot
                   ? tree.BindOwnSlot<Data>(node.id, "slot")
                   : FeedInput<Data>(tree, node.id, "slot",
                                     look == Look::StaleSlot ? StaleSlot : SmartObjectSlotHandle{});
    }

    // condition의 답이 expected인지 본다.
    void Check(bool expected) noexcept {
        REQUIRE(ready && Open());
        InteractionUser user(*this);
        REQUIRE(user.Sit(Slot()) && user.Start() == Status::Running);
        CHECK(tree.log.Count("AT", TestCall::EnterState) == (expected ? 1u : 0u));
        CHECK(tree.log.Count("BT", TestCall::EnterState) == (expected ? 0u : 1u));
        CHECK(user.Stop());
    }

    ObjectHandle made;
    Node& node;
};

} // namespace

TEST(InteractionIsSlotHandleValid_ChecksTheSlot) {
    for (const Look look : {Look::OwnSlot, Look::StaleSlot, Look::NoSlot}) {
        for (const bool invert : {false, true}) {
            ConditionScene<IsSlotHandleValidCondition> scene(look);
            scene.node.invert = invert;
            scene.Check((look == Look::OwnSlot) != invert);
        }
    }
}

TEST(InteractionSlotTagsMatch_ComparesTheTags) {
    constexpr auto Any = tags::TagMatchType::Any;
    constexpr auto All = tags::TagMatchType::All;
    struct Case {
        Source source;
        tags::TagMatchType match;
        bool exact;
        bool invert;
        // 견줄 태그다. 없으면 nullptr이다.
        const char* wanted[2];
        bool expected;
    };

    const Case cases[] = {
        {Source::RuntimeTags, Any, false, false, {"State.Sitting", nullptr}, true},
        {Source::RuntimeTags, Any, true, false, {"State.Sitting", nullptr}, false},
        {Source::RuntimeTags, Any, true, false, {"State.Sitting.Cross", nullptr}, true},
        {Source::RuntimeTags, Any, false, false, {"State.Waiting", "State.Sitting"}, true},
        {Source::RuntimeTags, All, false, false, {"State.Waiting", "State.Sitting"}, false},
        {Source::RuntimeTags, All, false, false, {"State.Sitting", "State.Sitting.Cross"}, true},
        {Source::RuntimeTags, Any, false, false, {nullptr, nullptr}, false},
        {Source::RuntimeTags, All, false, false, {nullptr, nullptr}, true},
        {Source::RuntimeTags, Any, false, true, {"State.Sitting", nullptr}, false},
        {Source::RuntimeTags, Any, false, true, {"State.Waiting", nullptr}, true},
        {Source::RuntimeTags, Any, false, false, {"Activity.Sit", nullptr}, false},
        {Source::ActivityTags, Any, false, false, {"Activity.Sit", nullptr}, true},
        {Source::ActivityTags, Any, true, false, {"Activity.Sit", nullptr}, false},
        {Source::ActivityTags, Any, false, false, {"State.Sitting", nullptr}, false},
    };
    for (const Case& each : cases) {
        ConditionScene<SlotTagsMatchCondition> scene(Look::OwnSlot);
        scene.node.source = each.source;
        scene.node.matchType = each.match;
        scene.node.exactMatch = each.exact;
        scene.node.invert = each.invert;
        for (const char* const name : each.wanted) {
            if (name != nullptr) {
                REQUIRE(scene.node.instance.tagsToMatch.tags.TryPushBack(scene.Tag(name)));
            }
        }

        scene.Check(each.expected);
    }
}

// 없어진 자리는 뒤집어도 거짓이다.
TEST(InteractionSlotTagsMatch_GoneSlotNeverMatches) {
    for (const Look look : {Look::StaleSlot, Look::NoSlot}) {
        for (const Source source : {Source::RuntimeTags, Source::ActivityTags}) {
            ConditionScene<SlotTagsMatchCondition> scene(look);
            scene.node.source = source;
            scene.node.invert = true;
            scene.Check(false);
        }
    }
}

TEST(InteractionSlotTagQuery_AsksTheTags) {
    struct Case {
        Look look;
        Source source;
        bool invert;
        const char* tag;
        bool expected;
    };

    const Case cases[] = {
        {Look::OwnSlot, Source::RuntimeTags, false, "State.Sitting", true},
        {Look::OwnSlot, Source::RuntimeTags, false, "State.Waiting", false},
        {Look::OwnSlot, Source::RuntimeTags, true, "State.Waiting", true},
        {Look::OwnSlot, Source::RuntimeTags, false, "Activity.Sit", false},
        {Look::OwnSlot, Source::ActivityTags, false, "Activity.Sit", true},
        {Look::OwnSlot, Source::ActivityTags, true, "Activity.Sit", false},
        {Look::StaleSlot, Source::RuntimeTags, true, "State.Waiting", false},
        // 빈 질의에 맞는 것은 없다.
        {Look::OwnSlot, Source::RuntimeTags, false, nullptr, false},
        {Look::OwnSlot, Source::RuntimeTags, true, nullptr, true},
    };
    for (const Case& each : cases) {
        ConditionScene<SlotTagQueryCondition> scene(each.look);
        scene.node.source = each.source;
        scene.node.invert = each.invert;
        if (each.tag != nullptr) {
            const tags::Tag tag = scene.Tag(each.tag);
            REQUIRE(tags::TryMakeTagQuery(tags::TagQueryExpressionType::AllTagsMatch,
                                          Span<const tags::Tag>(&tag, 1), scene.node.query));
        }

        scene.Check(each.expected);
    }
}

TEST(InteractionSlotTagQuery_BrokenQueryDoesNotCompile) {
    ConditionScene<SlotTagQueryCondition> scene(Look::OwnSlot);
    REQUIRE(scene.ready);

    // 식이 없는데 태그가 있다.
    REQUIRE(scene.node.query.tags.TryPushBack(scene.Tag("State.Waiting")));
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(scene.tree.Build().Get() == nullptr);
    CHECK(logs.Count(LogLevel::Error, BrokenQueryError) == 1);
}

} // namespace interaction_condition_tests_file

} // namespace rocks::test
