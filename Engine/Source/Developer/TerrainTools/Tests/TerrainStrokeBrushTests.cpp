// 붓 네 종류의 값 시험이다(Docs/Design/Terrain 8.9.4절 — 에디터 데이터 빌드): Alpha의 자리와 마지막
// 자리, Pattern의 원과 그림, World 원점, Component의 칸과 경계 줄, 적용과 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainSculptStroke.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::stroke_brush_tests_file {

namespace {

constexpr float BrushRadius = 4.0f;
constexpr double BrushTolerance = 1.0e-9;
constexpr double BrushSeconds = 0.05;
constexpr uint16 BrushNeutral = TerrainHeightCodec::DefaultHeight;
// 반경 400cm, 세기 1, 0.05초의 Sculpt가 올리는 양이다(TerrainSculptStrokeTests와 같다).
constexpr uint16 BrushRaised = 77;

SharedPtr<const TerrainBrushImage> BrushImageOf(IntVec2 size, Span<const uint8> values) noexcept {
    Array<uint8> copy(TerrainAllocator());
    if (!copy.TryAppend(values)) {
        return {};
    }

    auto made = TerrainBrushImage::Create(size, Move(copy));
    return made ? Move(made.Value()) : SharedPtr<const TerrainBrushImage>();
}

TerrainCircleBrush BrushCircle(float falloff) noexcept {
    TerrainCircleBrush circle;
    circle.radius = BrushRadius;
    circle.falloff = falloff;
    return circle;
}

// PlaceImage가 보는 자리만 가진 지형이다. 정점 간격은 100cm다.
TerrainBrushSpace BrushSpaceAt(const Transform& toWorld) noexcept {
    TerrainBrushSpace space;
    space.toWorld = toWorld;
    space.extent = IntRect(IntVec2(0, 0), IntVec2(64, 64));
    space.quads = 63;
    return space;
}

Transform BrushTransform() noexcept {
    Transform toWorld;
    toWorld.scale = Vec3d(100.0, 100.0, 100.0);
    return toWorld;
}

bool BrushSameTexel(const TerrainImagePlacement& placed, const Vec2d& vertex,
                    const Vec2d& expected) noexcept {
    const Vec2d apart = placed.TexelAt(vertex) - expected;
    const auto same = [](double value, int32 size) noexcept {
        const double wrapped = TerrainImagePlacement::Wrap(value, size);
        return wrapped <= BrushTolerance || static_cast<double>(size) - wrapped <= BrushTolerance;
    };
    return same(apart.x, placed.size.x) && same(apart.y, placed.size.y);
}

} // namespace

// 4×4 그림의 texel 하나가 √2정점이다. 끝 texel의 가운데까지만 값이 있다.
TEST(Terrain_StrokeBrushAlpha) {
    uint8 full[16];
    for (uint8& value : full) {
        value = 255;
    }

    const TerrainBrushSpace space = BrushSpaceAt(BrushTransform());
    TerrainStrokeBrush brush;
    brush.kind = TerrainBrushKind::Alpha;
    brush.image = BrushImageOf(IntVec2(4, 4), full);
    REQUIRE(brush.image);
    // 앞의 자리는 쓰지 않는다.
    const TerrainBrushPosition positions[] = {{Vec2d(30.0, 30.0)}, {Vec2d(10.0, 10.0)}};
    TerrainBrushValues out;
    REQUIRE(brush.Evaluate(BrushCircle(0.5f), positions, space, out));
    CHECK(!out.bounds.Contains(IntVec2(30, 30)));
    CHECK(out.At(10, 10) == 1.0f);
    CHECK(out.At(8, 8) == 1.0f);
    CHECK(out.At(11, 11) == 1.0f);
    CHECK(out.At(7, 10) == 0.0f);
    CHECK(out.At(12, 10) == 0.0f);
    CHECK(out.At(10, 12) == 0.0f);

    // 지형 끝에서 잘린다.
    const TerrainBrushPosition corner[] = {{Vec2d(0.0, 63.0)}};
    REQUIRE(brush.Evaluate(BrushCircle(0.5f), corner, space, out));
    CHECK(out.bounds.min.x == 0);
    CHECK(out.bounds.max.y == 64);
    CHECK(out.At(0, 63) == 1.0f);

    REQUIRE(brush.Evaluate(BrushCircle(0.5f), {}, space, out));
    CHECK(out.IsEmpty());
}

