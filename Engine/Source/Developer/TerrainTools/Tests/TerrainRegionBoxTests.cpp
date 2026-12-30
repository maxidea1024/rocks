// 영역 상자의 시험이다(Docs/Design/Terrain 8.9.7절 — 에디터 데이터 빌드): 좌표의 왕복과 뒤집기,
// 샘플 수, Region 붓의 식, 90도와 간격 맞추기, 처음 자리와 고른 곳에 맞추기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/Region/TerrainRegionPlacement.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::region_box_tests_file {

namespace {

constexpr double BoxTolerance = 1.0e-7;
constexpr double BoxSpacing = 100.0;

bool IsBoxNear(double actual, double wanted) noexcept {
    return math::Abs(actual - wanted) <= BoxTolerance;
}

bool IsBoxNear(const Vec2d& actual, const Vec2d& wanted) noexcept {
    return IsBoxNear(actual.x, wanted.x) && IsBoxNear(actual.y, wanted.y);
}

TerrainBrushSpace BoxSpaceOf(const Transform& toWorld) noexcept {
    TerrainBrushSpace space;
    space.toWorld = toWorld;
    space.extent = IntRect(IntVec2(0, 0), IntVec2(64, 64));
    space.quads = 21;
    return space;
}

TerrainBrushSpace BoxFlatSpace() noexcept {
    Transform toWorld;
    toWorld.scale = Vec3d(BoxSpacing, BoxSpacing, BoxSpacing);
    return BoxSpaceOf(toWorld);
}

// 정점 좌표로 적은 상자다. 높이는 로컬 0–10이다.
TerrainRegionBox BoxAt(const TerrainBrushSpace& space, Vec2d center, double yaw,
                       Vec2d size) noexcept {
    TerrainRegionBox box;
    box.location = space.toWorld.TransformPoint(Vec3d(center.x, center.y, 0.0));
    box.yaw = yaw;
    box.size = Vec3d(size.x * space.VertexSpacing(), size.y * space.VertexSpacing(),
                     10.0 * math::Abs(space.toWorld.scale.z));
    return box;
}

// 스펙의 Region 붓 식을 그대로 옮긴 참조 계산이다. gx와 gy는 상자의 가운데에서 잰 자리다.
double BoxBrushReference(double gx, double gy, double width, double height,
                         double falloff) noexcept {
    const double x = math::Abs(gx);
    const double y = math::Abs(gy) * width / height;
    if (x >= width / 2.0 || y >= width / 2.0) {
        return 0.0;
    }

    const double fade = width / 2.0 * falloff;
    const double solid = width / 2.0 - fade;
    const double length = math::Sqrt(x * x + y * y);
    if (fade <= 0.0 || length <= solid) {
        return 1.0;
    }

    const double partX = 1.0 - math::Clamp((x - solid * x / length) / fade, 0.0, 1.0);
    const double partY = 1.0 - math::Clamp((y - solid * y / length) / fade, 0.0, 1.0);
    const double ratio = partX * partY;
    return ratio * ratio * (3.0 - 2.0 * ratio);
}

} // namespace

// 돌고 뒤집힌 지형에서도 자리의 왕복이 맞고, 음수 크기는 샘플만 거꾸로 센다.
TEST(Terrain_RegionFrameRoundTrip) {
    Transform mirrored;
    mirrored.translation = Vec3d(5000.0, -700.0, 90.0);
    mirrored.rotation = Rotator(0.0, 35.0, 0.0).ToQuaternion();
    mirrored.scale = Vec3d(-50.0, 50.0, -20.0);
    const IntVec2 count(6, 3);
    for (const TerrainBrushSpace& space : {BoxFlatSpace(), BoxSpaceOf(mirrored)}) {
        for (const double yaw : {0.0, 90.0, -33.0, 725.0}) {
            for (const Vec2d sign : {Vec2d(1.0, 1.0), Vec2d(-1.0, 1.0), Vec2d(1.0, -1.0)}) {
                const auto made = TerrainRegionFrame::Of(
                    BoxAt(space, Vec2d(20.0, 11.5), yaw, Vec2d(6.0 * sign.x, 3.0 * sign.y)), space);
                REQUIRE(made);
                const TerrainRegionFrame& frame = made.Value();
                CHECK(frame.SampleCount() == count);
                CHECK(IsBoxNear(frame.center, Vec2d(20.0, 11.5)));
                CHECK(IsBoxNear(frame.ToVertex(frame.ToBox(Vec2d(3.0, 40.0))), Vec2d(3.0, 40.0)));
                CHECK(IsBoxNear(frame.ToLocalHeight(0.0), 0.0));
                CHECK(IsBoxNear(frame.ToLocalHeight(1.0), 10.0));
                CHECK(IsBoxNear(frame.ToBoxHeight(2.5), 0.25));
                for (int32 y = 0; y < count.y; ++y) {
                    for (int32 x = 0; x < count.x; ++x) {
                        const Vec2d vertex = frame.SampleVertex(IntVec2(x, y), count);
                        const Vec2d wanted(sign.x > 0.0 ? x : count.x - 1 - x,
                                           sign.y > 0.0 ? y : count.y - 1 - y);
                        CHECK(IsBoxNear(frame.SampleAt(vertex, count), wanted));
                    }
                }
            }
        }
    }

    // +90도면 상자의 X가 지형의 +Y다. 첫 샘플은 상자의 -X, -Y 모서리다.
    const TerrainBrushSpace space = BoxFlatSpace();
    const auto turned =
        TerrainRegionFrame::Of(BoxAt(space, Vec2d(20.0, 11.5), 90.0, Vec2d(6.0, 3.0)), space);
    REQUIRE(turned);
    CHECK(IsBoxNear(turned.Value().SampleVertex(IntVec2(0, 0), count), Vec2d(21.0, 9.0)));
    CHECK(turned.Value().Vertices(space.extent) == IntRect(IntVec2(19, 9), IntVec2(22, 15)));
}

