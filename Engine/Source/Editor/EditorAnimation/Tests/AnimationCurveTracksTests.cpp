#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../GraphView/Tests/GraphViewTestIconProbe.h"
#include "../Private/Curves/AnimationCurveColor.h"
#include "AnimationCurveTestSupport.h"

#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/ThemeColors.h>

// 커브의 줄과 그림의 시험이다(Docs/Design/AnimationComposition 13.16.9·13.16.11절).
namespace animation_curve_tracks_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_curve_test_support;

constexpr usize SpeedRow = 1;
constexpr usize GlowRow = 2;

// lane의 그림이다. 넓이 100 px이 0–2초다.
struct Painted {
    explicit Painted(Allocator& allocator) noexcept : list(allocator) {
        // 받는 쪽이 없으면 키의 그림이 기록되지 않는다.
        list.SetVectorImageResolver(&icons);
    }

    bool Paint(AnimationCurveTracks& tracks, usize lane, Vec2 size = {100, 32},
               const Interval<double>& time = {0.0, 2.0}) noexcept {
        return tracks.PaintLane(lane, list, ui::Geometry::Root(size, {}), time, 0).IsOk();
    }

    rocks::editor::test::GraphViewTestIconProbe icons;
    ui::PaintList list;
};

TEST(EditorAnimation_CurveTracksRows) {
    CurveBench bench;
    REQUIRE(bench.ready);
    AnimationCurveTracks& tracks = bench.curveTracks;
    REQUIRE(tracks.LaneCount() == 3);
    const AnimationTimelineRow header = tracks.RowAt(0);
    CHECK(ShowsAs(header.name, "Curves (2)") && header.hasChildren && !header.isCollapsed);
    CHECK(header.id == ui::TrackItemId::None && ShowsAs(header.menuLabel, "Curves"));
    CHECK(tracks.LaneAt(0).height == 24.0f && !tracks.LaneAt(0).sourcePainted);

    const AnimationTimelineRow speed = tracks.RowAt(SpeedRow);
    CHECK(ShowsAs(speed.name, "Speed") && speed.depth == 1 && speed.canRename);
    CHECK(ShowsAs(speed.menuLabel, "Curve") && speed.icon == ui::VectorImageKey{});
    CHECK(speed.id == ToTrackItemId(Kind::Curve, bench.Number(0)));
    CHECK(tracks.LaneAt(SpeedRow).height == 32.0f && tracks.LaneAt(SpeedRow).sourcePainted);
    CHECK(tracks.LaneCaption(SpeedRow).IsEmpty());

    // 메타데이터는 그림 대신 글이다.
    CHECK(!tracks.LaneAt(GlowRow).sourcePainted);
    CHECK(ShowsAs(tracks.LaneCaption(GlowRow), "Metadata"));
    CHECK(!tracks.CurveAt(0) && tracks.CurveAt(GlowRow) == Optional<uint32>(1u));
    // 없는 줄이다.
    CHECK(tracks.RowAt(9).name.IsEmpty() && !tracks.CurveAt(9) && tracks.LaneCaption(9).IsEmpty());

    // 이은 줄에서도 같다. 커브는 이벤트의 아래다.
    CHECK(ShowsAs(bench.rows.RowAt(CurvesHeader).name, "Curves (2)"));
    CHECK(ShowsAs(bench.rows.LaneCaption(CurvesHeader + GlowRow), "Metadata"));
    CHECK(FindAnimationCompositionCurve(bench.rows, CurvesHeader + SpeedRow) ==
          Optional<uint32>(bench.Number(0)));
    CHECK(!FindAnimationCompositionCurve(bench.rows, CurvesHeader) &&
          !FindAnimationCompositionCurve(bench.rows, Combat));
}

TEST(EditorAnimation_CurveTracksFilterAndCollapse) {
    CurveBench bench;
    REQUIRE(bench.ready);
    AnimationCurveTracks& tracks = bench.curveTracks;
    REQUIRE(tracks.SetFilter("glow"));
    (void)tracks.Revision();
    REQUIRE(tracks.LaneCount() == 2);
    CHECK(tracks.CurveAt(1) == Optional<uint32>(1u));
    // 머리 줄의 이름만 맞으면 머리 줄만 보인다. 수는 찾지 않는다.
    REQUIRE(tracks.SetFilter("curv"));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 1);
    REQUIRE(tracks.SetFilter("(2)"));
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 0);
    REQUIRE(tracks.SetFilter(""));
    (void)tracks.Revision();
    tracks.SetCollapsed(0, true);
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 1 && tracks.RowAt(0).isCollapsed);
    tracks.ShowAllRows();
    (void)tracks.Revision();
    CHECK(tracks.LaneCount() == 3);
}

