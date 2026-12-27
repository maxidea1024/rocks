#include <AnimationRuntime/SyncMarkerCoordinate.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AB5 시험이다(Docs/Design/AnimationRuntime 8.5, 8.6절): 마커 좌표.
namespace rocks::test {
namespace sync_marker_coordinate_tests_file {

constexpr double Tolerance = 1.0e-12;

template <usize Count>
SyncMarkerTimes Times(const double (&seconds)[Count], double playLength, bool loop) noexcept {
    SyncMarkerTimes times;
    times.seconds = Span<const double>(seconds, Count);
    times.playLength = playLength;
    times.loop = loop;
    return times;
}

// 반복: 마지막 마커와 다음 바퀴의 첫 마커 사이가 한 구간이다.
TEST(SyncMarkerCoordinate_Loop) {
    const double seconds[] = {0.25, 0.75, 1.0};
    const SyncMarkerTimes times = Times(seconds, 1.5, true);
    CHECK(SyncMarkerCoordinate(times, 0.25) == 0.0 && SyncMarkerCoordinate(times, 0.5) == 0.5 &&
          SyncMarkerCoordinate(times, 1.0) == 2.0);
    // 구간은 1.0에서 1.75까지다.
    CHECK(Near(SyncMarkerCoordinate(times, 1.375), 2.5, Tolerance));
    CHECK(Near(SyncMarkerCoordinate(times, 0.0), -1.0 / 3.0, Tolerance) &&
          Near(SyncMarkerCoordinate(times, 1.5), 3.0 - 1.0 / 3.0, Tolerance));

    // 바퀴를 풀어 낸다.
    CHECK(Near(SyncMarkerSeconds(times, 2.5), 1.375, Tolerance) &&
          Near(SyncMarkerSeconds(times, 3.0), 1.75, Tolerance) &&
          Near(SyncMarkerSeconds(times, 6.5), 3.5, Tolerance));
    CHECK(Near(SyncMarkerSeconds(times, -0.5), -0.125, Tolerance) &&
          Near(SyncMarkerSeconds(times, -3.0), -1.25, Tolerance));
}

// 반복하지 않으면 클립의 처음과 끝도 경계이고, 그 밖은 자른다.
TEST(SyncMarkerCoordinate_Once) {
    const double seconds[] = {0.25, 0.75};
    const SyncMarkerTimes times = Times(seconds, 1.0, false);
    CHECK(SyncMarkerCoordinate(times, 0.0) == -1.0 && SyncMarkerCoordinate(times, 0.125) == -0.5 &&
          SyncMarkerCoordinate(times, 0.875) == 1.5 && SyncMarkerCoordinate(times, 1.0) == 2.0);
    CHECK(SyncMarkerSeconds(times, -1.0) == 0.0 && SyncMarkerSeconds(times, -7.0) == 0.0 &&
          SyncMarkerSeconds(times, -0.5) == 0.125 && SyncMarkerSeconds(times, 1.5) == 0.875 &&
          SyncMarkerSeconds(times, 2.0) == 1.0 && SyncMarkerSeconds(times, 9.0) == 1.0);

    // 클립의 처음과 끝에 놓인 마커다.
    const double edges[] = {0.0, 1.0};
    const SyncMarkerTimes ends = Times(edges, 1.0, false);
    CHECK(SyncMarkerCoordinate(ends, 0.0) == 0.0 && SyncMarkerCoordinate(ends, 1.0) == 1.0);
    CHECK(SyncMarkerSeconds(ends, -0.5) == 0.0 && SyncMarkerSeconds(ends, 1.5) == 1.0);
}

// 마커 하나, 같은 시간의 두 마커, 왕복.
TEST(SyncMarkerCoordinate_RoundTrip) {
    const double one[] = {0.3};
    const double same[] = {0.0, 0.5, 0.5, 0.8};
    const double edges[] = {0.0, 1.0};
    for (const bool loop : {true, false}) {
        for (const SyncMarkerTimes& times :
             {Times(one, 1.0, loop), Times(same, 1.0, loop), Times(edges, 1.0, loop)}) {
            double last = -2.0;
            for (uint32 step = 0; step <= 1000; ++step) {
                const double seconds = static_cast<double>(step) / 1000.0;
                const double coordinate = SyncMarkerCoordinate(times, seconds);
                CHECK(coordinate >= last);
                CHECK(Near(SyncMarkerSeconds(times, coordinate), seconds, Tolerance));
                last = coordinate;
            }
        }
    }

    // 한 바퀴는 마커 수만큼이다.
    const SyncMarkerTimes loop = Times(one, 1.0, true);
    CHECK(Near(SyncMarkerCoordinate(loop, 1.0) - SyncMarkerCoordinate(loop, 0.0), 1.0, Tolerance));
}

} // namespace sync_marker_coordinate_tests_file
} // namespace rocks::test