TEST(Terrain_RegionFrameLimits) {
    const TerrainBrushSpace space = BoxFlatSpace();
    const TerrainRegionBox good = BoxAt(space, Vec2d(20.0, 20.0), 0.0, Vec2d(4.0, 4.0));
    const auto refuses = [&](TerrainRegionBox box) noexcept {
        const auto made = TerrainRegionFrame::Of(box, space);
        return !made && made.Error() == ErrorCode::InvalidArgument;
    };
    const double infinity = platform::PlatformMath::Infinity<double>();
    TerrainRegionBox bad = good;
    bad.size.z = 0.0;
    CHECK(refuses(bad));
    bad = good;
    bad.size.x = infinity;
    CHECK(refuses(bad));
    bad = good;
    bad.yaw = infinity;
    CHECK(refuses(bad));
    bad = good;
    bad.location.y = infinity;
    CHECK(refuses(bad));

    // 0에 가까운 크기는 한 정점이다.
    TerrainRegionBox tiny = good;
    tiny.size = Vec3d(0.0, -0.001, 1.0);
    const auto small = TerrainRegionFrame::Of(tiny, space);
    REQUIRE(small);
    CHECK(small.Value().SampleCount() == IntVec2(1, 1) && small.Value().flipsY);
    CHECK(small.Value().Vertices(space.extent) == IntRect(IntVec2(20, 20), IntVec2(21, 21)));

    // 간격이 이진수로 나누어떨어지지 않아도 샘플이 하나 늘지 않는다.
    Transform fine;
    fine.scale = Vec3d(0.1, 0.1, 0.1);
    const TerrainBrushSpace dense = BoxSpaceOf(fine);
    for (int32 count = 1; count < 60; ++count) {
        TerrainRegionBox box = BoxAt(dense, Vec2d(30.0, 30.0), 0.0, Vec2d(1.0, 1.0));
        box.size.x = 0.1 * count;
        box.size.y = (0.1 * count) * 3.0 / 3.0;
        const auto made = TerrainRegionFrame::Of(box, dense);
        REQUIRE(made);
        CHECK(made.Value().SampleCount() == IntVec2(count, count));
    }

    // 지형 밖이면 덮는 정점이 없다.
    const auto far =
        TerrainRegionFrame::Of(BoxAt(space, Vec2d(1.0e9, 0.0), 0.0, Vec2d(4.0, 4.0)), space);
    REQUIRE(far);
    CHECK(far.Value().Vertices(space.extent).IsEmpty());
}