TEST(EditorAnimation_CurveTracksRename) {
    CurveBench bench;
    REQUIRE(bench.ready);
    AnimationCurveTracks& tracks = bench.curveTracks;
    const ui::TrackItemId speed = tracks.RowAt(SpeedRow).id;
    CHECK(ShowsAs(tracks.RenameProblem(speed, ""), "Enter a name for the curve."));
    CHECK(ShowsAs(tracks.RenameProblem(speed, "GLOW"), "Another curve already has this name."));
    // 자기 이름의 대소문자만 바꿀 수 있다.
    CHECK(tracks.RenameProblem(speed, "SPEED").IsEmpty());
    tracks.RenameRow(speed, "Pace");
    CHECK(bench.HasCurves("Pace,Glow") && bench.Steps() == bench.steps + 1);
    CHECK(tracks.RowAt(SpeedRow).id == speed);
    // 시간을 늘이는 커브의 이름도 따라간다.
    CHECK(bench.assets.Reads([&](const AnimationComposition& composition) noexcept {
        return composition.timeStretchCurve == bench.assets.N("Pace");
    }));
    REQUIRE(bench.Undo());
    CHECK(bench.HasCurves("Speed,Glow"));
    // 다른 종류의 줄은 바꾸지 않는다.
    tracks.RenameRow(ToTrackItemId(Kind::Event, bench.Number(0)), "Other");
    CHECK(bench.HasCurves("Speed,Glow") && bench.Steps() == bench.steps);
}

// 그림은 줄의 높이에 맞춘다. 가장 낮은 값이 아래, 가장 높은 값이 위다.
TEST(EditorAnimation_CurveTracksPaint) {
    CurveBench bench;
    REQUIRE(bench.ready);
    Allocator& allocator = bench.screen.allocator;
    Painted speed(allocator);
    REQUIRE(speed.Paint(bench.curveTracks, SpeedRow));
    CHECK(!speed.list.Points().IsEmpty());
    Painted metadata(allocator);
    REQUIRE(metadata.Paint(bench.curveTracks, GlowRow) && metadata.Paint(bench.curveTracks, 0) &&
            metadata.Paint(bench.curveTracks, SpeedRow, {100, 3}));
    CHECK(metadata.list.Points().IsEmpty() && metadata.list.Boxes().IsEmpty());

    // 키는 켰을 때만 그리고, 보이는 시간의 것만이다. Speed의 키는 0초와 2초에 있다.
    const usize plain = speed.list.Boxes().Size();
    const uint64 revision = bench.curveTracks.Revision();
    bench.curveTracks.SetShowsKeys(true);
    CHECK(bench.curveTracks.Revision() > revision);
    Painted keys(allocator);
    REQUIRE(keys.Paint(bench.curveTracks, SpeedRow));
    CHECK(keys.list.Boxes().Size() == plain + 2);
    Painted half(allocator);
    REQUIRE(half.Paint(bench.curveTracks, SpeedRow, {100, 32}, {0.0, 1.0}));
    CHECK(half.list.Boxes().Size() == plain + 1);

    // 값이 한 가지거나 키가 없어도 그린다.
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.curves[0].curve.Reset();
        return true;
    }) && bench.Refresh());
    Painted empty(allocator);
    REQUIRE(empty.Paint(bench.curveTracks, SpeedRow));
    CHECK(!empty.list.Points().IsEmpty() && empty.list.Boxes().Size() == plain);

    // 비유한 키가 있어도 줄을 그리는 데 실패하지 않는다. 그런 키는 그리지 않는다.
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        return composition.curves[0]
            .curve.TryAddKey(0.0f, platform::BitCast<float>(0x7fc00000u))
            .IsOk();
    }) && bench.Refresh());
    Painted broken(allocator);
    REQUIRE(broken.Paint(bench.curveTracks, SpeedRow));
    // 값이 하나도 없으니 선도 없다.
    CHECK(broken.list.Boxes().IsEmpty());
}

TEST(EditorAnimation_CurveColorFollowsTheName) {
    SystemAllocator allocator;
    const ui::PaintList list(allocator);
    const ui::ThemeColors& dark = list.Theme();
    const LinearColor speed = AnimationCurveColor("Speed", dark);
    CHECK(speed == AnimationCurveColor("sPEED", dark) && speed.a == 1.0f);
    const LinearColor glow = AnimationCurveColor("Glow", dark);
    CHECK(!(speed == glow));
    // 밝기는 이름과 상관없이 같다.
    CHECK(math::Abs(speed.LinearRGBToHSV().b - glow.LinearRGBToHSV().b) < 1.0e-3f);
}

} // namespace animation_curve_tracks_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
