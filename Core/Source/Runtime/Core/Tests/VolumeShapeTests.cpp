#include <Core/Math/ConvexHull.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/VolumeShape.h>
#include <TestSupport/Test.h>
#include <math.h>
#include <stdio.h>

// 영역 형상 거리 시험이다(VolumeShape.h·ConvexHull.h — Docs/Design/EngineRuntime 28.2절):
// 상자·구·캡슐의 안·경계·밖(회전 포함), 캡슐 반 높이 보정, 볼록 껍질(감기 방향·퇴화 삼각형·쓰이지
// 않는 꼭짓점·평평함), 오류.
using namespace rocks;
namespace volume_shape_tests_file {

namespace {

constexpr double VolumeTolerance = 1.0e-9;

bool NearVolume(const Result<double>& value, double expected) noexcept {
    if (!value) {
        printf("  failed, expected %.12g\n", expected);
        return false;
    }

    const bool same = fabs(value.Value() - expected) <= VolumeTolerance;
    if (!same) {
        printf("  distance %.12g, expected %.12g\n", value.Value(), expected);
    }

    return same;
}

bool RejectsVolume(const Result<double>& value) noexcept {
    return !value && value.Error() == ErrorCode::InvalidArgument;
}

// 원점 중심 한 변 2 정육면체(꼭짓점 8, 삼각형 12 — 일부는 일부러 감기 방향을 뒤집었다).
constexpr Vec3d CubeVertices[] = {
    Vec3d(-1, -1, -1), Vec3d(1, -1, -1), Vec3d(1, 1, -1), Vec3d(-1, 1, -1),
    Vec3d(-1, -1, 1),  Vec3d(1, -1, 1),  Vec3d(1, 1, 1),  Vec3d(-1, 1, 1),
};
constexpr uint32 CubeIndices[] = {
    0, 1, 2, 0, 2, 3, // 아래(−Z)
    4, 6, 5, 4, 7, 6, // 위(+Z) — 반대 감기
    0, 4, 5, 0, 5, 1, // −Y
    1, 5, 6, 1, 6, 2, // +X
    2, 6, 7, 2, 7, 3, // +Y
    3, 7, 4, 3, 4, 0, // −X
};

} // namespace

// 28.2절: 상자(회전)·구·캡슐 — 안·경계는 0, 밖은 표면까지 거리.
TEST(VolumeShape_PrimitiveDistances) {
    auto box = VolumeShape::TryBox(Vec3d(100, 0, 0), Quatd::Identity(), Vec3d(10, 20, 30));
    REQUIRE(box);
    CHECK(NearVolume(TryDistanceToVolume(box.Value(), Vec3d(100, 0, 0)), 0.0));
    CHECK(NearVolume(TryDistanceToVolume(box.Value(), Vec3d(110, 20, 30)), 0.0));
    CHECK(NearVolume(TryDistanceToVolume(box.Value(), Vec3d(115, 0, 0)), 5.0));
    // 모서리 밖: (3, 4) 대각.
    CHECK(NearVolume(TryDistanceToVolume(box.Value(), Vec3d(113, 24, 0)), 5.0));

    // yaw 90°: 지역 X(10)가 월드 Y다.
    const Quatd yaw = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    auto turned = VolumeShape::TryBox(Vec3d(0, 0, 0), yaw, Vec3d(10, 20, 30));
    REQUIRE(turned);
    CHECK(NearVolume(TryDistanceToVolume(turned.Value(), Vec3d(0, 12, 0)), 2.0));
    CHECK(NearVolume(TryDistanceToVolume(turned.Value(), Vec3d(19, 0, 0)), 0.0));
    CHECK(NearVolume(TryDistanceToVolume(turned.Value(), Vec3d(25, 0, 0)), 5.0));

    auto sphere = VolumeShape::TrySphere(Vec3d(0, 0, 50), 10.0);
    REQUIRE(sphere);
    CHECK(NearVolume(TryDistanceToVolume(sphere.Value(), Vec3d(0, 0, 55)), 0.0));
    CHECK(NearVolume(TryDistanceToVolume(sphere.Value(), Vec3d(0, 10, 50)), 0.0));
    CHECK(NearVolume(TryDistanceToVolume(sphere.Value(), Vec3d(30, 0, 50)), 20.0));

    // 캡슐: 반지름 10, 반 높이 50 — 축 선분 z ∈ [−40, 40].
    auto capsule = VolumeShape::TryCapsule(Vec3d(0, 0, 0), Quatd::Identity(), 10.0, 50.0);
    REQUIRE(capsule);
    CHECK(capsule.Value().halfHeight == 50.0);
    CHECK(NearVolume(TryDistanceToVolume(capsule.Value(), Vec3d(0, 0, 50)), 0.0));
    CHECK(NearVolume(TryDistanceToVolume(capsule.Value(), Vec3d(0, 0, 60)), 10.0));
    CHECK(NearVolume(TryDistanceToVolume(capsule.Value(), Vec3d(25, 0, 0)), 15.0));
    // pitch 90°: 축이 월드 X다.
    const Quatd pitch = Rotator<double>(90.0, 0.0, 0.0).ToQuaternion();
    auto lying = VolumeShape::TryCapsule(Vec3d(0, 0, 0), pitch, 10.0, 50.0);
    REQUIRE(lying);
    CHECK(NearVolume(TryDistanceToVolume(lying.Value(), Vec3d(55, 0, 0)), 5.0));
    CHECK(NearVolume(TryDistanceToVolume(lying.Value(), Vec3d(0, 0, 25)), 15.0));
    // 반 높이 < 반지름이면 반지름으로 올린다(구와 같다).
    auto round = VolumeShape::TryCapsule(Vec3d(0, 0, 0), Quatd::Identity(), 10.0, 4.0);
    REQUIRE(round);
    CHECK(round.Value().halfHeight == 10.0);
    CHECK(NearVolume(TryDistanceToVolume(round.Value(), Vec3d(0, 0, 13)), 3.0));

    // 0 크기도 형상이다(점).
    auto point = VolumeShape::TrySphere(Vec3d(1, 2, 3), 0.0);
    REQUIRE(point);
    CHECK(NearVolume(TryDistanceToVolume(point.Value(), Vec3d(1, 2, 3)), 0.0));
}

// 28.2절: 잘못된 입력은 InvalidArgument다.
TEST(VolumeShape_RejectsInvalidInput) {
    const double notANumber = nan("");
    CHECK(!VolumeShape::TryBox(Vec3d(0, 0, 0), Quatd::Identity(), Vec3d(-1, 1, 1)));
    CHECK(!VolumeShape::TryBox(Vec3d(0, 0, 0), Quatd(0, 0, 0, 0), Vec3d(1, 1, 1)));
    CHECK(!VolumeShape::TryBox(Vec3d(notANumber, 0, 0), Quatd::Identity(), Vec3d(1, 1, 1)));
    CHECK(!VolumeShape::TrySphere(Vec3d(0, 0, 0), -1.0));
    CHECK(!VolumeShape::TrySphere(Vec3d(0, 0, 0), HUGE_VAL));
    CHECK(!VolumeShape::TryCapsule(Vec3d(0, 0, 0), Quatd::Identity(), 1.0, notANumber));
    // 정규화하지 않은 회전은 정규화한다.
    auto scaled = VolumeShape::TryBox(Vec3d(0, 0, 0), Quatd(0, 0, 0, 2), Vec3d(1, 1, 1));
    REQUIRE(scaled);
    CHECK(scaled.Value().rotation == Quatd::Identity());

    auto sphere = VolumeShape::TrySphere(Vec3d(0, 0, 0), 1.0);
    REQUIRE(sphere);
    CHECK(RejectsVolume(TryDistanceToVolume(sphere.Value(), Vec3d(0, notANumber, 0))));
    // Try* 밖에서 망가뜨린 값도 거부한다.
    VolumeShape broken = sphere.Value();
    broken.radius = -1.0;
    CHECK(RejectsVolume(TryDistanceToVolume(broken, Vec3d(0, 0, 0))));
    VolumeShape capsule = sphere.Value();
    capsule.kind = VolumeShapeKind::Capsule;
    capsule.halfHeight = 0.5;
    CHECK(RejectsVolume(TryDistanceToVolume(capsule, Vec3d(0, 0, 0))));
    VolumeShape rotated = sphere.Value();
    rotated.rotation = Quatd(0, 0, 0, 3);
    CHECK(RejectsVolume(TryDistanceToVolume(rotated, Vec3d(0, 0, 0))));
}

// 28.2절: 볼록 껍질 — 안은 0, 밖은 삼각형 최솟값, 감기 방향과 퇴화 삼각형에 흔들리지 않는다.
TEST(VolumeShape_ConvexHullDistance) {
    const ConvexHullView cube{Span<const Vec3d>(CubeVertices, 8),
                              Span<const uint32>(CubeIndices, 36)};
    CHECK(NearVolume(TryDistanceToConvexHull(cube, Vec3d(0, 0, 0)), 0.0));
    CHECK(NearVolume(TryDistanceToConvexHull(cube, Vec3d(0.5, -0.5, 0.99)), 0.0));
    CHECK(NearVolume(TryDistanceToConvexHull(cube, Vec3d(1, 1, 1)), 0.0));
    CHECK(NearVolume(TryDistanceToConvexHull(cube, Vec3d(0, 0, 3)), 2.0));
    CHECK(NearVolume(TryDistanceToConvexHull(cube, Vec3d(-4, 0, 0)), 3.0));
    // 모서리 쪽: (1 + 3, 1 + 4, 0) → 5.
    CHECK(NearVolume(TryDistanceToConvexHull(cube, Vec3d(4, 5, 0)), 5.0));
    // 꼭짓점 쪽: (2, 2, 2) → √3.
    CHECK(NearVolume(TryDistanceToConvexHull(cube, Vec3d(2, 2, 2)), sqrt(3.0)));

    // 사면체(0,0,0)·(1,0,0)·(0,1,0)·(0,0,1): 빗면 바깥 점.
    const Vec3d tetraVertices[] = {Vec3d(0, 0, 0), Vec3d(1, 0, 0), Vec3d(0, 1, 0), Vec3d(0, 0, 1)};
    const uint32 tetraIndices[] = {0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3, 0, 0, 1};
    const ConvexHullView tetra{Span<const Vec3d>(tetraVertices, 4),
                               Span<const uint32>(tetraIndices, 12)};
    CHECK(NearVolume(TryDistanceToConvexHull(tetra, Vec3d(0.1, 0.1, 0.1)), 0.0));
    CHECK(NearVolume(TryDistanceToConvexHull(tetra, Vec3d(1, 1, 1)), 2.0 / sqrt(3.0)));
    CHECK(NearVolume(TryDistanceToConvexHull(tetra, Vec3d(-1, 0.2, 0.2)), 1.0));
    // 퇴화 삼각형(0, 0, 1)을 섞어도 결과가 같다.
    const ConvexHullView tetraWithDegenerate{Span<const Vec3d>(tetraVertices, 4),
                                             Span<const uint32>(tetraIndices, 15)};
    CHECK(
        NearVolume(TryDistanceToConvexHull(tetraWithDegenerate, Vec3d(1, 1, 1)), 2.0 / sqrt(3.0)));
    CHECK(NearVolume(TryDistanceToConvexHull(tetraWithDegenerate, Vec3d(0.1, 0.1, 0.1)), 0.0));

    // 오류: 꼭짓점 부족, 색인 수, 범위 밖, 비유한, 평면이 없다.
    CHECK(RejectsVolume(TryDistanceToConvexHull(
        ConvexHullView{Span<const Vec3d>(tetraVertices, 3), Span<const uint32>(tetraIndices, 3)},
        Vec3d(0, 0, 0))));
    CHECK(RejectsVolume(TryDistanceToConvexHull(
        ConvexHullView{Span<const Vec3d>(tetraVertices, 4), Span<const uint32>(tetraIndices, 4)},
        Vec3d(0, 0, 0))));
    const uint32 outOfRange[] = {0, 1, 4};
    CHECK(RejectsVolume(TryDistanceToConvexHull(
        ConvexHullView{Span<const Vec3d>(tetraVertices, 4), Span<const uint32>(outOfRange, 3)},
        Vec3d(0, 0, 0))));
    const uint32 onlyDegenerate[] = {0, 0, 1};
    CHECK(RejectsVolume(TryDistanceToConvexHull(
        ConvexHullView{Span<const Vec3d>(tetraVertices, 4), Span<const uint32>(onlyDegenerate, 3)},
        Vec3d(0, 0, 0))));
    const Vec3d badVertices[] = {Vec3d(0, 0, 0), Vec3d(1, 0, 0), Vec3d(0, HUGE_VAL, 0),
                                 Vec3d(0, 0, 1)};
    CHECK(RejectsVolume(TryDistanceToConvexHull(
        ConvexHullView{Span<const Vec3d>(badVertices, 4), Span<const uint32>(tetraIndices, 12)},
        Vec3d(0, 0, 0))));
    CHECK(RejectsVolume(TryDistanceToConvexHull(tetra, Vec3d(nan(""), 0, 0))));
}

// 28.2절: 감기 방향을 모두 뒤집어도, 쓰이지 않는 먼 꼭짓점이 있어도 같고, 평평한 껍질은 거부한다.
TEST(VolumeShape_ConvexHullOrientationAndFlatness) {
    uint32 flipped[36];
    for (usize index = 0; index < 36; index += 3) {
        flipped[index] = CubeIndices[index];
        flipped[index + 1] = CubeIndices[index + 2];
        flipped[index + 2] = CubeIndices[index + 1];
    }

    const ConvexHullView reversed{Span<const Vec3d>(CubeVertices, 8),
                                  Span<const uint32>(flipped, 36)};
    CHECK(NearVolume(TryDistanceToConvexHull(reversed, Vec3d(0.5, 0.5, 0.5)), 0.0));
    CHECK(NearVolume(TryDistanceToConvexHull(reversed, Vec3d(0, 0, 3)), 2.0));

    // 9번째 꼭짓점(먼 곳)은 삼각형이 쓰지 않는다 — 중심에 넣으면 방향이 틀어진다.
    Vec3d withUnused[9];
    for (usize index = 0; index < 8; ++index) {
        withUnused[index] = CubeVertices[index];
    }

    withUnused[8] = Vec3d(1.0e4, 1.0e4, 1.0e4);
    const ConvexHullView unused{Span<const Vec3d>(withUnused, 9),
                                Span<const uint32>(CubeIndices, 36)};
    CHECK(NearVolume(TryDistanceToConvexHull(unused, Vec3d(0, 0, 0)), 0.0));
    CHECK(NearVolume(TryDistanceToConvexHull(unused, Vec3d(0, 0, 3)), 2.0));
    CHECK(NearVolume(TryDistanceToConvexHull(unused, Vec3d(-4, 0, 0)), 3.0));

    // 평평한 껍질(네 점이 z = 0 평면)은 부피가 없어 방향을 정할 수 없다.
    const Vec3d flatVertices[] = {Vec3d(0, 0, 0), Vec3d(1, 0, 0), Vec3d(1, 1, 0), Vec3d(0, 1, 0)};
    const uint32 flatIndices[] = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
    const ConvexHullView flat{Span<const Vec3d>(flatVertices, 4),
                              Span<const uint32>(flatIndices, 12)};
    CHECK(RejectsVolume(TryDistanceToConvexHull(flat, Vec3d(0.5, 0.5, 5.0))));
    CHECK(RejectsVolume(TryDistanceToConvexHull(flat, Vec3d(0.5, 0.5, -5.0))));
}

// 35.14절: 선분 진입 비율(TrySegmentEntry). 밖에서 들어가는 첫 자리, 안에서 시작하면 0, 빗나감,
// 길이 0, 회전, 오류.
namespace {

bool EntersAt(const Result<VolumeSegmentEntry>& entry, double expected) noexcept {
    if (!entry || !entry.Value().hit) {
        printf("  no entry, expected %.12g\n", expected);
        return false;
    }

    const bool same = fabs(entry.Value().time - expected) <= VolumeTolerance;
    if (!same) {
        printf("  entry %.12g, expected %.12g\n", entry.Value().time, expected);
    }

    return same;
}

bool Misses(const Result<VolumeSegmentEntry>& entry) noexcept {
    return entry && !entry.Value().hit && entry.Value().time == 0.0;
}

} // namespace

TEST(VolumeShape_SegmentEntryBox) {
    // 원점 중심 반 크기 (10, 20, 30) 상자.
    auto box = VolumeShape::TryBox(Vec3d(0, 0, 0), Quatd::Identity(), Vec3d(10, 20, 30));
    REQUIRE(box);
    // 위에서 아래로: z 50 → −50, 윗면 z 30에서 0.2.
    CHECK(EntersAt(TrySegmentEntry(box.Value(), Vec3d(0, 0, 50), Vec3d(0, 0, -50)), 0.2));
    // 옆에서: x −30 → 30, 면 x −10에서 1/3.
    CHECK(EntersAt(TrySegmentEntry(box.Value(), Vec3d(-30, 5, 0), Vec3d(30, 5, 0)), 1.0 / 3.0));
    // 안에서 시작하면 0, 경계에서 시작해도 0.
    CHECK(EntersAt(TrySegmentEntry(box.Value(), Vec3d(1, 2, 3), Vec3d(100, 0, 0)), 0.0));
    CHECK(EntersAt(TrySegmentEntry(box.Value(), Vec3d(10, 0, 0), Vec3d(100, 0, 0)), 0.0));
    // 끝이 면에 못 미치면, 옆으로 비껴가면, 축에 평행하게 밖을 지나면 빗나감.
    CHECK(Misses(TrySegmentEntry(box.Value(), Vec3d(0, 0, 100), Vec3d(0, 0, 31))));
    CHECK(Misses(TrySegmentEntry(box.Value(), Vec3d(-30, 0, 0), Vec3d(30, 0, 100))));
    CHECK(Misses(TrySegmentEntry(box.Value(), Vec3d(-30, 25, 0), Vec3d(30, 25, 0))));
    // 길이 0: 밖이면 빗나감, 안이면 0.
    CHECK(Misses(TrySegmentEntry(box.Value(), Vec3d(0, 0, 40), Vec3d(0, 0, 40))));
    CHECK(EntersAt(TrySegmentEntry(box.Value(), Vec3d(0, 0, 0), Vec3d(0, 0, 0)), 0.0));
    // z축으로 90도 돈 상자는 x 방향 반 크기가 20이다: x −40 → 40에서 0.25.
    auto turned = VolumeShape::TryBox(
        Vec3d(0, 0, 0), Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(10, 20, 30));
    REQUIRE(turned);
    CHECK(EntersAt(TrySegmentEntry(turned.Value(), Vec3d(-40, 0, 0), Vec3d(40, 0, 0)), 0.25));
}

TEST(VolumeShape_SegmentEntrySphereCapsule) {
    auto sphere = VolumeShape::TrySphere(Vec3d(100, 0, 0), 10.0);
    REQUIRE(sphere);
    // 중심선: x 0 → 200, 표면 x 90에서 0.45.
    CHECK(EntersAt(TrySegmentEntry(sphere.Value(), Vec3d(0, 0, 0), Vec3d(200, 0, 0)), 0.45));
    // y 6 옆을 지나면 표면 x = 100 − 8 = 92에서 0.46.
    CHECK(EntersAt(TrySegmentEntry(sphere.Value(), Vec3d(0, 6, 0), Vec3d(200, 6, 0)), 0.46));
    CHECK(Misses(TrySegmentEntry(sphere.Value(), Vec3d(0, 11, 0), Vec3d(200, 11, 0))));
    CHECK(EntersAt(TrySegmentEntry(sphere.Value(), Vec3d(100, 0, 5), Vec3d(0, 0, 0)), 0.0));

    // 반지름 10, 반 높이 30 캡슐(축 선분 z ±20).
    auto capsule = VolumeShape::TryCapsule(Vec3d(0, 0, 0), Quatd::Identity(), 10.0, 30.0);
    REQUIRE(capsule);
    // 옆면: x −50 → 50(z 5), 면 x −10에서 0.4.
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(-50, 0, 5), Vec3d(50, 0, 5)), 0.4));
    // 위 반구 꼭대기: z 100 → 0, z 30에서 0.7.
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(0, 0, 100), Vec3d(0, 0, 0)), 0.7));
    // 반구 높이(z 26)에서 옆으로: 반구 단면 반지름 8 → x −8, x −50 → 50에서 0.42.
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(-50, 0, 26), Vec3d(50, 0, 26)), 0.42));
    CHECK(Misses(TrySegmentEntry(capsule.Value(), Vec3d(-50, 0, 31), Vec3d(50, 0, 31))));
    // 눕힌 캡슐(pitch 90 — 축이 x): 위에서 아래로 z 50 → −50이 x 15(옆면 안)에서 0.4.
    auto lying = VolumeShape::TryCapsule(
        Vec3d(0, 0, 0), Rotator<double>(90.0, 0.0, 0.0).ToQuaternion(), 10.0, 30.0);
    REQUIRE(lying);
    CHECK(EntersAt(TrySegmentEntry(lying.Value(), Vec3d(15, 0, 50), Vec3d(15, 0, -50)), 0.4));
}

