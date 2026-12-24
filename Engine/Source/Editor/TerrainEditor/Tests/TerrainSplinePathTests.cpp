// spline의 이음과 길의 시험이다(Docs/Design/Terrain 8.12.6절, 8.12.8절 — 에디터 데이터 빌드):
// 이어진 끝의 차례, 이어진 모두, 길의 처음과 방향, 갈림길, 고리, 홀로 있는 점, 손상된 segment,
// 옮기기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <TestSupport/Test.h>

#include "../Private/Tools/Spline/TerrainSplineIndices.h"
#include "../Private/Tools/Spline/TerrainSplineLinks.h"
#include "../Private/Tools/Spline/TerrainSplinePath.h"
#include "../Private/Tools/Spline/TerrainSplineStep.h"

namespace rocks::test::terrain_editor::spline_path_tests_file {

namespace {

constexpr uint32 PathNone = TerrainSplinePath::None;

struct PathEnds {
    uint32 start;
    uint32 end;
};

// 점 pointCount개와 segment들의 길이다.
struct PathScene {
    template <usize Count>
    PathScene(uint32 pointCount, const PathEnds (&segments)[Count]) noexcept {
        TerrainSplineNetwork network;
        for (uint32 point = 0; point < pointCount; ++point) {
            CHECK(network.points.TryPushBack(TerrainSplinePointValues{}));
        }

        for (const PathEnds& ends : segments) {
            TerrainSplineSegmentValues values;
            values.startPoint = ends.start;
            values.endPoint = ends.end;
            CHECK(network.segments.TryPushBack(values));
        }

        CHECK(links.Build(network));
    }

    // points와 segments를 그 차례로 고른다.
    void Choose(Span<const uint32> points, Span<const uint32> segments) noexcept {
        chosen.points.Clear();
        chosen.segments.Clear();
        CHECK(chosen.points.TryAppend(points) && chosen.segments.TryAppend(segments));
        CHECK(path.Build(links, chosen));
    }

    bool Has(Span<const uint32> points, Span<const uint32> segments) const noexcept {
        return IsSame(path.Members().points, points) && IsSame(path.Members().segments, segments);
    }

    uint32 Find(TerrainSplineStep step) const noexcept {
        return path.Find(chosen, step);
    }

    static bool IsSame(const Array<uint32>& list, Span<const uint32> wanted) noexcept {
        bool isSame = list.Size() == wanted.Size();
        for (usize index = 0; isSame && index < wanted.Size(); ++index) {
            isSame = list[index] == wanted[index];
        }

        return isSame;
    }