TEST(Terrain_StrokeBrushAlphaAngle) {
    const uint8 values[] = {0, 255};
    const TerrainBrushSpace space = BrushSpaceAt(BrushTransform());
    TerrainStrokeBrush brush;
    brush.kind = TerrainBrushKind::Alpha;
    brush.image = BrushImageOf(IntVec2(2, 1), values);
    REQUIRE(brush.image);
    brush.strokeAngle = math::Pi<double> / 2.0;
    brush.imageValues.rotation = 180.0f;
    const Vec2d center(10.0, 10.0);
    auto following = brush.PlaceImage(center, 4.0, space);
    REQUIRE(following);
    CHECK(math::Abs(following.Value().axisX.x) <= BrushTolerance);
    CHECK(following.Value().axisX.y > 0.0);
    brush.imageValues.followsStroke = false;
    auto fixed = brush.PlaceImage(center, 4.0, space);
    REQUIRE(fixed);
    CHECK(fixed.Value().axisX.x < 0.0);
    CHECK(math::Abs(fixed.Value().axisX.y) <= BrushTolerance);
}

// 값은 Smooth 원 × 그림이고, 그림은 PlaceImage가 준 자리에서 읽는다.
TEST(Terrain_StrokeBrushPattern) {
    const uint8 stripes[] = {0, 255};
    const TerrainBrushSpace space = BrushSpaceAt(BrushTransform());
    TerrainStrokeBrush brush;
    brush.kind = TerrainBrushKind::Pattern;
    brush.image = BrushImageOf(IntVec2(2, 1), stripes);
    REQUIRE(brush.image);
    brush.imageValues.scale = 1.0f;
    brush.imageValues.panU = 0.0f;
    brush.imageValues.panV = 0.0f;
    const TerrainBrushPosition positions[] = {{Vec2d(30.0, 30.0)}, {Vec2d(10.0, 10.0)}};
    TerrainBrushValues out;
    REQUIRE(brush.Evaluate(BrushCircle(0.0f), positions, space, out));
    CHECK(!out.bounds.Contains(IntVec2(30, 30)));
    CHECK(out.At(9, 10) == 1.0f);
    CHECK(out.At(10, 10) == 0.0f);
    CHECK(out.At(11, 12) == 1.0f);
    CHECK(out.At(13, 13) == 0.0f);

    const uint8 mixed[] = {10, 60, 110, 160, 210, 255};
    brush.image = BrushImageOf(IntVec2(3, 2), mixed);
    REQUIRE(brush.image);
    brush.imageValues.scale = 0.7f;
    brush.imageValues.rotation = 33.0f;
    brush.imageValues.panU = 0.3f;
    TerrainCircleBrush circle = BrushCircle(0.5f);
    circle.shape = TerrainBrushShape::Linear;
    REQUIRE(brush.Evaluate(circle, positions, space, out));
    circle.shape = TerrainBrushShape::Smooth;
    auto placed = brush.PlaceImage(positions[1].position, 4.0, space);
    REQUIRE(placed);
    for (int32 y = out.bounds.min.y; y < out.bounds.max.y; ++y) {
        for (int32 x = out.bounds.min.x; x < out.bounds.max.x; ++x) {
            const Vec2d vertex(static_cast<double>(x), static_cast<double>(y));
            const Vec2d away = vertex - positions[1].position;
            const float distance =
                static_cast<float>(math::Sqrt(away.x * away.x + away.y * away.y));
            const float expected =
                circle.ValueAt(distance) * brush.image->Sample(placed.Value().TexelAt(vertex));
            CHECK(math::Abs(out.At(x, y) - expected) <= 1.0e-6f);
        }
    }
}

