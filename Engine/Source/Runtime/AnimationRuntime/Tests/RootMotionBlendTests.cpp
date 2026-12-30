#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Math/InterpCurveMath.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR4d 시험이다(Docs/Design/AnimationRuntime 7.8.1절): 가중 root motion 누적·채우기·꺼내기.
namespace rocks::test {
namespace root_motion_blend_tests_file {

constexpr float Tolerance = 1.0e-5f;

bool NearBlendVector(const Vec3& a, const Vec3& b) noexcept {
    return Near(a.x, b.x, Tolerance) && Near(a.y, b.y, Tolerance) && Near(a.z, b.z, Tolerance);
}

// 성분까지 같은지다(부호 포함 — 정규화하지 않은 가중 합을 확인한다).
bool NearComponents(const Quat& a, const Quat& b) noexcept {
    return Near(a.x, b.x, Tolerance) && Near(a.y, b.y, Tolerance) && Near(a.z, b.z, Tolerance) &&
           Near(a.w, b.w, Tolerance);
}

// 같은 회전인지다(q와 −q는 같다).
bool SameBlendRotation(const Quat& a, const Quat& b) noexcept {
    return Near(math::Abs(Dot(a, b)), 1.0f, Tolerance);
}

Quat BlendYaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

Quat Weighted(const Quat& a, float weightA, const Quat& b, float weightB) noexcept {
    return Quat(a.x * weightA + b.x * weightB, a.y * weightA + b.y * weightB,
                a.z * weightA + b.z * weightB, a.w * weightA + b.w * weightB);
}

Quat Normalized(const Quat& value) noexcept {
    return value.TryNormalize().Value();
}

Quat Negated(const Quat& value) noexcept {
    return Quat(-value.x, -value.y, -value.z, -value.w);
}

// 첫 가중 조각: 회전 네 성분·이동에 weight를 곱하고(정규화하지 않음) scale은 1, 가중은 weight.
TEST(RootMotionBlend_FirstPiece) {
    RootMotionAccumulator motion;
    const Transform3f piece(BlendYaw(60.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::Splat(2.0f));
    motion.AccumulateWithBlend(piece, 0.5f);
    CHECK(motion.HasRootMotion());
    CHECK(motion.BlendWeight() == 0.5f);
    CHECK(NearComponents(motion.Transform().rotation,
                         Weighted(piece.rotation, 0.5f, Quat::Identity(), 0.0f)));
    CHECK(NearBlendVector(motion.Transform().translation, Vec3(5.0f, 0.0f, 0.0f)));
    CHECK(NearBlendVector(motion.Transform().scale, Vec3::One()));
}

// 두 조각 0.3·0.7: 회전은 정규화(0.3 q1 + 0.7 q2), 이동은 가중 합. 반대 부호 q2도 같은 결과다.
TEST(RootMotionBlend_TwoPieces) {
    const Quat first = BlendYaw(30.0f);
    const Quat second = BlendYaw(90.0f);
    const Vec3 firstMove(10.0f, 0.0f, 0.0f);
    const Vec3 secondMove(0.0f, 20.0f, 0.0f);
    const Quat expected = Normalized(Weighted(first, 0.3f, second, 0.7f));
    for (const bool negate : {false, true}) {
        RootMotionAccumulator motion;
        motion.AccumulateWithBlend(Transform3f(first, firstMove, Vec3::One()), 0.3f);
        motion.AccumulateWithBlend(
            Transform3f(negate ? Negated(second) : second, secondMove, Vec3::One()), 0.7f);
        CHECK(Near(motion.BlendWeight(), 1.0f, Tolerance));
        CHECK(NearComponents(motion.Transform().rotation, Weighted(first, 0.3f, second, 0.7f)));
        motion.MakeUpToFullWeight();
        CHECK(NearComponents(motion.Transform().rotation, expected));
        CHECK(NearBlendVector(motion.Transform().translation, Vec3(3.0f, 14.0f, 0.0f)));
    }
}

// MakeUpToFullWeight: 모자란 가중은 항등으로 채우고, 남은 가중 ≤ 1e-4·가중 > 1이면 정규화만,
// 빈 누적기는 항등 조각이 생긴다.
TEST(RootMotionBlend_MakeUpToFullWeight) {
    const Quat turn = BlendYaw(90.0f);
    const Transform3f piece(turn, Vec3(8.0f, 0.0f, 0.0f), Vec3::One());

    RootMotionAccumulator partial;
    partial.AccumulateWithBlend(piece, 0.25f);
    partial.MakeUpToFullWeight();
    CHECK(Near(partial.BlendWeight(), 1.0f, Tolerance));
    CHECK(NearComponents(partial.Transform().rotation,
                         Normalized(Weighted(turn, 0.25f, Quat::Identity(), 0.75f))));
    CHECK(NearBlendVector(partial.Transform().translation, Vec3(2.0f, 0.0f, 0.0f)));

    // 남은 가중 5e-5는 하한(1e-4) 아래라 항등을 더하지 않는다.
    constexpr float AlmostFull = 1.0f - 5.0e-5f;
    RootMotionAccumulator almost;
    almost.AccumulateWithBlend(piece, AlmostFull);
    almost.MakeUpToFullWeight();
    CHECK(almost.BlendWeight() == AlmostFull);
    CHECK(NearComponents(almost.Transform().rotation, turn));
    CHECK(NearBlendVector(almost.Transform().translation, Vec3(8.0f * AlmostFull, 0.0f, 0.0f)));

    RootMotionAccumulator over;
    over.AccumulateWithBlend(piece, 2.0f);
    over.MakeUpToFullWeight();
    CHECK(over.BlendWeight() == 2.0f);
    CHECK(NearComponents(over.Transform().rotation, turn));
    CHECK(NearBlendVector(over.Transform().translation, Vec3(16.0f, 0.0f, 0.0f)));

    RootMotionAccumulator empty;
    empty.MakeUpToFullWeight();
    CHECK(empty.HasRootMotion() && empty.BlendWeight() == 1.0f);
    CHECK(NearComponents(empty.Transform().rotation, Quat::Identity()));
    CHECK(NearBlendVector(empty.Transform().translation, Vec3::Zero()));
}

// 조각 없는 other는 아무것도 바꾸지 않고, Accumulate는 가중을 바꾸지 않으며, scale은 늘 1이다.
TEST(RootMotionBlend_OtherAndWeight) {
    RootMotionAccumulator empty;
    RootMotionAccumulator motion;
    motion.Accumulate(empty);
    motion.AccumulateWithBlend(empty, 0.5f);
    CHECK(!motion.HasRootMotion() && motion.BlendWeight() == 0.0f);

    const Transform3f forward(Quat::Identity(), Vec3(10.0f, 0.0f, 0.0f), Vec3::Splat(3.0f));
    RootMotionAccumulator other;
    other.Accumulate(forward);
    motion.Accumulate(other);
    CHECK(motion.HasRootMotion() && motion.BlendWeight() == 1.0f);
    motion.Accumulate(Transform3f(BlendYaw(90.0f), Vec3::Zero(), Vec3::One()));
    CHECK(motion.BlendWeight() == 1.0f);
    motion.AccumulateWithBlend(other, 0.5f);
    CHECK(Near(motion.BlendWeight(), 1.5f, Tolerance));
    CHECK(NearBlendVector(motion.Transform().scale, Vec3::One()));
    CHECK(NearBlendVector(motion.Transform().translation, Vec3(15.0f, 0.0f, 0.0f)));
    motion.Reset();
    CHECK(!motion.HasRootMotion() && motion.BlendWeight() == 0.0f);
    CHECK(NearComponents(motion.Transform().rotation, Quat::Identity()));
    CHECK(NearBlendVector(motion.Transform().translation, Vec3::Zero()));
}

// 부호 경계(내적 = 0은 더한다)와 NormalizeRotation(회전만 정규화).
TEST(RootMotionBlend_SignBoundaryAndNormalize) {
    // yaw 180°를 성분으로 직접 둔다(축·각 계산은 w에 −0이 아닌 작은 음수를 남길 수 있다).
    const Quat halfTurn(0.0f, 0.0f, 1.0f, 0.0f);
    RootMotionAccumulator motion;
    motion.AccumulateWithBlend(Transform3f::Identity(), 1.0f);
    motion.AccumulateWithBlend(Transform3f(halfTurn, Vec3::Zero(), Vec3::One()), 1.0f);
    CHECK(NearComponents(motion.Transform().rotation, Quat(0.0f, 0.0f, 1.0f, 1.0f)));

    const Quat turn = BlendYaw(90.0f);
    RootMotionAccumulator half;
    half.AccumulateWithBlend(Transform3f(turn, Vec3(8.0f, 0.0f, 0.0f), Vec3::One()), 0.5f);
    half.NormalizeRotation();
    CHECK(NearComponents(half.Transform().rotation, turn));
    CHECK(half.BlendWeight() == 0.5f);
    CHECK(NearBlendVector(half.Transform().translation, Vec3(4.0f, 0.0f, 0.0f)));
}

// Consume(α): 몫은 (Slerp(항등, 회전, α), 이동 · α), 남은 것과 몫을 합성하면 원래 누적이다.
TEST(RootMotionBlend_Consume) {
    const Transform3f original(BlendYaw(80.0f), Vec3(10.0f, 20.0f, 0.0f), Vec3::One());
    RootMotionAccumulator motion;
    motion.Accumulate(original);
    const RootMotionAccumulator consumed = motion.Consume(0.25f);
    CHECK(consumed.HasRootMotion() && consumed.BlendWeight() == 1.0f);
    CHECK(SameBlendRotation(consumed.Transform().rotation, BlendYaw(20.0f)));
    CHECK(NearBlendVector(consumed.Transform().translation, Vec3(2.5f, 5.0f, 0.0f)));
    const Transform3f rebuilt =
        Transform3f::MultiplyDiscardShear(motion.Transform(), consumed.Transform());
    CHECK(SameBlendRotation(rebuilt.rotation, original.rotation));
    CHECK(NearBlendVector(rebuilt.translation, original.translation));

    RootMotionAccumulator none;
    none.Accumulate(original);
    const RootMotionAccumulator nothing = none.Consume(0.0f);
    CHECK(SameBlendRotation(nothing.Transform().rotation, Quat::Identity()));
    CHECK(NearBlendVector(nothing.Transform().translation, Vec3::Zero()));
    CHECK(SameBlendRotation(none.Transform().rotation, original.rotation));
    CHECK(NearBlendVector(none.Transform().translation, original.translation));

    RootMotionAccumulator all;
    all.Accumulate(original);
    const RootMotionAccumulator everything = all.Consume(1.0f);
    CHECK(SameBlendRotation(everything.Transform().rotation, original.rotation));
    CHECK(NearBlendVector(everything.Transform().translation, original.translation));
    CHECK(SameBlendRotation(all.Transform().rotation, Quat::Identity()));
    CHECK(NearBlendVector(all.Transform().translation, Vec3::Zero()));

    all.Accumulate(original);
    all.ScaleTranslation(2.0f);
    CHECK(NearBlendVector(all.Transform().translation, Vec3(20.0f, 40.0f, 0.0f)));
}

// Consume: 가중 합 뒤에도 남은 것·몫의 합성이 원래이고, 빈 누적기는 항등 몫을 주며 그대로 남고,
// 보간은 CurveSlerp(UE FQuat::Slerp와 같은 식)다.
TEST(RootMotionBlend_ConsumeWeightedAndEmpty) {
    RootMotionAccumulator blended;
    blended.AccumulateWithBlend(Transform3f(BlendYaw(30.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::One()),
                                0.5f);
    blended.AccumulateWithBlend(Transform3f(BlendYaw(90.0f), Vec3(0.0f, 10.0f, 0.0f), Vec3::One()),
                                0.5f);
    blended.MakeUpToFullWeight();
    const Transform3f before = blended.Transform();
    const RootMotionAccumulator consumed = blended.Consume(0.5f);
    const Transform3f rebuilt =
        Transform3f::MultiplyDiscardShear(blended.Transform(), consumed.Transform());
    CHECK(SameBlendRotation(rebuilt.rotation, before.rotation));
    CHECK(NearBlendVector(rebuilt.translation, before.translation));

    RootMotionAccumulator empty;
    const RootMotionAccumulator fromEmpty = empty.Consume(0.5f);
    CHECK(fromEmpty.HasRootMotion() && fromEmpty.BlendWeight() == 1.0f);
    CHECK(NearComponents(fromEmpty.Transform().rotation, Quat::Identity()));
    CHECK(!empty.HasRootMotion() && empty.BlendWeight() == 0.0f);
    CHECK(NearComponents(empty.Transform().rotation, Quat::Identity()));

    // 반각 0.02 rad(회전 0.04 rad): cos 0.9998은 Rocks Slerp(0.9995)와 CurveSlerp(0.9999)의 전환
    // 사이라 두 보간이 다른 식을 쓴다.
    constexpr float SmallAngle = 0.04f;
    const Quat small = Quat::FromUnitAxisAngle(Vec3::Up(), SmallAngle);
    RootMotionAccumulator nearly;
    nearly.Accumulate(Transform3f(small, Vec3::Zero(), Vec3::One()));
    const Quat expected = CurveSlerp(Quat::Identity(), small, 0.3f);
    const Quat actual = nearly.Consume(0.3f).Transform().rotation;
    CHECK(actual.x == expected.x && actual.y == expected.y && actual.z == expected.z &&
          actual.w == expected.w);
}

} // namespace root_motion_blend_tests_file
} // namespace rocks::test
