#include "../Private/ControlRigAnswer.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>

// 기억한 답을 줄지 고르는 규칙을 그래프 없이 본다(Docs/Design/ControlRig 11.8절).
using namespace rocks;

namespace control_rig_answer_tests {

using AttributeType = AnimationAttributeType;

constexpr uint16 AllBones[] = {0, 1, 2};
constexpr uint16 Kept[] = {0, 1};

// 본은 셋이고 본 0과 1만 기억한다. 입력에는 본 1의 Step(1)이, 결과에는 본 0의 Heat(5)가 더 있다.
struct AnswerScene {
    AnswerScene() noexcept
        : names(allocator), answer(allocator), given(allocator), curves(allocator) {
        CHECK(names.Initialize());
        step = N("Step");
        heat = N("Heat");
        smile = N("Smile");
        AnimationAttributeSet made(allocator);
        CHECK(answer.Create(3) && given.TrySet(1, step, 1) && curves.TrySet(smile, 0.5f));
        CHECK(answer.KeepInput(place, Kept, pose, curves, given));
        CHECK(made.TryAssign(given) && made.TrySet(0, heat, 5.0f));
        Transform3f moved[3] = {pose[0], pose[1], pose[2]};
        moved[1].translation.x = 9.0f;
        answer.KeepOutput(moved, curves, made);
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name();
    }

    // 기억한 답을 주었는지다. 주지 않으면 아무것도 바꾸지 않는다.
    bool Answers(Span<const uint16> bones = AllBones) noexcept {
        const uint32 before = given.Size();
        const float x = pose[1].translation.x;
        const auto answered = answer.Give(place, bones, pose, curves, given, true);
        if (!answered) {
            CHECK(false);
            return false;
        }

        CHECK(answered.Value() || (given.Size() == before && pose[1].translation.x == x));
        return answered.Value();
    }

    bool HasHeat() const noexcept {
        return given.Find({0, heat, AttributeType::Float}) != nullptr;
    }

    SystemAllocator allocator;
    NamePool names;
    ControlRigAnswer answer;
    AnimationAttributeSet given;
    CurveSet curves;
    Transform3d place;
    Transform3f pose[3];
    Name step;
    Name heat;
    Name smile;
};

TEST(ControlRigAnswer_GivesTheResultForTheSameInput) {
    AnswerScene same;
    CHECK(same.Answers() && same.HasHeat() && same.pose[1].translation.x == 9.0f);

    // 묻지 않은 본의 것은 주지 않는다.
    AnswerScene few;
    const uint16 one[] = {1};
    CHECK(few.Answers(one) && !few.HasHeat() && few.pose[1].translation.x == 9.0f);

    AnswerScene forgotten;
    forgotten.answer.Forget();
    CHECK(!forgotten.Answers());
}

// 자리가 같아도 속성이 다르면 다른 입력이다.
TEST(ControlRigAnswer_LooksAtTheAttributes) {
    AnswerScene changed;
    CHECK(changed.given.TrySet(1, changed.step, 2));
    CHECK(!changed.Answers());

    AnswerScene missing;
    missing.given.Clear();
    CHECK(!missing.Answers());

    AnswerScene added;
    CHECK(added.given.TrySet(0, added.step, 2));
    CHECK(!added.Answers());

    // 이름이 같아도 타입이 다르면 다른 속성이다.
    AnswerScene typed;
    CHECK(typed.given.TrySet(1, typed.step, 1.0f));
    CHECK(!typed.Answers());
}

// 기억하지 않은 본과 묻지 않은 본의 속성은 견주지 않는다.
TEST(ControlRigAnswer_SkipsTheAttributesOfOtherBones) {
    AnswerScene unknown;
    CHECK(unknown.given.TrySet(2, unknown.step, 7));
    CHECK(unknown.Answers() && unknown.HasHeat());
    const AnimationAttributeValue* const kept =
        unknown.given.Find({2, unknown.step, AttributeType::Int});
    CHECK(kept != nullptr && kept->Get<int32>() == 7);

    AnswerScene unasked;
    unasked.given.Clear();
    const uint16 root[] = {0};
    CHECK(unasked.Answers(root) && unasked.HasHeat() && unasked.given.Size() == 1);
}

TEST(ControlRigAnswer_LooksAtThePlaceAndTheCurves) {
    AnswerScene moved;
    moved.place.translation.x = 1.0;
    CHECK(!moved.Answers());

    AnswerScene posed;
    posed.pose[0].translation.y = 1.0f;
    CHECK(!posed.Answers());

    AnswerScene curved;
    CHECK(curved.curves.TrySet(curved.smile, 0.25f));
    CHECK(!curved.Answers());
}

} // namespace control_rig_answer_tests