// yaw 90°로 돌린 지형에서 World +Y 300cm는 지형의 X 세 정점이다.
TEST(Terrain_StrokeBrushWorldPattern) {
    const uint8 values[] = {0, 1, 2, 3, 4, 5, 6, 7};
    Transform toWorld = BrushTransform();
    toWorld.rotation = Rotator(0.0, 90.0, 0.0).ToQuaternion();
    toWorld.translation = Vec3d(1000.0, 2000.0, 50.0);
    const TerrainBrushSpace space = BrushSpaceAt(toWorld);
    TerrainStrokeBrush brush;
    brush.kind = TerrainBrushKind::Pattern;
    brush.image = BrushImageOf(IntVec2(4, 2), values);
    REQUIRE(brush.image);
    brush.imageValues.usesWorldSpace = true;
    brush.imageValues.origin = Vec2d(1000.0, 2300.0);
    // 그림의 세로 2 texel이 8정점이다.
    brush.imageValues.repeatSize = 800.0f;
    // 정점에 붙인 무늬의 설정은 보지 않는다.
    brush.imageValues.rotation = 45.0f;
    auto placed = brush.PlaceImage(Vec2d(20.0, 20.0), 4.0, space);
    REQUIRE(placed);
    CHECK(BrushSameTexel(placed.Value(), Vec2d(3.0, 0.0), Vec2d(0.0, 0.0)));
    CHECK(BrushSameTexel(placed.Value(), Vec2d(7.0, 0.0), Vec2d(1.0, 0.0)));
    CHECK(BrushSameTexel(placed.Value(), Vec2d(3.0, 4.0), Vec2d(0.0, 1.0)));

    brush.imageValues.centersOnOrigin = true;
    placed = brush.PlaceImage(Vec2d(20.0, 20.0), 4.0, space);
    REQUIRE(placed);
    CHECK(BrushSameTexel(placed.Value(), Vec2d(3.0, 0.0), Vec2d(2.0, 1.0)));

    TerrainBrushSpace flat = space;
    flat.toWorld.scale.x = 0.0;
    auto refused = brush.PlaceImage(Vec2d(20.0, 20.0), 4.0, flat);
    CHECK((!refused && refused.Error() == ErrorCode::InvalidArgument));
}

