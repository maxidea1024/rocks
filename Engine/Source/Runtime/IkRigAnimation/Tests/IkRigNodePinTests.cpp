#include "IkRigNodeTestScene.h"

#include "../Private/IkRigNodeSettings.h"

#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/String.h>
#include <IkRig/IkBindIssue.h>
#include <TestSupport/NFailAllocator.h>

// IK Rig 노드의 속성이 내는 핀이다(Docs/Design/IkRig 5.2절).
namespace ik_rig_node_pin_tests {

using namespace ik_rig_node_test;

struct ExpectedPin {
    StringView key;
    AnimationPinType type;
};

struct PinScene : IkNodeScene {
    PinScene() noexcept : pins(Memory()) {
    }

    Result<void> Describe(Span<const GoalPins> goals, const IkNodeOptions& options = {}) noexcept {
        record = PropertyRecord(goals, options);
        return CollectAnimationNodePins(IkRigAnimationNodeType(), record.View(), Memory(), pins);
    }

    // 출력 핀 뒤가 모두 입력이고 expected와 같은지다.
    bool Has(std::initializer_list<ExpectedPin> expected) const noexcept {
        const Span<const AnimationNodePin> made = pins.View();
        if (made.Size() != expected.size() + 1 || made[0].input || made[0].key != "Pose") {
            return false;
        }

        usize index = 1;
        for (const ExpectedPin& pin : expected) {
            const AnimationNodePin& given = made[index++];
            if (!given.input || given.key != pin.key || given.type != pin.type) {
                return false;
            }
        }

        return true;
    }

