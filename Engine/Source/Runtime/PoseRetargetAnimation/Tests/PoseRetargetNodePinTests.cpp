#include "RetargetNodeTestScene.h"

#include "../Private/PoseRetargetNodeSettings.h"

#include <AnimationGraph/AnimationNodePinList.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>

// Pose Retarget 노드의 속성이 내는 핀이다(Docs/Design/PoseRetarget 5.3절).
namespace pose_retarget_node_pin_tests {

using namespace pose_retarget_node_test;

struct ExpectedPin {
    StringView key;
    AnimationPinType type;
};

struct PinScene : RetargetNodeScene {
    PinScene() noexcept : pins(Memory()) {
    }

    Result<void> Describe(Span<const ValuePin> values,
                          const RetargetNodeOptions& options = {}) noexcept {
        record = PropertyRecord(values, options);
        return CollectAnimationNodePins(PoseRetargetAnimationNodeType(), record.View(), Memory(),
                                        pins);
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

TEST(PoseRetargetNodePins_FollowTheProperties) {
    PinScene scene;
    REQUIRE((scene.ready && scene.Describe({})));
    CHECK(scene.Has({}));
    REQUIRE(scene.Describe({}, {.sourceMode = RetargetSourceMode::GivenMesh}));
    CHECK(scene.Has({}));
    REQUIRE(scene.Describe({}, {.sourceMode = RetargetSourceMode::InputPose, .groundedPin = true}));
    CHECK(scene.Has({{"Source", AnimationPinType::Pose}, {"Grounded", AnimationPinType::Bool}}));
    // 잇지 않은 Grounded는 땅에 있는 것이다.
    CHECK(scene.pins.View()[2].defaultValue.AsBool());
}

TEST(PoseRetargetNodePins_FollowTheGameValues) {
    PinScene scene;
    REQUIRE(scene.ready);
    const ValuePin values[] = {{"Speed"},
                               {"Crouched", RetargetGameValueKind::Bool},
                               {"Aim.Hand", RetargetGameValueKind::Vector},
                               {"Lean", RetargetGameValueKind::Rotation}};
    REQUIRE(scene.Describe(values, {.groundedPin = true}));
    CHECK(scene.Has({{"Grounded", AnimationPinType::Bool},
                     {"Value.Speed", AnimationPinType::Float},
                     {"Value.Crouched", AnimationPinType::Bool},
                     {"Value.Aim.Hand", AnimationPinType::Vec3},
                     {"Value.Lean", AnimationPinType::Vec3}}));
}

// 이름을 적는 동안에는 그 줄만 핀이 없다. 그런 그래프는 연결되지 않는다.
TEST(PoseRetargetNodePins_UnfinishedNamesShowNoPins) {
    const ValuePin values[] = {{"Speed"}, {""}, {"SPEED"}, {"Lean"}};
    PinScene scene;
    REQUIRE((scene.ready && scene.Describe(values)));
    CHECK(scene.Has(
        {{"Value.Speed", AnimationPinType::Float}, {"Value.Lean", AnimationPinType::Float}}));
    for (const StringView second : {StringView(""), StringView("SPEED")}) {
        RetargetNodeScene broken;
        REQUIRE(broken.ready);
        (void)broken.t.Pose(AnimationOutputNodeKey, {1});
        broken.PlaceNode({}, {{"Speed"}, {second}},
                         {broken.t.Constant(1.0f), broken.t.Constant(1.0f)});
        CHECK(!broken.Bind(broken.Memory()));
    }
}

TEST(PoseRetargetNodePins_ValueLimit) {
    PinScene scene;
    REQUIRE(scene.ready);
    Array<String> names(scene.Memory());
    Array<ValuePin> values(scene.Memory());
    REQUIRE((names.TryReserve(MaxRetargetValuePins + 1) &&
             values.TryReserve(MaxRetargetValuePins + 1)));
    for (uint32 index = 0; index <= MaxRetargetValuePins; ++index) {
        StringBuilder<16> text(scene.Memory());
        text.AppendFormat("Value_{}", index);
        String name(scene.Memory());
        REQUIRE((name.TryAssign(text.View()) && names.TryPushBack(Move(name))));
        REQUIRE(values.TryPushBack(ValuePin{names.Last().View()}));
    }

    REQUIRE(scene.Describe(values.View().Left(MaxRetargetValuePins),
                           {.sourceMode = RetargetSourceMode::InputPose, .groundedPin = true}));
    CHECK(scene.pins.View().Size() == MaxRetargetValuePins + 3);
    const auto over = scene.Describe(values.View());
    CHECK(!over && over.Error() == ErrorCode::InvalidArgument);
}

TEST(PoseRetargetNodePins_AllocationFailures) {
    PinScene scene;
    REQUIRE(scene.ready);
    const ValuePin values[] = {{"Speed"}, {"Lean", RetargetGameValueKind::Rotation}};
    const Array<uint8> record = scene.PropertyRecord(values);
    NFailAllocator failing(scene.Memory());
    const auto collect = [&]() noexcept {
        AnimationNodePinList pins(failing);
        return CollectAnimationNodePins(PoseRetargetAnimationNodeType(), record.View(), failing,
                                        pins);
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

} // namespace pose_retarget_node_pin_tests
