#include <AnimationRuntime/SyncMarkerPattern.h>
#include <AnimationRuntime/SyncMarkerPlace.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AG6 시험이다(Docs/Design/AnimationRuntime 8.5, 8.6절): 마커 좌표로 자리 찾기와 순서 비교.
namespace rocks::test {
namespace sync_marker_pattern_tests_file {

constexpr double Tolerance = 1.0e-12;
constexpr double StepSeconds[] = {0.25, 0.75, 1.25, 1.75};

// 2초 클립에 마커 넷을 고르게 놓는다.
SyncMarkerTimes StepTimes(bool loop) noexcept {
    SyncMarkerTimes times;
    times.seconds = StepSeconds;
    times.playLength = 2.0;
    times.loop = loop;
    return times;
}

bool PlaceIs(const SyncMarkerPlace& place, double seconds, double laps,
             double coordinate) noexcept {
    return Near(place.seconds, seconds, Tolerance) && place.laps == laps &&
           Near(place.coordinate, coordinate, Tolerance);
}

TEST(SyncMarkerPlace_Place) {
    CHECK(PlaceIs(PlaceSyncMarker(StepTimes(true), 0.5), 0.5, 0.0, 0.5));
    CHECK(PlaceIs(PlaceSyncMarker(StepTimes(true), 4.0), 0.25, 1.0, 0.0));
    CHECK(PlaceIs(PlaceSyncMarker(StepTimes(true), -1.0), 1.75, -1.0, 3.0));

    // 반복이 아니면 시간만 자르고 넘은 좌표는 남긴다.
    CHECK(PlaceIs(PlaceSyncMarker(StepTimes(false), 6.0), 2.0, 0.0, 6.0));
    CHECK(PlaceIs(PlaceSyncMarker(StepTimes(false), -3.0), 0.0, 0.0, -3.0));
}

// 몇 바퀴를 돌아도 마커의 시간과 정확히 같다.
TEST(SyncMarkerPlace_IsExactOnAMarker) {
    constexpr double Seconds[] = {0.1, 0.7};
    constexpr double PlayLength = 1.1;
    SyncMarkerTimes times;
    times.seconds = Seconds;
    times.playLength = PlayLength;
    times.loop = true;
    for (int32 lap = -8; lap <= 8; ++lap) {
        for (int32 marker = 0; marker < 2; ++marker) {
            const SyncMarkerPlace place =
                PlaceSyncMarker(times, static_cast<double>(lap * 2 + marker));
            CHECK(place.seconds == Seconds[marker] && place.laps == static_cast<double>(lap) &&
                  place.coordinate == static_cast<double>(marker));
        }
    }
}

TEST(SyncMarkerPlace_Nearest) {
    const SyncMarkerTimes loop = StepTimes(true);
    CHECK(PlaceIs(FindNearestSyncMarker(loop, 2, 0.0, 1.0), 1.25, 0.0, 2.0));
    CHECK(PlaceIs(FindNearestSyncMarker(loop, 2, 100.0, 1.0), 1.25, 0.0, 2.0));
    // 1.9초에서는 다음 바퀴의 0.25초가 1.25초보다 가깝다.
    CHECK(PlaceIs(FindNearestSyncMarker(loop, 2, 0.0, 1.9), 0.25, 0.0, 0.0));
    // 거리가 같으면 앞의 것이다.
    CHECK(PlaceIs(FindNearestSyncMarker(loop, 2, 0.0, 0.75), 0.25, 0.0, 0.0));
    // 순서의 길이가 마커 수와 같으면 자리는 하나다.
    CHECK(PlaceIs(FindNearestSyncMarker(loop, 4, 1.0, 1.75), 0.75, 0.0, 1.0));

    // 반복이 아니면 이음매를 넘지 않는다. 첫 마커의 앞도 한 구간이다.
    const SyncMarkerTimes once = StepTimes(false);
    CHECK(PlaceIs(FindNearestSyncMarker(once, 2, 0.0, 1.5), 1.25, 0.0, 2.0));
    // 끝도 마지막 마커 다음의 지점이다.
    CHECK(PlaceIs(FindNearestSyncMarker(once, 2, 0.0, 1.9), 2.0, 0.0, 4.0));
    CHECK(PlaceIs(FindNearestSyncMarker(once, 2, 1.5, 0.0), 0.125, 0.0, -0.5));
}

struct PatternScene {
    PatternScene() noexcept
        : failing(allocator), pool(allocator), markers(allocator), names(failing),
          seconds(failing) {
        isReady = pool.Initialize(NamePoolConfig{}).IsOk();
    }

