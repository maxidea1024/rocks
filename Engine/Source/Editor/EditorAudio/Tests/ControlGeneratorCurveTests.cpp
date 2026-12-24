#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ControlGeneratorCurve.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 생성기 곡선 시험이다(Docs/Design/AudioSystem 3.60c.5절): 점이 엔진 값과 같고, 멈춘 설정과 잘못된
// 설정, 난수 모양의 고정을 본다.
namespace control_generator_curve_tests_file {

using namespace rocks;
using editor::BuildControlCurve;
using editor::ControlCurvePartPoints;

constexpr double Tolerance = 1e-6;
constexpr uint64 Seed = 3640;

using Points = Array<ui::ChartPoint>;

bool Near(double left, double right) noexcept {
    return math::Abs(left - right) < Tolerance;
}

bool Ascends(const Points& points) noexcept {
    for (usize at = 1; at < points.Size(); ++at) {
        if (!(points[at].x > points[at - 1].x)) {
            return false;
        }
    }

    return !points.IsEmpty() && points[0].x == 0.0;
}

bool SameValues(const Points& left, const Points& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize at = 0; same && at < left.Size(); ++at) {
        same = left[at].x == right[at].x && left[at].y == right[at].y;
    }

    return same;
}

// seconds초 동안 평평한 선인지다.
bool IsFlat(const Points& points, double seconds, double value) noexcept {
    return points.Size() == 2 && points[0].x == 0.0 && points[0].y == value &&
           Near(points[1].x, seconds) && points[1].y == value;
}

TEST(EditorAudio_ControlCurveLfoMatchesEngine) {
    SystemAllocator allocator;
    Points points(allocator);
    constexpr double Frequency = 4.0;
    constexpr double Step = 1.0 / (Frequency * static_cast<double>(ControlCurvePartPoints));
    const auto last = static_cast<uint32>(audio::ControlLfoShape::RandomSampleHold);
    for (uint32 shape = 0; shape <= last; ++shape) {
        for (const bool looping : {true, false}) {
            const audio::ControlLfoSettings settings{.shape =
                                                         static_cast<audio::ControlLfoShape>(shape),
                                                     .amplitude = 0.75f,
                                                     .frequency = static_cast<float>(Frequency),
                                                     .offset = 0.5f,
                                                     .phase = 0.25f,
                                                     .looping = looping};
            REQUIRE(BuildControlCurve(settings, Seed, false, points));
            REQUIRE(points.Size() == 2 * ControlCurvePartPoints + 1 && Ascends(points));
            CHECK(Near(points[points.Size() - 1].x, 2.0 / Frequency));
            audio::ControlLfoState state;
            audio::ResetControlLfo(state, Seed);
            bool same = true;
            for (usize at = 0; same && at + 1 < points.Size(); ++at) {
                same = Near(points[at].x, Step * static_cast<double>(at)) &&
                       points[at].y ==
                           static_cast<double>(audio::StepControlLfo(settings, state, Step));
            }

            CHECK(same);
        }
    }
}

TEST(EditorAudio_ControlCurveLfoSineValues) {
    SystemAllocator allocator;
    Points points(allocator);
    const audio::ControlLfoSettings settings{.shape = audio::ControlLfoShape::Sine,
                                             .amplitude = 0.75f,
                                             .frequency = 2.0f,
                                             .offset = 0.5f,
                                             .phase = 0.25f};
    REQUIRE(BuildControlCurve(settings, Seed, false, points));
    // 0에서 1 사이의 사인파에 amplitude를 곱하고 offset을 더한다. 위상 0.25가 꼭대기다.
    CHECK(Near(points[0].y, 1.25));
    CHECK(Near(points[ControlCurvePartPoints / 4].y, 0.875));
    CHECK(Near(points[ControlCurvePartPoints / 2].y, 0.5));
    CHECK(Near(points[ControlCurvePartPoints].y, 1.25));
    // 끝은 앞 값을 잇는다.
    CHECK(points[points.Size() - 1].y == points[points.Size() - 2].y);
}