    TerrainSplineLinks links;
    TerrainSplineIndices chosen;
    TerrainSplinePath path;
};

} // namespace

TEST(TerrainSplinePath_Links) {
    // 1에 셋이 이어지고, 5와 6은 떨어져 있다. 끝에 점이 없는 segment가 하나 있다.
    PathScene scene(7, {{0, 1}, {1, 2}, {3, 1}, {5, 6}, {2, TerrainSplineSegmentValues::NoPoint}});
    CHECK(scene.links.Count(0) == 1 && scene.links.Count(1) == 3 && scene.links.Count(2) == 2);
    CHECK(scene.links.Count(4) == 0 && scene.links.First(4) == TerrainSplineLinks::None);
    CHECK(scene.links.First(9) == TerrainSplineLinks::None);

    // 목록의 차례로 센다.
    const uint32 segments[] = {0, 1, 2};
    const uint32 others[] = {0, 2, 3};
    usize index = 0;
    for (uint32 slot = scene.links.First(1); slot != TerrainSplineLinks::None;
         slot = scene.links.Next(slot)) {
        REQUIRE(index < 3);
        CHECK(TerrainSplineLinks::SegmentOf(slot) == segments[index]);
        CHECK(scene.links.FarPoint(slot) == others[index]);
        ++index;
    }

    CHECK(index == 3);

    // 이어진 모두는 갈림길을 지난다. 점과 segment는 따로다.
    TerrainSplineIndices connected;
    REQUIRE(connected.points.TryPushBack(3) && connected.segments.TryPushBack(3));
    REQUIRE(scene.links.AddConnected(connected));
    CHECK(connected.points.Size() == 4 && !connected.points.Contains(5));
    CHECK(connected.segments.Size() == 1);
    connected.segments.Clear();
    REQUIRE(connected.segments.TryPushBack(4) && scene.links.AddConnected(connected));
    CHECK(connected.segments.Size() == 4 && !connected.segments.Contains(3));
}

// 방향은 무엇을 골랐든 번호가 가장 작은 segment를 시작에서 끝으로 지난다.
TEST(TerrainSplinePath_FollowsLowestSegment) {
    PathScene chain(4, {{0, 1}, {2, 1}, {2, 3}});
    for (uint32 point = 0; point < 4; ++point) {
        chain.Choose({&point, 1}, {});
        CHECK(chain.Has({{0, 1, 2, 3}}, {{0, 1, 2}}));
    }

    PathScene reversed(4, {{1, 0}, {1, 2}, {2, 3}});
    for (uint32 segment = 0; segment < 3; ++segment) {
        reversed.Choose({}, {&segment, 1});
        CHECK(reversed.Has({{3, 2, 1, 0}}, {{2, 1, 0}}));
    }
}

TEST(TerrainSplinePath_StopsAtJunction) {
    // 1이 갈림길이고 3-4는 그 가지에 이어진다.
    PathScene scene(6, {{0, 1}, {1, 2}, {1, 3}, {3, 4}});
    scene.Choose({{0}}, {});
    CHECK(scene.Has({{0}}, {{0}}));
    scene.Choose({{4}}, {});
    CHECK(scene.Has({{3, 4}}, {{2, 3}}));
    // 갈림길을 고르면 이어진 segment 모두다. 홀로 있는 점은 자기뿐이다.
    scene.Choose({{1}}, {});
    CHECK(scene.Has({{1}}, {{0, 1, 2}}));
    scene.Choose({{5}}, {});
    CHECK(scene.Has({{5}}, {}));
    for (const auto step : {TerrainSplineStep::First, TerrainSplineStep::Next}) {
        CHECK(scene.Find(step) == PathNone);
    }

    // 갈림길에서 시작한 segment는 다른 끝의 길에 있다.
    scene.Choose({}, {{2}});
    CHECK(scene.Has({{3, 4}}, {{2, 3}}));
    scene.Choose({}, {});
    CHECK(scene.Has({}, {}) && scene.Find(TerrainSplineStep::First) == PathNone);
}

TEST(TerrainSplinePath_Loops) {
    PathScene loop(3, {{0, 1}, {1, 2}, {2, 0}});
    PathScene reversed(3, {{1, 0}, {1, 2}, {2, 0}});
    for (uint32 point = 0; point < 3; ++point) {
        loop.Choose({&point, 1}, {});
        CHECK(loop.Has({{0, 1, 2}}, {{0, 1, 2}}));
        reversed.Choose({&point, 1}, {});
        CHECK(reversed.Has({{1, 0, 2}}, {{0, 2, 1}}));
    }

    // 고리도 처음과 끝이 있다. 끝에서 처음으로 넘어가지 않는다.
    loop.Choose({{2}}, {});
    CHECK(loop.Find(TerrainSplineStep::Next) == PathNone);
    CHECK(loop.Find(TerrainSplineStep::First) == 0);

    // 자기에게 이어진 것과, 끝에 점이 없는 손상된 segment에서도 끝난다.
    PathScene self(1, {{0, 0}});
    self.Choose({{0}}, {});
    CHECK(self.Has({{0}}, {{0}}));
    PathScene open(2, {{0, 1}, {1, TerrainSplineSegmentValues::NoPoint}});
    open.Choose({}, {{1}});
    CHECK(open.Has({{0, 1}}, {{0, 1}}));
    PathScene gone(1, {{TerrainSplineSegmentValues::NoPoint, TerrainSplineSegmentValues::NoPoint}});
    gone.Choose({}, {{0}});
    CHECK(gone.Has({}, {}));
}

TEST(TerrainSplinePath_Steps) {
    using Step = TerrainSplineStep;
    PathScene scene(6, {{0, 1}, {1, 2}, {2, 3}, {4, 5}});
    scene.Choose({{1}}, {});
    CHECK(scene.Find(Step::First) == 0 && scene.Find(Step::Previous) == 0);
    CHECK(scene.Find(Step::AddPrevious) == 0 && scene.Find(Step::AddNext) == 2);
    CHECK(scene.Find(Step::Next) == 2 && scene.Find(Step::Last) == 3);

    // 마지막에 고른 것에서 옮긴다. 더하기는 이미 고른 것을 넘지 않는다.
    scene.Choose({{0, 1}}, {});
    CHECK(scene.Find(Step::First) == PathNone && scene.Find(Step::Previous) == 0);
    CHECK(scene.Find(Step::AddPrevious) == PathNone && scene.Find(Step::Next) == 2);
    scene.Choose({{3}}, {});
    CHECK(scene.Find(Step::Next) == PathNone && scene.Find(Step::Last) == PathNone);
    CHECK(scene.Find(Step::Previous) == 2);

    // segment를 하나라도 골랐으면 segment다.
    scene.Choose({{0}}, {{1}});
    CHECK(scene.Find(Step::Next) == 2 && scene.Find(Step::First) == 0);

    // 한 길에 있지 않으면 옮길 수 없다.
    scene.Choose({{0, 4}}, {});
    for (const Step step :
         {Step::First, Step::AddPrevious, Step::Previous, Step::Next, Step::AddNext, Step::Last}) {
        CHECK(scene.Find(step) == PathNone);
    }

    scene.Choose({{4}}, {{0}});
    CHECK(scene.Find(Step::Next) == PathNone);
}

} // namespace rocks::test::terrain_editor::spline_path_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
