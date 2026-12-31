// 목표의 규칙이 재고 견주는 계산의 시험이다(Docs/Design/MotionWarping 2.4, 4.7절).
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/MotionWarpRuleOutcome.h>
#include <MotionWarping/MotionWarpThreshold.h>
#include <TestSupport/Test.h>

#include <math.h>

using namespace rocks;

namespace motion_warp_threshold_tests_file {

constexpr double Tolerance = 1.0e-9;

bool Measures(MotionWarpMeasure measure, const MotionWarpViewpoint& from, const Vec3d& to,
              double expected) noexcept {
    const Optional<double> measured = MeasureMotionWarp(measure, from, to);
    return measured && math::Abs(*measured - expected) < Tolerance;
}

MotionWarpThreshold Threshold(MotionWarpMeasure measure, MotionWarpComparison comparison,
                              double value, double margin = 0.0) noexcept {
    MotionWarpThreshold threshold;
    threshold.measure = measure;
    threshold.comparison = comparison;
    threshold.value = value;
    threshold.margin = margin;
    return threshold;
}

TEST(MotionWarpThreshold_Measures) {
    MotionWarpViewpoint from;
    from.location = Vec3d(10.0, 20.0, 30.0);
    const Vec3d offset(3.0, 4.0, -12.0);
    const Vec3d to = from.location + offset;
    CHECK(Measures(MotionWarpMeasure::Distance, from, to, 13.0));
    CHECK(Measures(MotionWarpMeasure::HorizontalDistance, from, to, 5.0));
    CHECK(Measures(MotionWarpMeasure::Height, from, to, 12.0));
    CHECK(Measures(MotionWarpMeasure::Height, from, from.location - offset, 12.0));
    CHECK(Measures(MotionWarpMeasure::Angle, from, to, math::RadiansToDegrees(acos(3.0 / 13.0))));
    CHECK(Measures(MotionWarpMeasure::HorizontalAngle, from, to,
                   math::RadiansToDegrees(acos(3.0 / 5.0))));

    // 위의 방향이 기울면 그 방향으로 잰다.
    from.up = Vec3d(0.0, 1.0, 0.0);
    CHECK(Measures(MotionWarpMeasure::Height, from, to, 4.0));
    CHECK(Measures(MotionWarpMeasure::HorizontalDistance, from, to, sqrt(9.0 + 144.0)));
    CHECK(Measures(MotionWarpMeasure::HorizontalAngle, from, to,
                   math::RadiansToDegrees(atan2(12.0, 3.0))));
}

// 정면과 정반대에서도 유한하고, 아주 작은 각도 0으로 뭉개지지 않는다.
TEST(MotionWarpThreshold_Angles) {
    const MotionWarpViewpoint from;
    for (const MotionWarpMeasure measure :
         {MotionWarpMeasure::Angle, MotionWarpMeasure::HorizontalAngle}) {
        CHECK(Measures(measure, from, Vec3d(100.0, 0.0, 0.0), 0.0));
        CHECK(Measures(measure, from, Vec3d(-100.0, 0.0, 0.0), 180.0));
        CHECK(Measures(measure, from, Vec3d(0.0, 50.0, 0.0), 90.0));
        CHECK(Measures(measure, from, Vec3d(0.0, -50.0, 0.0), 90.0));
        const Optional<double> small = MeasureMotionWarp(measure, from, Vec3d(1.0e6, 0.001, 0.0));
        CHECK(small && math::Abs(*small - math::RadiansToDegrees(1.0e-9)) < 1.0e-15);
    }
}

// 1cm보다 가깝거나 바로 위이면 방향이 없다. 그때는 어느 쪽 비교도 맞지 않는다.
TEST(MotionWarpThreshold_NoDirection) {
    MotionWarpViewpoint from;
    CHECK(!MeasureMotionWarp(MotionWarpMeasure::Angle, from, Vec3d()));
    CHECK(!MeasureMotionWarp(MotionWarpMeasure::Angle, from, Vec3d(0.0, 0.99, 0.0)));
    CHECK(MeasureMotionWarp(MotionWarpMeasure::Angle, from, Vec3d(0.0, 1.0, 0.0)));
    const Vec3d above(0.5, 0.0, 200.0);
    CHECK(MeasureMotionWarp(MotionWarpMeasure::Angle, from, above));
    CHECK(!MeasureMotionWarp(MotionWarpMeasure::HorizontalAngle, from, above));
    for (const MotionWarpComparison comparison :
         {MotionWarpComparison::Less, MotionWarpComparison::Greater}) {
        for (const bool wasMet : {false, true}) {
            CHECK(!MeetsMotionWarpThreshold(
                Threshold(MotionWarpMeasure::HorizontalAngle, comparison, 90.0), from, above,
                wasMet));
        }
    }

    // 앞 방향이 바로 위다.
    from.forward = from.up;
    CHECK(!MeasureMotionWarp(MotionWarpMeasure::HorizontalAngle, from, Vec3d(100.0, 0.0, 0.0)));
    CHECK(Measures(MotionWarpMeasure::Angle, from, Vec3d(100.0, 0.0, 0.0), 90.0));
}

// 같으면 맞지 않는다. 맞은 뒤에는 margin만큼 되돌아가야 풀린다.
TEST(MotionWarpThreshold_Margins) {
    struct Case {
        MotionWarpComparison comparison;
        double margin;
        double distance;
        bool wasMet;
        bool expected;
    };

    constexpr auto Greater = MotionWarpComparison::Greater;
    constexpr auto Less = MotionWarpComparison::Less;
    const Case cases[] = {
        {Greater, 0.0, 300.0, false, false}, {Greater, 0.0, 300.5, false, true},
        {Greater, 0.0, 300.0, true, false},  {Greater, 20.0, 290.0, false, false},
        {Greater, 20.0, 290.0, true, true},  {Greater, 20.0, 280.0, true, false},
        {Greater, 20.0, 300.5, false, true}, {Less, 0.0, 300.0, false, false},
        {Less, 0.0, 299.5, false, true},     {Less, 20.0, 310.0, false, false},
        {Less, 20.0, 310.0, true, true},     {Less, 20.0, 320.0, true, false},
        {Less, 20.0, 299.5, false, true},
    };
    const MotionWarpViewpoint from;
    for (const Case& test : cases) {
        const MotionWarpThreshold threshold =
            Threshold(MotionWarpMeasure::Distance, test.comparison, 300.0, test.margin);
        CHECK(IsUsableMotionWarpThreshold(threshold));
        CHECK(MeetsMotionWarpThreshold(threshold, from, Vec3d(0.0, test.distance, 0.0),
                                       test.wasMet) == test.expected);
    }
}

TEST(MotionWarpThreshold_Usable) {
    struct Case {
        MotionWarpMeasure measure;
        MotionWarpComparison comparison;
        double value;
        double margin;
        bool expected;
    };

    constexpr auto Greater = MotionWarpComparison::Greater;
    constexpr auto Less = MotionWarpComparison::Less;
    constexpr auto Distance = MotionWarpMeasure::Distance;
    constexpr auto Angle = MotionWarpMeasure::Angle;
    constexpr auto Horizontal = MotionWarpMeasure::HorizontalAngle;
    const Case cases[] = {
        {Distance, Greater, 0.0, 0.0, true},    {Distance, Greater, -1.0, 0.0, false},
        {Distance, Greater, NAN, 0.0, false},   {Distance, Less, INFINITY, 0.0, false},
        {Distance, Greater, 10.0, -1.0, false}, {Distance, Greater, 10.0, NAN, false},
        {Distance, Greater, 10.0, 9.0, true},   {Distance, Greater, 10.0, 10.0, false},
        {Distance, Less, 10.0, 1000.0, true},   {Distance, Greater, 500.0, 0.0, true},
        {Angle, Greater, 180.0, 0.0, true},     {Angle, Greater, 180.5, 0.0, false},
        {Horizontal, Less, 180.5, 0.0, false},  {Angle, Less, 170.0, 9.0, true},
        {Horizontal, Less, 170.0, 10.0, false},
    };
    for (const Case& test : cases) {
        CHECK(IsUsableMotionWarpThreshold(Threshold(test.measure, test.comparison, test.value,
                                                    test.margin)) == test.expected);
    }
}

TEST(MotionWarpRuleOutcome_StricterModeWins) {
    using Mode = MotionWarpTargetMode;
    constexpr Mode modes[] = {Mode::Warp, Mode::KeepAnimation, Mode::Hold};
    for (uint32 left = 0; left < 3; ++left) {
        for (uint32 right = 0; right < 3; ++right) {
            CHECK(StricterMotionWarpMode(modes[left], modes[right]) ==
                  modes[math::Max(left, right)]);
        }
    }

    MotionWarpRuleOutcome outcome;
    CHECK(!outcome.stopsFollowing && !outcome.disablesWindows && outcome.mode == Mode::Warp);
    outcome.Add(MotionWarpRuleEffect::Hold);
    outcome.Add(MotionWarpRuleEffect::KeepAnimation);
    CHECK(outcome.mode == Mode::Hold && !outcome.stopsFollowing && !outcome.disablesWindows);
    outcome.Add(MotionWarpRuleEffect::StopFollowing);
    CHECK(outcome.stopsFollowing && !outcome.disablesWindows);
    outcome.Add(MotionWarpRuleEffect::DisableWindow);
    CHECK(outcome.disablesWindows);
}

} // namespace motion_warp_threshold_tests_file