    Name N(StringView text) noexcept {
        auto name = pool.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool Add(StringView name, float time) noexcept {
        ClipSyncMarker marker;
        marker.name = N(name);
        marker.time = time;
        return markers.TryPushBack(marker).IsOk();
    }

    Result<void> Append(Span<const Name> common) noexcept {
        return AppendSyncMarkers(markers.View(), 1.0, common, names, seconds);
    }

    SystemAllocator allocator;
    NFailAllocator failing;
    NamePool pool;
    Array<ClipSyncMarker> markers;
    Array<Name> names;
    Array<double> seconds;
    bool isReady = false;
};

TEST(SyncMarkerPattern_Append) {
    PatternScene scene;
    REQUIRE(scene.isReady && scene.Add("L", 0.25f) && scene.Add("X", 0.5f) &&
            scene.Add("R", 0.75f));
    const Name common[] = {scene.N("L"), scene.N("R")};
    REQUIRE(scene.Append(common));
    REQUIRE(scene.names.Size() == 2 && scene.seconds.Size() == 2);
    CHECK(scene.names[0] == common[0] && scene.names[1] == common[1]);
    CHECK(scene.seconds[0] == 0.25 && scene.seconds[1] == 0.75);

    // 빈 목록이면 모두 더한다. 앞에 있던 것은 그대로다.
    REQUIRE(scene.Append(Span<const Name>()));
    REQUIRE(scene.names.Size() == 5 && scene.seconds.Size() == 5);
    CHECK(scene.names[1] == common[1] && scene.names[2] == common[0] &&
          scene.names[3] == scene.N("X") && scene.seconds[3] == 0.5);
}

TEST(SyncMarkerPattern_AppendMerges) {
    // 사이의 이름을 거르면 이웃이 된다.
    PatternScene filtered;
    REQUIRE(filtered.isReady && filtered.Add("L", 0.5f) && filtered.Add("X", 0.50003f) &&
            filtered.Add("L", 0.50005f) && filtered.Add("L", 0.6f));
    const Name left[] = {filtered.N("L")};
    REQUIRE(filtered.Append(left));
    CHECK(filtered.names.Size() == 2 && filtered.seconds.Size() == 2 && filtered.seconds[0] == 0.5);

    // 앞에 있던 이름과는 합치지 않는다. 두 번째 목록의 첫 마커는 앞 목록의 마지막과 시간이 가깝다.
    filtered.markers.Clear();
    REQUIRE(filtered.Add("L", 0.6f) && filtered.Append(left));
    CHECK(filtered.names.Size() == 3);

    // 처음과 끝의 같은 이름은 하나다.
    PatternScene ends;
    REQUIRE(ends.isReady && ends.Add("L", 0.0f) && ends.Add("R", 0.5f) && ends.Add("L", 1.0f));
    REQUIRE(ends.Append(Span<const Name>()));
    CHECK(ends.names.Size() == 2 && ends.seconds.Size() == 2 && ends.names.Last() == ends.N("R"));

    PatternScene failed;
    REQUIRE(failed.isReady && failed.Add("L", 0.5f));
    failed.failing.FailOnAttempt(1);
    CHECK(!failed.Append(Span<const Name>()));
    failed.failing.DisableFailure();
}

TEST(SyncMarkerPattern_Period) {
    PatternScene scene;
    REQUIRE(scene.isReady);
    const Name l = scene.N("L");
    const Name r = scene.N("R");
    const Name twice[] = {l, r, l, r};
    const Name same[] = {l, l, l};
    const Name odd[] = {l, r, l};
    const Name pair[] = {l, l, r, l, l, r};
    CHECK(FindSyncMarkerPeriod(twice) == 2 && FindSyncMarkerPeriod(same) == 1);
    CHECK(FindSyncMarkerPeriod(odd) == 3 && FindSyncMarkerPeriod(pair) == 3);
    CHECK(FindSyncMarkerPeriod(Span<const Name>()) == 0);
}

TEST(SyncMarkerPattern_Phase) {
    PatternScene scene;
    REQUIRE(scene.isReady);
    const Name l = scene.N("L");
    const Name r = scene.N("R");
    const Name x = scene.N("X");
    const Name common[] = {l, r};
    const Name shifted[] = {r, l, r, l};
    const Name odd[] = {l, r, l};
    const Name same[] = {l, l};
    const Name other[] = {l, x};
    CHECK(FindSyncMarkerPhase(common, common).ValueOr(9) == 0);
    CHECK(FindSyncMarkerPhase(common, shifted).ValueOr(9) == 1);
    CHECK(!FindSyncMarkerPhase(common, odd) && !FindSyncMarkerPhase(common, same) &&
          !FindSyncMarkerPhase(common, other));
    CHECK(!FindSyncMarkerPhase(common, Span<const Name>()));
}

// 반복하지 않는 줄에서 순서가 맞는 부분만 찾는다.
TEST(SyncMarkerPattern_Run) {
    PatternScene scene;
    REQUIRE(scene.isReady);
    const Name l = scene.N("L");
    const Name r = scene.N("R");
    const Name x = scene.N("X");
    const auto runIs = [](const SyncMarkerRun& run, uint32 first, uint32 count,
                          uint32 phase) noexcept {
        return run.first == first && run.count == count && run.phase == phase;
    };
    const Name common[] = {l, r};
    const Name odd[] = {r, l, r, l, r};
    for (uint32 edge = 0; edge < 4; ++edge) {
        CHECK(runIs(FindSyncMarkerRun(common, odd, edge), 0, 5, 1));
    }

    // L 둘이 이어진 자리에서 끊긴다.
    const Name broken[] = {l, r, l, l, r};
    CHECK(runIs(FindSyncMarkerRun(common, broken, 0), 0, 3, 0));
    CHECK(runIs(FindSyncMarkerRun(common, broken, 1), 0, 3, 0));
    CHECK(FindSyncMarkerRun(common, broken, 2).count == 0);
    CHECK(runIs(FindSyncMarkerRun(common, broken, 3), 3, 2, 0));

    // 같은 이름이 두 번 나오는 순서에서는 더 길게 맞는 자리를 고른다.
    const Name twice[] = {l, r, l, x};
    const Name tail[] = {r, l, x, l, r};
    CHECK(runIs(FindSyncMarkerRun(twice, tail, 0), 0, 5, 1));
    CHECK(runIs(FindSyncMarkerRun(twice, tail, 3), 0, 5, 1));
    const Name single[] = {l};
    const Name same[] = {l, l, l};
    CHECK(runIs(FindSyncMarkerRun(single, same, 1), 0, 3, 0));
}

} // namespace sync_marker_pattern_tests_file
} // namespace rocks::test