TEST(Terrain_RegionBrushFormula) {
    const TerrainBrushSpace space = BoxFlatSpace();
    TerrainStrokeBrush brush;
    brush.kind = TerrainBrushKind::Region;
    TerrainCircleBrush circle;
    circle.radius = 1.0f;
    TerrainBrushValues out;
    // 상자가 없으면 거부한다.
    const auto missing = brush.Evaluate(circle, {}, space, out);
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);

    constexpr double Width = 12.0;
    constexpr double Height = 7.0;
    constexpr double Yaw = 30.0;
    const Vec2d center(24.5, 30.0);
    const double angle = math::DegreesToRadians(Yaw);
    brush.region = BoxAt(space, center, Yaw, Vec2d(-Width, Height));
    for (const float falloff : {0.0f, 0.3f, 1.0f}) {
        for (const bool isSmooth : {false, true}) {
            circle.falloff = falloff;
            brush.smoothsRegion = isSmooth;
            REQUIRE(brush.Evaluate(circle, {}, space, out));
            usize covered = 0;
            for (int32 y = 0; y < 64; ++y) {
                for (int32 x = 0; x < 64; ++x) {
                    const double dx = x - center.x;
                    const double dy = y - center.y;
                    const double wanted =
                        BoxBrushReference(dx * math::Cos(angle) + dy * math::Sin(angle),
                                          dy * math::Cos(angle) - dx * math::Sin(angle), Width,
                                          Height, isSmooth ? static_cast<double>(falloff) : 0.0);
                    const double actual = out.bounds.Contains(IntVec2(x, y))
                                              ? static_cast<double>(out.At(x, y))
                                              : 0.0;
                    CHECK(math::Abs(actual - wanted) < 1.0e-6);
                    covered += actual > 0.0 ? 1 : 0;
                }
            }

            CHECK(covered > 0);
        }
    }

    // 돌지 않은 상자는 가운데에 대해 대칭이고, 변에 딱 닿은 정점은 들지 않는다.
    brush.region = BoxAt(space, Vec2d(20.0, 20.0), 0.0, Vec2d(8.0, 5.0));
    circle.falloff = 0.5f;
    REQUIRE(brush.Evaluate(circle, {}, space, out));
    CHECK(out.At(16, 20) == 0.0f && out.At(24, 20) == 0.0f && out.At(20, 20) == 1.0f);
    for (int32 y = 18; y <= 22; ++y) {
        for (int32 x = 17; x <= 23; ++x) {
            CHECK(math::Abs(out.At(x, y) - out.At(40 - x, 40 - y)) < 1.0e-6f);
        }
    }

    circle.falloff = 1.5f;
    CHECK(!brush.Evaluate(circle, {}, space, out));
}

TEST(Terrain_RegionSnap) {
    const TerrainBrushSpace space = BoxFlatSpace();
    // 짝수와 홀수 크기 모두 샘플이 정점에 놓인다.
    for (const Vec2d size : {Vec2d(6.0, 3.0), Vec2d(5.0, 8.0)}) {
        for (const double yaw : {10.0, 80.0, -100.0, 179.0, 400.0}) {
            auto snapped =
                TerrainRegionPlacement::Snap(BoxAt(space, Vec2d(20.3, 11.9), yaw, size), space, 1);
            REQUIRE(snapped);
            const auto frame = TerrainRegionFrame::Of(snapped.Value(), space);
            REQUIRE(frame);
            const Vec2d corner =
                frame.Value().SampleVertex(IntVec2(0, 0), frame.Value().SampleCount());
            CHECK(IsBoxNear(corner.x, math::Floor(corner.x + 0.5)));
            CHECK(IsBoxNear(corner.y, math::Floor(corner.y + 0.5)));
            CHECK(math::Abs(frame.Value().center.x - 20.3) <= 0.5 + BoxTolerance);
            CHECK(math::Abs(frame.Value().center.y - 11.9) <= 0.5 + BoxTolerance);
            CHECK(snapped.Value().size ==
                  Vec3d(size.x * BoxSpacing, size.y * BoxSpacing, 10.0 * BoxSpacing));
            CHECK(IsBoxNear(math::Fmod(snapped.Value().yaw, 90.0), 0.0));
        }
    }

    auto turned = TerrainRegionPlacement::Snap(BoxAt(space, Vec2d(0.0, 0.0), 80.0, Vec2d(2.0, 2.0)),
                                               space, 1);
    REQUIRE(turned);
    CHECK(turned.Value().yaw == 90.0);

    // component 간격이면 component를 덮은 상자가 그 경계에 놓인다. 높이는 그대로다.
    TerrainRegionBox box = BoxAt(space, Vec2d(34.0, 9.0), 0.0, Vec2d(22.0, 22.0));
    box.location.z = 77.0;
    auto tiled = TerrainRegionPlacement::Snap(box, space, space.quads);
    REQUIRE(tiled);
    CHECK(IsBoxNear(tiled.Value().location.x, 3150.0) &&
          IsBoxNear(tiled.Value().location.y, 1050.0));
    CHECK(IsBoxNear(tiled.Value().location.z, 77.0));
    CHECK(!TerrainRegionPlacement::Snap(box, space, 0));
    box.size.z = -1.0;
    CHECK(!TerrainRegionPlacement::Snap(box, space, 1));
}