// 경계 사례: 아래 반구 진입, 구·캡슐 안에서 시작, 접선, 끝이 경계에 정확히 닿음(time 1), 상자
// 모서리, 구·캡슐의 길이 0 선분.
TEST(VolumeShape_SegmentEntryBoundaryCases) {
    auto capsule = VolumeShape::TryCapsule(Vec3d(0, 0, 0), Quatd::Identity(), 10.0, 30.0);
    REQUIRE(capsule);
    // 아래 반구 바닥: z −100 → 0, z −30에서 0.7.
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(0, 0, -100), Vec3d(0, 0, 0)), 0.7));
    // 아래 반구 높이(z −26)에서 옆으로: 단면 반지름 8 → x −8, x −50 → 50에서 0.42.
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(-50, 0, -26), Vec3d(50, 0, -26)), 0.42));
    // 안(반구 안 포함)에서 시작하면 0.
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(0, 0, 25), Vec3d(100, 0, 25)), 0.0));
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(3, 0, -5), Vec3d(3, 0, -500)), 0.0));
    // 끝이 위 반구 꼭대기(z 30)에 정확히 닿으면 time 1.
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(0, 0, 130), Vec3d(0, 0, 30)), 1.0));
    // 길이 0: 반구 안이면 0, 밖이면 빗나감.
    CHECK(EntersAt(TrySegmentEntry(capsule.Value(), Vec3d(0, 0, 28), Vec3d(0, 0, 28)), 0.0));
    CHECK(Misses(TrySegmentEntry(capsule.Value(), Vec3d(9, 0, 28), Vec3d(9, 0, 28))));

    auto sphere = VolumeShape::TrySphere(Vec3d(100, 0, 0), 10.0);
    REQUIRE(sphere);
    // 안에서 시작하면 0, 접선(y 10)은 x 100에서 닿는다(0.5).
    CHECK(EntersAt(TrySegmentEntry(sphere.Value(), Vec3d(95, 0, 0), Vec3d(300, 0, 0)), 0.0));
    CHECK(EntersAt(TrySegmentEntry(sphere.Value(), Vec3d(0, 10, 0), Vec3d(200, 10, 0)), 0.5));
    // 끝이 표면 x 90에 정확히 닿으면 time 1.
    CHECK(EntersAt(TrySegmentEntry(sphere.Value(), Vec3d(0, 0, 0), Vec3d(90, 0, 0)), 1.0));
    // 길이 0: 안이면 0, 밖이면 빗나감.
    CHECK(EntersAt(TrySegmentEntry(sphere.Value(), Vec3d(105, 0, 0), Vec3d(105, 0, 0)), 0.0));
    CHECK(Misses(TrySegmentEntry(sphere.Value(), Vec3d(111, 0, 0), Vec3d(111, 0, 0))));

    // 상자 모서리(x 10, y 20)를 대각선으로 지나면 모서리에서 닿는다: (0, 10) → (20, 30)의 0.5.
    auto box = VolumeShape::TryBox(Vec3d(0, 0, 0), Quatd::Identity(), Vec3d(10, 20, 30));
    REQUIRE(box);
    CHECK(EntersAt(TrySegmentEntry(box.Value(), Vec3d(20, 30, 0), Vec3d(0, 10, 0)), 0.5));
    // 모서리를 바로 비껴가면 빗나감.
    CHECK(Misses(TrySegmentEntry(box.Value(), Vec3d(21, 30, 0), Vec3d(11, 40, 0))));
}

TEST(VolumeShape_SegmentEntryErrors) {
    auto box = VolumeShape::TryBox(Vec3d(0, 0, 0), Quatd::Identity(), Vec3d(1, 1, 1));
    REQUIRE(box);
    const double notANumber = nan("");
    auto badEnd = TrySegmentEntry(box.Value(), Vec3d(0, 0, 5), Vec3d(0, 0, notANumber));
    CHECK(!badEnd && badEnd.Error() == ErrorCode::InvalidArgument);
    auto badStart = TrySegmentEntry(box.Value(), Vec3d(notANumber, 0, 5), Vec3d(0, 0, 0));
    CHECK(!badStart && badStart.Error() == ErrorCode::InvalidArgument);
    VolumeShape broken = box.Value();
    broken.boxHalfExtent.x = -1.0;
    auto badShape = TrySegmentEntry(broken, Vec3d(0, 0, 5), Vec3d(0, 0, 0));
    CHECK(!badShape && badShape.Error() == ErrorCode::InvalidArgument);
}

} // namespace volume_shape_tests_file