TEST(EditorAudio_ControlCurveLfoStopped) {
    SystemAllocator allocator;
    Points points(allocator);
    audio::ControlLfoSettings settings{.amplitude = 0.5f, .frequency = 0.0f};
    REQUIRE(BuildControlCurve(settings, Seed, false, points));
    CHECK(IsFlat(points, 1.0, 1.0));

    settings.frequency = 0.5f;
    REQUIRE(BuildControlCurve(settings, Seed, true, points));
    CHECK(IsFlat(points, 4.0, 1.0));

    // 한 번만 도는 LFO는 두 번째 주기에서 마지막 값에 머문다.
    settings.looping = false;
    settings.shape = audio::ControlLfoShape::UpSaw;
    REQUIRE(BuildControlCurve(settings, Seed, false, points));
    const usize size = points.Size();
    CHECK(points[size - 1].y == points[size - 2].y && points[size - 1].y > 0.49);
    CHECK(points[ControlCurvePartPoints + 2].y == points[size - 1].y);
}

TEST(EditorAudio_ControlCurveRandomIsFixed) {
    SystemAllocator allocator;
    Points first(allocator);
    Points second(allocator);
    const audio::ControlLfoSettings settings{.shape = audio::ControlLfoShape::RandomSampleHold};
    REQUIRE(BuildControlCurve(settings, Seed, false, first) &&
            BuildControlCurve(settings, Seed, false, second));
    CHECK(SameValues(first, second));
    // 모듈레이터마다 값이 다르다.
    REQUIRE(BuildControlCurve(settings, Seed + 1, false, second));
    CHECK(!SameValues(first, second));
    // 주기마다 값 하나다.
    CHECK(first[1].y == first[ControlCurvePartPoints / 2].y);
    CHECK(first[1].y != first[ControlCurvePartPoints + ControlCurvePartPoints / 2].y);
}

TEST(EditorAudio_ControlCurveAdShape) {
    SystemAllocator allocator;
    Points points(allocator);
    audio::ControlAdSettings settings{.attackSeconds = 0.5f,
                                      .decaySeconds = 1.0f,
                                      .attackCurve = 2.0f,
                                      .decayCurve = 0.5f,
                                      .looping = false};
    REQUIRE(BuildControlCurve(settings, false, points));
    REQUIRE(points.Size() == 2 * ControlCurvePartPoints + 1 && Ascends(points));
    CHECK(points[0].y == 0.0);
    CHECK(Near(points[ControlCurvePartPoints / 2].x, 0.25) &&
          Near(points[ControlCurvePartPoints / 2].y, 0.25));
    CHECK(Near(points[ControlCurvePartPoints].x, 0.5) && points[ControlCurvePartPoints].y == 1.0);
    // 끝나면 0이다.
    CHECK(Near(points[points.Size() - 1].x, 1.5) && points[points.Size() - 1].y == 0.0);

    // 반복하면 두 번 그리고, 끝에서 다음 주기의 첫 값으로 뛰지 않는다.
    settings.looping = true;
    settings.attackSeconds = 0.0f;
    REQUIRE(BuildControlCurve(settings, false, points));
    REQUIRE(points.Size() == 2 * ControlCurvePartPoints + 1 && Ascends(points));
    CHECK(points[0].y == 1.0 && points[ControlCurvePartPoints].y == 1.0);
    CHECK(Near(points[points.Size() - 1].x, 2.0) &&
          points[points.Size() - 1].y == points[points.Size() - 2].y);
    REQUIRE(BuildControlCurve(settings, true, points));
    CHECK(IsFlat(points, 2.0, 1.0));

    // 길이가 없으면 바로 끝난다.
    settings.looping = false;
    settings.decaySeconds = 0.0f;
    REQUIRE(BuildControlCurve(settings, false, points));
    CHECK(IsFlat(points, 0.1, 0.0));
}

TEST(EditorAudio_ControlCurveRejectsInvalidSettings) {
    SystemAllocator allocator;
    Points points(allocator);
    REQUIRE(BuildControlCurve(audio::ControlLfoSettings{}, Seed, false, points));
    CHECK(BuildControlCurve(audio::ControlLfoSettings{.frequency = 21.0f}, Seed, false, points)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(points.IsEmpty());
    CHECK(BuildControlCurve(
              audio::ControlLfoSettings{.offset = platform::PlatformMath::QuietNaN<float>()}, Seed,
              true, points)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(BuildControlCurve(audio::ControlAdSettings{}, false, points));
    CHECK(
        BuildControlCurve(audio::ControlAdSettings{.decaySeconds = 0.0f}, false, points).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(points.IsEmpty());
}

} // namespace control_generator_curve_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