// 고른 정점의 사각형: 영역이 있으면 영역, 없으면 고른 component다.
TEST(Terrain_RegionSelectedVertices) {
    SculptScene scene(3, 2, true);
    REQUIRE(scene.ready);
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    const TerrainInfo& info = *subsystem.FindInfo(scene.guid);
    TerrainSelection& selection = *subsystem.FindSelection(scene.guid);
    auto selected = TerrainRegionPlacement::SelectedVertices(info);
    CHECK(selected && selected.Value().IsEmpty());

    const ObjectHandle components[] = {PartsComponent(scene.GetWorld(), scene.guid, IntVec2(1, 0)),
                                       PartsComponent(scene.GetWorld(), scene.guid, IntVec2(2, 1))};
    REQUIRE(selection.SetComponents(components));
    selected = TerrainRegionPlacement::SelectedVertices(info);
    REQUIRE(selected);
    CHECK(selected.Value() == IntRect(IntVec2(7, 0), IntVec2(22, 15)));

    const float values[] = {0.0f, 0.5f, 0.0f, 0.0f};
    REQUIRE(selection.WriteRegion(IntVec2(5, 3), IntVec2(8, 3), values));
    REQUIRE(selection.WriteRegion(IntVec2(12, 9), IntVec2(15, 9), values));
    selected = TerrainRegionPlacement::SelectedVertices(info);
    REQUIRE(selected);
    CHECK(selected.Value() == IntRect(IntVec2(6, 3), IntVec2(14, 10)));

    const Optional<TerrainBrushSpace> space = TerrainBrushSpace::Of(subsystem, scene.guid);
    REQUIRE(space);
    CHECK(TerrainRegionPlacement::DefaultVertices(*space) ==
          IntRect(IntVec2(7, 4), IntVec2(15, 12)));
}

// 맞춘 상자의 샘플은 정점과 하나씩 짝이고, 높이는 그 자리의 최소와 최대를 3씩 넘는다.
TEST(Terrain_RegionFit) {
    SculptScene scene(2, 2, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const IntRect vertices(IntVec2(3, 2), IntVec2(11, 7));
    auto fitted = TerrainRegionPlacement::Fit(world, scene.guid, scene.base, vertices);
    REQUIRE(fitted);
    const Optional<TerrainBrushSpace> space = TerrainBrushSpace::Of(scene.Subsystem(), scene.guid);
    REQUIRE(space);
    const auto framed = TerrainRegionFrame::Of(fitted.Value(), *space);
    REQUIRE(framed);
    const TerrainRegionFrame& frame = framed.Value();
    CHECK(frame.SampleCount() == IntVec2(8, 5) && frame.Vertices(space->extent) == vertices);
    CHECK(IsBoxNear(frame.SampleVertex(IntVec2(0, 0), IntVec2(8, 5)), Vec2d(3.0, 2.0)));
    uint16 low = 0xFFFF;
    uint16 high = 0;
    for (int32 y = 2; y < 7; ++y) {
        for (int32 x = 3; x < 11; ++x) {
            const uint16 height = scene.LayerHeight(scene.base, x, y);
            low = math::Min(low, height);
            high = math::Max(high, height);
        }
    }

    const double bottom = static_cast<double>(TerrainHeightCodec::ToLocalHeight(low)) - 3.0;
    const double top = static_cast<double>(TerrainHeightCodec::ToLocalHeight(high)) + 3.0;
    CHECK(IsBoxNear(frame.baseHeight, bottom));
    CHECK(IsBoxNear(frame.heightRange, top - bottom));

    // 고른 layer의 값으로 맞춘다. 더한 layer는 모두 0이다.
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    fitted = TerrainRegionPlacement::Fit(world, scene.guid, upper, vertices);
    REQUIRE(fitted);
    const auto flat = TerrainRegionFrame::Of(fitted.Value(), *space);
    REQUIRE(flat);
    CHECK(IsBoxNear(flat.Value().baseHeight, -3.0) && IsBoxNear(flat.Value().heightRange, 6.0));

    // 빈 칸의 높이는 세지 않고, 덮는 component가 없으면 NotFound다.
    REQUIRE(scene.RemoveComponent(IntVec2(1, 1)));
    CHECK(TerrainRegionPlacement::Fit(world, scene.guid, scene.base,
                                      IntRect(IntVec2(6, 6), IntVec2(14, 14))));
    const auto failed = [&](const Guid& terrain, const IntRect& rect, ErrorCode wanted) noexcept {
        const auto made = TerrainRegionPlacement::Fit(world, terrain, scene.base, rect);
        return !made && made.Error() == wanted;
    };
    CHECK(failed(scene.guid, IntRect(IntVec2(9, 9), IntVec2(13, 13)), ErrorCode::NotFound));
    CHECK(failed(scene.guid, IntRect(IntVec2(50, 0), IntVec2(60, 9)), ErrorCode::NotFound));
    CHECK(failed(Guid{}, vertices, ErrorCode::NotFound));
    CHECK(failed(scene.guid, IntRect{}, ErrorCode::InvalidArgument));
}

} // namespace rocks::test::terrain_sculpt_world::region_box_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