TEST(Terrain_StrokeBrushRefuses) {
    const uint8 values[] = {255};
    const TerrainBrushSpace space = BrushSpaceAt(BrushTransform());
    const TerrainBrushPosition positions[] = {{Vec2d(10.0, 10.0)}};
    TerrainStrokeBrush brush;
    TerrainBrushValues out;
    const auto refused = [&]() noexcept {
        auto evaluated = brush.Evaluate(BrushCircle(0.5f), positions, space, out);
        return !evaluated && evaluated.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(!refused());
    CHECK(!brush.PlaceImage(Vec2d(10.0, 10.0), 4.0, space));
    brush.kind = TerrainBrushKind::Alpha;
    CHECK(refused());
    brush.kind = TerrainBrushKind::Pattern;
    CHECK(refused());
    brush.image = BrushImageOf(IntVec2(1, 1), values);
    REQUIRE(brush.image);
    CHECK(!refused());
    brush.imageValues.scale = 0.0f;
    CHECK(refused());
    brush.imageValues.scale = 1.0f;
    CHECK(!brush.PlaceImage(Vec2d(10.0, 10.0), 0.0, space));
    brush.strokeAngle = math::Sqrt(-1.0);
    CHECK(refused());
    brush.kind = TerrainBrushKind::Component;
    brush.componentSize = 0;
    CHECK(refused());
}

TEST(Terrain_StrokeBrushComponent) {
    SculptScene scene(3, 3, false);
    REQUIRE(scene.ready);
    REQUIRE(scene.RemoveComponent(IntVec2(2, 0)));
    const Optional<TerrainBrushSpace> space = TerrainBrushSpace::Of(scene.Subsystem(), scene.guid);
    REQUIRE(space);
    CHECK((space->extent == IntRect(IntVec2(0, 0), IntVec2(22, 22))));
    CHECK(space->quads == 7);
    CHECK(space->VertexSpacing() == 100.0);
    CHECK(!TerrainBrushSpace::Of(scene.Subsystem(), Guid{3, 4}));

    TerrainStrokeBrush brush;
    brush.kind = TerrainBrushKind::Component;
    TerrainBrushValues out;
    const auto evaluate = [&](Span<const TerrainBrushPosition> positions) noexcept {
        return brush.Evaluate(BrushCircle(0.5f), positions, *space, out).IsOk();
    };

    const TerrainBrushPosition middle[] = {{Vec2d(10.0, 10.0)}};
    REQUIRE(evaluate(middle));
    CHECK((out.bounds == IntRect(IntVec2(7, 7), IntVec2(15, 15))));
    CHECK(out.At(7, 7) == 1.0f);
    CHECK(out.At(14, 14) == 1.0f);
    brush.includesBorder = false;
    REQUIRE(evaluate(middle));
    CHECK(out.At(7, 10) == 0.0f);
    CHECK(out.At(10, 14) == 0.0f);
    CHECK(out.At(8, 8) == 1.0f);
    CHECK(out.At(13, 13) == 1.0f);

    // 붓 안쪽의 나누어 가진 줄은 고친다. 지형 끝에서 잘린 쪽에는 붓의 바깥 줄이 없다.
    brush.componentSize = 3;
    const TerrainBrushPosition corner[] = {{Vec2d(3.0, 3.0)}};
    REQUIRE(evaluate(corner));
    CHECK((out.bounds == IntRect(IntVec2(0, 0), IntVec2(15, 15))));
    CHECK(out.At(0, 0) == 1.0f);
    CHECK(out.At(7, 7) == 1.0f);
    CHECK(out.At(14, 7) == 0.0f);

    // 지나간 칸을 모두 합친다. 사이의 줄은 두 칸의 바깥 줄이다.
    brush.componentSize = 1;
    const TerrainBrushPosition dragged[] = {
        {Vec2d(2.0, 3.0)}, {Vec2d(4.0, 3.0)}, {Vec2d(10.0, 3.0)}};
    REQUIRE(evaluate(dragged));
    CHECK((out.bounds == IntRect(IntVec2(0, 0), IntVec2(15, 8))));
    CHECK(out.At(3, 3) == 1.0f);
    CHECK(out.At(7, 3) == 0.0f);
    CHECK(out.At(10, 3) == 1.0f);
    brush.includesBorder = true;
    REQUIRE(evaluate(dragged));
    CHECK(out.At(7, 3) == 1.0f);

    // component가 없는 칸은 이웃과 나누어 가진 줄만 값이 있다.
    const TerrainBrushPosition hole[] = {{Vec2d(10.0, 3.0)}, {Vec2d(17.0, 3.0)}};
    REQUIRE(evaluate(hole));
    CHECK(out.At(14, 3) == 1.0f);
    CHECK(out.At(15, 3) == 0.0f);

    const TerrainBrushPosition outside[] = {{Vec2d(-50.0, -50.0)}};
    REQUIRE(evaluate(outside));
    CHECK(out.IsEmpty());
    // 칸 번호가 int32를 넘는 자리다.
    const TerrainBrushPosition huge[] = {{Vec2d(1.0e12, 0.0)}};
    REQUIRE(evaluate(huge));
    CHECK(out.IsEmpty());
}

// Component 붓이 칸 전체를 같은 만큼 올리고, 경계 줄을 뺐을 때는 이웃을 병합하지 않는다.
TEST(Terrain_StrokeBrushApplies) {
    SculptScene scene(3, 3, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    UndoSink sink;
    TerrainSculptValues values;
    values.brushRadius = 400.0f;
    values.strength = 1.0f;
    TerrainSculptStroke stroke(TerrainSculptTool::Sculpt, scene.guid, scene.base);
    const TerrainBrushPosition positions[] = {{Vec2d(10.0, 10.0)}};
    TerrainStrokeBrush brush;
    const auto apply = [&]() noexcept {
        return stroke.Apply(world, values, brush, positions, BrushSeconds, sink);
    };
    const auto requests = [&]() noexcept -> usize {
        Array<ObjectHandle> requested(TerrainAllocator());
        return PartsTakeRequests(world, scene.guid, TerrainMergeKind::Heightmap, requested)
                   ? requested.Size()
                   : 0;
    };

    brush.kind = TerrainBrushKind::Component;
    brush.includesBorder = false;
    auto applied = apply();
    REQUIRE(applied);
    CHECK((applied.Value() == IntRect(IntVec2(8, 8), IntVec2(14, 14))));
    CHECK(scene.LayerHeight(scene.base, 8, 13) == BrushNeutral + BrushRaised);
    CHECK(scene.LayerHeight(scene.base, 7, 10) == BrushNeutral);
    CHECK(requests() == 1);
    sink.Undo(world);

    brush.includesBorder = true;
    applied = apply();
    REQUIRE(applied);
    CHECK((applied.Value() == IntRect(IntVec2(7, 7), IntVec2(15, 15))));
    CHECK(scene.LayerHeight(scene.base, 14, 7) == BrushNeutral + BrushRaised);
    CHECK(requests() == 9);
    sink.Undo(world);

    brush.kind = TerrainBrushKind::Alpha;
    auto refused = apply();
    CHECK((!refused && refused.Error() == ErrorCode::InvalidArgument));
    CHECK(sink.records.IsEmpty());
    const uint8 full[] = {255, 255, 255, 255};
    brush.image = BrushImageOf(IntVec2(2, 2), full);
    REQUIRE(brush.image);
    // texel 하나가 2√2정점이다: 가운데가 texel (1, 1)이라 작은 쪽으로만 값이 있다.
    applied = apply();
    REQUIRE(applied);
    CHECK(scene.LayerHeight(scene.base, 10, 10) == BrushNeutral + BrushRaised);
    CHECK(scene.LayerHeight(scene.base, 8, 8) == BrushNeutral + BrushRaised);
    CHECK(scene.LayerHeight(scene.base, 11, 10) == BrushNeutral);
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_sculpt_world::stroke_brush_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