    // 핀의 글은 record의 바이트를 가리킨다.
    Array<uint8> record{Memory()};
    AnimationNodePinList pins;
};

constexpr ExpectedPin SourcePin{"Source", AnimationPinType::Pose};
constexpr ExpectedPin WeightPin{"Weight", AnimationPinType::Float};

TEST(IkRigNodePins_FollowTheGoals) {
    PinScene scene;
    REQUIRE(scene.ready && scene.Describe({}));
    CHECK(scene.Has({SourcePin, WeightPin}));

    GoalPins hand{"hand"};
    hand.positionAlpha = true;
    hand.rotation = true;
    hand.rotationAlpha = true;
    const GoalPins both[] = {{"elbow"}, hand};
    REQUIRE(scene.Describe(both));
    CHECK(scene.Has({SourcePin,
                     WeightPin,
                     {"elbow.Position", AnimationPinType::Vec3},
                     {"hand.Position", AnimationPinType::Vec3},
                     {"hand.PositionAlpha", AnimationPinType::Float},
                     {"hand.Rotation", AnimationPinType::Vec3},
                     {"hand.RotationAlpha", AnimationPinType::Float}}));
    // 잇지 않은 비율은 1이고 자리는 0이다.
    CHECK(scene.pins.View()[4].defaultValue.AsFloat() == 0.0f);
    CHECK(scene.pins.View()[5].defaultValue.AsFloat() == 1.0f);
    CHECK(scene.pins.View()[7].defaultValue.AsFloat() == 1.0f);
}

// 값을 받지 않으면 비율을 켜 두었어도 핀이 없다.
TEST(IkRigNodePins_AlphaNeedsItsValue) {
    PinScene scene;
    REQUIRE(scene.ready);
    GoalPins hand{"hand"};
    hand.position = false;
    hand.positionAlpha = true;
    hand.rotationAlpha = true;
    REQUIRE(scene.Describe(Span<const GoalPins>(&hand, 1)));
    CHECK(scene.Has({SourcePin, WeightPin}));
}

TEST(IkRigNodePins_FollowTheOtherProperties) {
    PinScene scene;
    REQUIRE(scene.ready);
    const GoalPins hand{"hand"};
    const Span<const GoalPins> goals(&hand, 1);
    IkNodeOptions options;
    options.startsFromReferencePose = true;
    REQUIRE(scene.Describe(goals, options));
    CHECK(scene.Has({WeightPin, {"hand.Position", AnimationPinType::Vec3}}));

    options.startsFromReferencePose = false;
    options.weight = AnimationWeightSource::Curve;
    REQUIRE(scene.Describe(goals, options));
    CHECK(scene.Has({SourcePin, {"hand.Position", AnimationPinType::Vec3}}));

    options.weight = AnimationWeightSource::Bool;
    REQUIRE(scene.Describe(goals, options));
    CHECK(scene.pins.View().Size() == 4 && scene.pins.View()[2].type == AnimationPinType::Bool);
}

// 이름을 적는 동안에도 다른 핀이 남는다. 재생할 자료로는 읽지 않는다.
TEST(IkRigNodePins_UnfinishedNamesShowNoPins) {
    PinScene scene;
    REQUIRE(scene.ready);
    const GoalPins unnamed[] = {{"hand"}, {""}, {"elbow"}};
    const GoalPins repeated[] = {{"hand"}, {"HAND"}, {"elbow"}};
    for (const Span<const GoalPins> goals :
         {Span<const GoalPins>(unnamed), Span<const GoalPins>(repeated)}) {
        REQUIRE(scene.Describe(goals));
        CHECK(scene.Has({SourcePin,
                         WeightPin,
                         {"hand.Position", AnimationPinType::Vec3},
                         {"elbow.Position", AnimationPinType::Vec3}}));
    }

    for (const StringView second : {StringView(), StringView("HAND")}) {
        IkNodeScene play;
        REQUIRE(play.ready);
        play.PlaceIk({{"hand"}, {second}}, {play.t.Constant(1.0f), play.Vector("A", PinTarget),
                                            play.Vector("B", PinTarget)});
        const auto bound = play.Bind(play.Memory());
        // 읽지 못한 설정은 그래프 자료가 깨진 것이다.
        CHECK(!bound && bound.Error() == ErrorCode::CorruptData);
    }
}

TEST(IkRigNodePins_GoalLimit) {
    PinScene scene;
    REQUIRE(scene.ready);
    Array<String> names(scene.Memory());
    Array<GoalPins> goals(scene.Memory());
    REQUIRE(names.TryReserve(MaxIkGoalPins + 1));
    for (uint32 index = 0; index <= MaxIkGoalPins; ++index) {
        auto name = TryFormat(scene.Memory(), "G{}", index);
        REQUIRE(name && names.TryPushBack(Move(name.Value())));
        GoalPins goal{names.Last().View()};
        goal.positionAlpha = true;
        goal.rotation = true;
        goal.rotationAlpha = true;
        REQUIRE(goals.TryPushBack(goal));
    }

    REQUIRE(scene.Describe(goals.View().Left(MaxIkGoalPins)));
    CHECK(scene.pins.View().Size() == 3 + 4 * usize{MaxIkGoalPins});
    const auto over = scene.Describe(goals.View());
    CHECK(!over && over.Error() == ErrorCode::InvalidArgument);
}

TEST(IkRigNodePins_AllocationFailures) {
    PinScene scene;
    REQUIRE(scene.ready);
    const GoalPins goals[] = {{"hand"}, {"elbow"}};
    const Array<uint8> record = scene.PropertyRecord(goals);
    test::NFailAllocator failing(scene.Memory());
    const auto collect = [&]() noexcept {
        AnimationNodePinList pins(failing);
        return CollectAnimationNodePins(IkRigAnimationNodeType(), record.View(), failing, pins);
    };
    REQUIRE(collect());
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto failed = collect();
        CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    }
}

TEST(IkRigNodePins_BindIssuesHaveTheirOwnText) {
    constexpr uint32 IssueCount = static_cast<uint32>(IkBindIssue::GoalWithoutBone) + 1;
    for (uint32 first = 1; first < IssueCount; ++first) {
        const StringView text(DescribeIkBindIssue(static_cast<IkBindIssue>(first)));
        CHECK(!text.IsEmpty());
        for (uint32 second = 1; second < first; ++second) {
            CHECK(text != StringView(DescribeIkBindIssue(static_cast<IkBindIssue>(second))));
        }
    }
}

} // namespace ik_rig_node_pin_tests
