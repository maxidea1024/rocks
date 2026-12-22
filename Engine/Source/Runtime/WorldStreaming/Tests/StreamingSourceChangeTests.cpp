#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>
#include <WorldStreaming/StreamingSourceChange.h>

// 판정을 건너뛰어도 되는지 보는 시험이다(Docs/Design/WorldStreaming 4.4.2절 2·5.5절 WS5): 위치·회전
// 문턱의 안과 밖, 문턱 안에서 조금씩 쌓인 이동, 값 하나마다 다름, 쓸 수 없는 소스.
using namespace rocks;

namespace streaming_source_change_tests_file {

namespace {

struct Pair {
    Pair() noexcept : used(allocator), now(allocator) {
    }

    bool Matches() noexcept {
        return MatchesStreamingSources(Span<const StreamingSource>(&used, 1),
                                       Span<const StreamingSource>(&now, 1));
    }

    SystemAllocator allocator;
    StreamingSource used;
    StreamingSource now;
};

Quatd Turned(double pitch, double yaw, double roll) noexcept {
    return Rotator<double>(pitch, yaw, roll).ToQuaternion();
}

} // namespace

// 거리 문턱까지는 같고 넘으면 다르다. 비교는 마지막으로 고른 자리와 하므로 조금씩 움직여도 쌓인다.
TEST(StreamingSourceChange_MoveThreshold) {
    Pair f;
    CHECK(f.Matches());
    f.now.location = Vec3d(StreamingSourceMoveThreshold, 0.0, 0.0);
    CHECK(f.Matches());
    f.now.location = Vec3d(StreamingSourceMoveThreshold + 1.0, 0.0, 0.0);
    CHECK(!f.Matches());
    f.now.location = Vec3d(300.0, 300.0, 0.0);
    CHECK(!f.Matches());
    uint32 steps = 0;
    for (f.now.location = Vec3d{}; f.Matches() && steps < 100; ++steps) {
        f.now.location.z += 50.0;
    }

    CHECK(steps == 9);
}

// 회전 문턱은 세 각 차이의 합이고 180도를 넘어가도 짧은 쪽으로 잰다.
TEST(StreamingSourceChange_TurnThreshold) {
    const struct {
        double pitch;
        double yaw;
        double roll;
        bool same;
    } turns[] = {{0.0, 9.9, 0.0, true},  {0.0, 10.5, 0.0, false}, {4.0, 4.0, 1.0, true},
                 {4.0, 4.0, 4.0, false}, {0.0, -9.9, 0.0, true},  {0.0, 180.0, 0.0, false}};
    for (const auto& turn : turns) {
        Pair f;
        f.now.rotation = Turned(turn.pitch, turn.yaw, turn.roll);
        CHECK(f.Matches() == turn.same);
    }

    Pair f;
    f.used.rotation = Turned(0.0, 177.0, 0.0);
    f.now.rotation = Turned(0.0, -177.0, 0.0);
    CHECK(f.Matches());
}

// 고르는 데 쓰는 값이 하나라도 다르면 다르다. 이름과 0이 아닌 속도의 크기는 보지 않는다.
TEST(StreamingSourceChange_EveryValue) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    {
        auto grid = names.TryIntern("Detail");
        auto other = names.TryIntern("Other");
        REQUIRE(grid && other);
        constexpr uint32 Changes = 14;
        for (uint32 change = 0; change < Changes; ++change) {
            Pair f;
            StreamingSourceShape shape;
            shape.isSector = true;
            for (StreamingSource* source : {&f.used, &f.now}) {
                REQUIRE(source->shapes.TryPushBack(shape));
                REQUIRE(source->targetGrids.TryPushBack(grid.Value()));
            }

            CHECK(f.Matches());
            StreamingSourceShape& changed = f.now.shapes[0];
            bool expected = false;
            switch (change) {
            case 0:
                f.now.targetState = StreamingSourceTargetState::Loaded;
                break;
            case 1:
                f.now.blockOnSlowLoading = true;
                break;
            case 2:
                f.now.priority = StreamingSourcePriority::High;
                break;
            case 3:
                f.now.force2D = true;
                break;
            case 4:
                f.now.velocity = Vec3d(1.0, 0.0, 0.0);
                break;
            case 5:
                f.now.targetBehavior = StreamingSourceTargetBehavior::Exclude;
                break;
            case 6:
                f.now.targetGrids[0] = other.Value();
                break;
            case 7:
                f.now.shapes.Clear();
                break;
            case 8:
                changed.useGridLoadingRange = false;
                break;
            case 9:
                changed.loadingRangeScale = 2.0f;
                break;
            case 10:
                changed.sectorAngle = 90.0f;
                break;
            case 11:
                changed.location.y = 1.0;
                break;
            case 12:
                changed.rotation.yaw = 1.0;
                break;
            default:
                f.now.name = other.Value();
                f.used.velocity = Vec3d(1.0, 0.0, 0.0);
                f.now.velocity = Vec3d(0.0, 9.0, 0.0);
                expected = true;
                break;
            }

            CHECK(f.Matches() == expected);
        }
    }

    CHECK(names.Shutdown());
}

// 소스 수가 다르면 다르다. 둘 다 없으면 같다.
TEST(StreamingSourceChange_Count) {
    Pair f;
    const Span<const StreamingSource> one(&f.used, 1);
    CHECK(!MatchesStreamingSources(one, Span<const StreamingSource>()));
    CHECK(!MatchesStreamingSources(Span<const StreamingSource>(), one));
    CHECK(MatchesStreamingSources(Span<const StreamingSource>(), Span<const StreamingSource>()));
}

// 유한하지 않은 값과 단위가 아닌 회전은 쓸 수 없다.
TEST(StreamingSourceChange_Usable) {
    const double bad = platform::PlatformMath::Infinity<double>();
    SystemAllocator allocator;
    StreamingSource source(allocator);
    CHECK(IsUsableStreamingSource(source));
    source.location.z = bad;
    CHECK(!IsUsableStreamingSource(source));
    source.location.z = 0.0;
    source.velocity.x = bad;
    CHECK(!IsUsableStreamingSource(source));
    source.velocity.x = 0.0;
    source.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(!IsUsableStreamingSource(source));
    source.rotation = Quatd(bad, 0.0, 0.0, 1.0);
    CHECK(!IsUsableStreamingSource(source));
    source.rotation = Turned(30.0, 50.0, 70.0);
    CHECK(IsUsableStreamingSource(source));
}

} // namespace streaming_source_change_tests_file
