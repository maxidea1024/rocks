#include <TestSupport/Test.h>
#include <TestSupport/MathTestSupport.h>
#include <Core/Math/Transform.h>

// Transform3::MultiplyDiscardShear·RelativeToDiscardShear 시험이다(Docs/Design/AnimationRuntime
// 3.2절 — UE FTransform::Multiply·GetRelativeTransform과 같은 성분별 계산).
namespace rocks::test {
namespace math_transform_discard_shear_tests_file {

namespace {

constexpr float Tolerance = 1.0e-4f;

bool NearVector(const Vec3& a, const Vec3& b, float tolerance = Tolerance) noexcept {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) && Near(a.z, b.z, tolerance);
}

// 같은 회전이면 참이다(q와 −q는 같은 회전).
bool SameRotation(const Quat& a, const Quat& b, float tolerance = Tolerance) noexcept {
    const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    return Near(math::Abs(dot), 1.0f, tolerance);
}

Quat Yaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

} // namespace

// 자식 회전 + 부모 비균일 scale: TryMultiply는 shear로 실패하고, 이 함수는 UE 성분 결과를 낸다.
TEST(MathTransformDiscardShear_MultiplyComponentwise) {
    const Transform3f child(Yaw(45.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::One());
    const Transform3f parent(Quat::Identity(), Vec3(0.0f, 0.0f, 5.0f), Vec3(1.0f, 3.0f, 1.0f));
    CHECK(!Transform3f::TryMultiply(child, parent));
    const Transform3f result = Transform3f::MultiplyDiscardShear(child, parent);
    CHECK(SameRotation(result.rotation, Yaw(45.0f)));
    CHECK(NearVector(result.translation, Vec3(10.0f, 0.0f, 5.0f)));
    CHECK(NearVector(result.scale, Vec3(1.0f, 3.0f, 1.0f)));
}

// 부모 회전이 자식 이동에 부모 scale을 곱한 뒤 적용된다(UE: Q_B(S_B · T_A) + T_B).
TEST(MathTransformDiscardShear_MultiplyParentRotation) {
    const Transform3f child(Quat::Identity(), Vec3(100.0f, 0.0f, 0.0f), Vec3(2.0f, 1.0f, 1.0f));
    const Transform3f parent(Yaw(90.0f), Vec3(0.0f, 0.0f, 50.0f), Vec3(1.0f, 3.0f, 1.0f));
    const Transform3f result = Transform3f::MultiplyDiscardShear(child, parent);
    CHECK(SameRotation(result.rotation, Yaw(90.0f)));
    CHECK(NearVector(result.translation, Vec3(0.0f, 100.0f, 50.0f), 1.0e-3f));
    CHECK(NearVector(result.scale, Vec3(2.0f, 3.0f, 1.0f)));
}

// shear가 없으면 TryMultiply와 같은 변환이다(점 변환으로 대조).
TEST(MathTransformDiscardShear_MatchesTryMultiplyWithoutShear) {
    const Transform3f child(Yaw(30.0f), Vec3(1.0f, 2.0f, 3.0f), Vec3::Splat(1.5f));
    const Transform3f parent(Quat::FromUnitAxisAngle(Vec3(1.0f, 0.0f, 0.0f), 0.7f),
                             Vec3(-4.0f, 5.0f, 6.0f), Vec3::Splat(0.5f));
    auto exact = Transform3f::TryMultiply(child, parent);
    REQUIRE(exact);
    const Transform3f result = Transform3f::MultiplyDiscardShear(child, parent);
    CHECK(SameRotation(result.rotation, exact.Value().rotation));
    CHECK(NearVector(result.translation, exact.Value().translation));
    CHECK(NearVector(result.scale, exact.Value().scale));
    const Vec3 point(7.0f, -8.0f, 9.0f);
    CHECK(NearVector(result.TransformPoint(point),
                     parent.TransformPoint(child.TransformPoint(point)), 1.0e-3f));
}

// 음수 scale은 행렬 경로다: 원하는 scale 부호를 축에 되돌려 회전을 만든다.
TEST(MathTransformDiscardShear_MultiplyNegativeScale) {
    const Transform3f child(Quat::Identity(), Vec3(5.0f, 0.0f, 0.0f), Vec3(-1.0f, 1.0f, 1.0f));
    const Transform3f parent(Yaw(90.0f), Vec3::Zero(), Vec3::One());
    const Transform3f result = Transform3f::MultiplyDiscardShear(child, parent);
    CHECK(NearVector(result.scale, Vec3(-1.0f, 1.0f, 1.0f)));
    CHECK(SameRotation(result.rotation, Yaw(90.0f)));
    CHECK(NearVector(result.translation, Vec3(0.0f, 5.0f, 0.0f)));
    const Vec3 point(1.0f, 2.0f, 3.0f);
    CHECK(NearVector(result.TransformPoint(point), Vec3(-2.0f, 4.0f, 3.0f)));
}

// 음수 + 부모 비균일 scale + 자식 회전: shear가 생기는 행렬 경로다(손 계산 값).
// M 행 = (−c, −2s, 0), (−s, 2c, 0), (0, 0, 1)(c = s = √½) → 단위 길이 → 부호 (−1, +1, +1) →
// X축 (1, 2, 0)/√5, Y축 (−1, 2, 0)/√5. 대각합 > 0: w² ∝ (2 + 3/√5)/4, z ∝ (3/√5)/(4w), 정규화.
TEST(MathTransformDiscardShear_MultiplyNegativeShear) {
    const Transform3f child(Yaw(45.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(-1.0f, 1.0f, 1.0f));
    const Transform3f parent(Quat::Identity(), Vec3::Zero(), Vec3(1.0f, 2.0f, 1.0f));
    REQUIRE(!Transform3f::TryMultiply(child, parent));
    const Transform3f result = Transform3f::MultiplyDiscardShear(child, parent);
    CHECK(Near(result.rotation.x, 0.0f, Tolerance));
    CHECK(Near(result.rotation.y, 0.0f, Tolerance));
    CHECK(Near(result.rotation.z, 0.372584f, Tolerance));
    CHECK(Near(result.rotation.w, 0.927998f, Tolerance));
    CHECK(NearVector(result.scale, Vec3(-1.0f, 2.0f, 1.0f)));
    CHECK(NearVector(result.translation, Vec3(0.0f, 2.0f, 0.0f)));
}

// 음수와 0 scale을 함께: 0 축이 남아 회전은 항등이다(UE TQuat(const TMatrix&)).
TEST(MathTransformDiscardShear_MultiplyNegativeAndZeroScale) {
    const Transform3f child(Yaw(30.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(-1.0f, 0.0f, 1.0f));
    const Transform3f result = Transform3f::MultiplyDiscardShear(child, Transform3f::Identity());
    CHECK(result.rotation == Quat::Identity());
    CHECK(NearVector(result.scale, Vec3(-1.0f, 0.0f, 1.0f)));
    CHECK(NearVector(result.translation, Vec3(1.0f, 0.0f, 0.0f)));
}

// 상대 변환은 합성의 역이다(shear 없는 비균일 scale 포함).
TEST(MathTransformDiscardShear_RelativeInvertsMultiply) {
    const Transform3f child(Yaw(20.0f), Vec3(3.0f, -2.0f, 1.0f), Vec3(1.0f, 2.0f, 0.5f));
    const Transform3f parent(Yaw(-70.0f), Vec3(10.0f, 0.0f, -5.0f), Vec3::Splat(2.0f));
    const Transform3f world = Transform3f::MultiplyDiscardShear(child, parent);
    const Transform3f relative = world.RelativeToDiscardShear(parent);
    CHECK(SameRotation(relative.rotation, child.rotation));
    CHECK(NearVector(relative.translation, child.translation));
    CHECK(NearVector(relative.scale, child.scale));
}

// 회전축이 다른 부모: 곱 순서(other.rotation⁻¹ × rotation)가 틀리면 실패한다.
TEST(MathTransformDiscardShear_RelativeNonCommutingRotation) {
    const Transform3f child(Yaw(30.0f), Vec3(1.0f, 2.0f, 3.0f), Vec3::One());
    const Transform3f parent(Quat::FromUnitAxisAngle(Vec3::Forward(), math::Pi<float> / 3.0f),
                             Vec3(4.0f, 0.0f, -1.0f), Vec3::Splat(2.0f));
    const Transform3f world = Transform3f::MultiplyDiscardShear(child, parent);
    const Transform3f relative = world.RelativeToDiscardShear(parent);
    CHECK(SameRotation(relative.rotation, child.rotation));
    CHECK(!SameRotation(world.rotation, child.rotation * parent.rotation));
    CHECK(NearVector(relative.translation, child.translation));
    CHECK(NearVector(relative.scale, child.scale));
}

// 0 scale 기준의 역수는 0이다(UE GetSafeScaleReciprocal).
TEST(MathTransformDiscardShear_RelativeZeroScale) {
    const Transform3f value(Quat::Identity(), Vec3(4.0f, 6.0f, 0.0f), Vec3::Splat(2.0f));
    const Transform3f other(Quat::Identity(), Vec3::Zero(), Vec3(0.0f, 1.0f, 1.0f));
    const Transform3f relative = value.RelativeToDiscardShear(other);
    CHECK(NearVector(relative.scale, Vec3(0.0f, 2.0f, 2.0f)));
    CHECK(NearVector(relative.translation, Vec3(0.0f, 6.0f, 0.0f)));
}

// 기준 회전의 제곱 길이가 1에서 0.01보다 멀면 항등이다(경계 0.01은 정규화로 본다).
TEST(MathTransformDiscardShear_RelativeNonNormalizedOther) {
    const Transform3d value(Quatd::Identity(), Vec3d(1.0, 2.0, 3.0), Vec3d::One());
    const Transform3d far(Quatd(0.0, 0.0, 0.0, math::Sqrt(1.0101)), Vec3d::Zero(), Vec3d::One());
    const Transform3d relativeFar = value.RelativeToDiscardShear(far);
    CHECK(relativeFar.rotation == Quatd::Identity());
    CHECK(relativeFar.translation == Vec3d::Zero());
    CHECK(relativeFar.scale == Vec3d::One());
    const Transform3d near(Quatd(0.0, 0.0, 0.0, math::Sqrt(1.0099)), Vec3d::Zero(), Vec3d::One());
    const Transform3d relativeNear = value.RelativeToDiscardShear(near);
    CHECK(relativeNear.translation != Vec3d::Zero());
}

// 음수 scale과 특이 기준: 기준 역행렬 대신 항등 행렬을 쓴다(UE Matrix::Inverse).
TEST(MathTransformDiscardShear_RelativeNegativeSingularOther) {
    const Transform3f value(Quat::Identity(), Vec3(4.0f, 5.0f, 6.0f), Vec3(-1.0f, 1.0f, 1.0f));
    const Transform3f other(Quat::Identity(), Vec3(1.0f, 1.0f, 1.0f), Vec3::Zero());
    const Transform3f relative = value.RelativeToDiscardShear(other);
    CHECK(NearVector(relative.translation, Vec3(4.0f, 5.0f, 6.0f)));
    CHECK(NearVector(relative.scale, Vec3::Zero()));
    CHECK(relative.rotation.IsFinite());
}

// 음수 scale 상대도 합성의 역이다.
TEST(MathTransformDiscardShear_RelativeNegativeScale) {
    const Transform3f child(Yaw(15.0f), Vec3(2.0f, 1.0f, 0.0f), Vec3(-1.0f, 1.0f, 1.0f));
    const Transform3f parent(Yaw(40.0f), Vec3(0.0f, 3.0f, 0.0f), Vec3::One());
    const Transform3f world = Transform3f::MultiplyDiscardShear(child, parent);
    const Transform3f relative = world.RelativeToDiscardShear(parent);
    const Vec3 point(1.0f, -1.0f, 2.0f);
    CHECK(NearVector(relative.TransformPoint(point), child.TransformPoint(point)));
    CHECK(NearVector(relative.scale, child.scale));
}

} // namespace math_transform_discard_shear_tests_file
} // namespace rocks::test
