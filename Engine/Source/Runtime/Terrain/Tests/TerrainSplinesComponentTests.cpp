// 지형 spline component 시험이다(Docs/Design/Terrain 8.12.2절, 8.12.8절): 점과 segment의 값 사본,
// 바뀔 때만 다시 만드는 모양, 그리는 선과 점, 도구가 켜졌을 때의 표시, 없어진 점, 게임 World의
// 거부.
#include "TerrainSplineTestSupport.h"
#include "TerrainWorldTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>

namespace rocks::test::terrain_splines_component_tests_file {

using namespace rocks::test::terrain_spline;

namespace {

constexpr double ComponentLineTolerance = 1.0e-2;

// 점 둘과 segment 하나를 가진 component다.
struct SplineScene {
    explicit SplineScene(TerrainTestWorld& owner) noexcept : world(*owner.world) {
        auto spawned = world.SpawnActor<Actor>();
        if (!spawned) {
            return;
        }

        actor = spawned.Value();
        auto added = world.AddComponent<TerrainSplinesComponent>(actor);
        if (!added) {
            return;
        }

        component = added.Value();
        TerrainSplinePointValues values;
        start = AddSplinePoint(world, component, values);
        values.location = Vec3d(1024.0, 0.0, 0.0);
        values.width = 500.0f;
        end = AddSplinePoint(world, component, values);
        segment = AddSplineSegment(world, component, start, end, 1024.0f, -1024.0f);
    }

    bool Ready() const noexcept {
        return !start.IsNull() && !end.IsNull() && !segment.IsNull();
    }

    template <class Call>
    auto With(Call&& call) noexcept {
        return world.With<TerrainSplinesComponent>(component, call);
    }

    Result<void> Draw(SplineLineSink& sink) noexcept {
        return With([&](TerrainSplinesComponent& value) noexcept {
            return value.CollectVisualizerLines(sink);
        });
    }

    World& world;
    ObjectHandle actor;
    ObjectHandle component;
    ObjectHandle start;
    ObjectHandle end;
    ObjectHandle segment;
};

bool IsNearLine(const SplineLineSink::Line& line, const Vec3d& start, const Vec3d& end) noexcept {
    return (line.start - start).Length() <= ComponentLineTolerance &&
           (line.end - end).Length() <= ComponentLineTolerance;
}

} // namespace

TEST(Terrain_SplinesComponentCopiesNetwork) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    SplineScene scene(owner);
    REQUIRE(scene.Ready());
    CHECK(TerrainSplinesComponent::Find(scene.world, scene.actor) == scene.component);
    auto other = scene.world.SpawnActor<Actor>();
    REQUIRE(other);
    CHECK(TerrainSplinesComponent::Find(scene.world, other.Value()).IsNull());

    REQUIRE(scene.world.With<TerrainSplineSegment>(scene.segment,
                                                   [&](TerrainSplineSegment& value) noexcept {
                                                       value.layerName = owner.Intern("Road");
                                                       value.raisesTerrain = false;
                                                   }));
    TerrainSplineNetwork network;
    REQUIRE(scene.With([&](TerrainSplinesComponent& value) noexcept {
        CHECK(value.IsHiddenInGame());
        return value.CopyNetwork(network);
    }));
    REQUIRE(network.points.Size() == 2 && network.segments.Size() == 1);
    CHECK(network.points[1].location == Vec3d(1024.0, 0.0, 0.0));
    CHECK(network.points[1].width == 500.0f && network.points[0].width == 1000.0f);
    const TerrainSplineSegmentValues& segment = network.segments[0];
    CHECK(segment.startPoint == 0 && segment.endPoint == 1);
    CHECK(segment.startTangentLength == 1024.0f && segment.endTangentLength == -1024.0f);
    CHECK(segment.layerName == owner.Intern("Road"));
    CHECK(!segment.raisesTerrain && segment.lowersTerrain);
}

TEST(Terrain_SplinePointChecksValues) {
    TerrainSplinePointValues values;
    CHECK(TerrainSplinePoint::IsValid(values));
    values.width = 0.0f;
    CHECK(!TerrainSplinePoint::IsValid(values));
    values = {};
    values.layerWidthRatio = 0.001f;
    CHECK(!TerrainSplinePoint::IsValid(values));
    values = {};
    values.sideFalloff = -1.0f;
    CHECK(!TerrainSplinePoint::IsValid(values));
    values = {};
    values.endFalloff = -1.0f;
    CHECK(!TerrainSplinePoint::IsValid(values));
    values = {};
    values.rightSideLayerFalloffFactor = 1.5f;
    CHECK(!TerrainSplinePoint::IsValid(values));
    values = {};
    values.leftSideFalloffFactor = platform::BitCast<float>(0x7fc00000u);
    CHECK(!TerrainSplinePoint::IsValid(values));

    // 거부한 값은 하나도 넣지 않는다.
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    SplineScene scene(owner);
    REQUIRE(scene.Ready());
    values = {};
    values.location = Vec3d(7.0, 0.0, 0.0);
    values.width = -1.0f;
    REQUIRE(
        scene.world.With<TerrainSplinePoint>(scene.start, [&](TerrainSplinePoint& point) noexcept {
            CHECK(point.SetValues(values).Error() == ErrorCode::InvalidArgument);
            const auto kept = point.Values();
            CHECK(kept && kept.Value() == TerrainSplinePointValues{});
        }));
}

TEST(Terrain_SplinesComponentDrawsLines) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    SplineScene scene(owner);
    REQUIRE(scene.Ready());
    REQUIRE(scene.With([](TerrainSplinesComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, 200.0));
    }));

    // 점마다 점 하나와 좌우를 잇는 선 하나, 나눔 둘마다 가운데, 왼쪽, 오른쪽 선이다.
    SplineLineSink sink(owner.allocator);
    REQUIRE(scene.Draw(sink));
    REQUIRE(sink.points.Size() == 2 && sink.lines.Size() == 2 + 2 * 3);
    CHECK(sink.points[1].position == Vec3d(1024.0, 0.0, 200.0) && sink.points[1].size == 6.0f);
    CHECK(sink.points[1].color == Color(0, 192, 48));
    CHECK(IsNearLine(sink.lines[0], Vec3d(0.0, -1000.0, 200.0), Vec3d(0.0, 1000.0, 200.0)));
    CHECK(IsNearLine(sink.lines[1], Vec3d(1024.0, -500.0, 200.0), Vec3d(1024.0, 500.0, 200.0)));
    CHECK(IsNearLine(sink.lines[2], Vec3d(0.0, 0.0, 200.0), Vec3d(512.0, 0.0, 200.0)));
    CHECK(IsNearLine(sink.lines[3], Vec3d(0.0, -1000.0, 200.0), Vec3d(512.0, -750.0, 200.0)));
    CHECK(IsNearLine(sink.lines[7], Vec3d(512.0, 750.0, 200.0), Vec3d(1024.0, 500.0, 200.0)));
    for (const SplineLineSink::Line& line : sink.lines) {
        CHECK(line.color == Color(0, 192, 48) && line.thickness == 0.0f);
        CHECK(line.depthBias == 0.0001f);
    }

    // 상자는 감쇠의 끝까지고 월드 자리다.
    REQUIRE(scene.With([](TerrainSplinesComponent& value) noexcept {
        const ComponentBounds bounds = value.Bounds();
        CHECK((bounds.origin - Vec3d(512.0, 0.0, 200.0)).Length() <= ComponentLineTolerance);
        CHECK((bounds.boxExtent - Vec3d(512.0, 2000.0, 0.0)).Length() <= ComponentLineTolerance);
    }));

    // 도구가 꺼져 있으면 면과 그림이 없다.
    CHECK(sink.triangles.IsEmpty() && sink.sprites.IsEmpty());
    REQUIRE(scene.With([](TerrainSplinesComponent& value) noexcept {
        CHECK(!value.IsShownForTool() && value.VisualizerSprite().IsNull());
    }));
}

// 도구가 켜지면 면, 감쇠의 점선, 점의 그림을 더하고 고른 것만 선택색이다.
TEST(Terrain_SplinesComponentShowsForTool) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    SplineScene scene(owner);
    REQUIRE(scene.Ready());
    constexpr Color Plain(0, 192, 48);
    constexpr Color Selected = SplineLineSink::Selection;
    SplineLineSink off(owner.allocator);
    REQUIRE(scene.Draw(off));
    const ObjectHandle selected[] = {scene.end, scene.segment};
    REQUIRE(scene.With([&](TerrainSplinesComponent& value) noexcept {
        auto shown = value.ShowForTool(selected, {.height = 40.0, .halfSize = 30.0});
        CHECK(value.IsShownForTool() && !value.VisualizerSprite().IsNull());
        CHECK(value.IsSelectedForTool(scene.end) && !value.IsSelectedForTool(scene.start));
        return shown;
    }));
    SplineLineSink on(owner.allocator);
    REQUIRE(scene.Draw(on));
    REQUIRE(on.points.Size() == 2 && on.sprites.Size() == 2);
    CHECK(on.points[0].color == Plain && on.points[1].color == Selected);
    CHECK(on.sprites[0].color == Color(255, 255, 255) && on.sprites[1].color == Selected);
    CHECK(on.sprites[1].position == Vec3d(1024.0, 0.0, 40.0) && on.sprites[1].halfSize == 30.0);
    // 길이 512의 토막 둘마다 삼각형 둘이다. 면은 옅다.
    REQUIRE(on.triangles.Size() == 4);
    CHECK((on.triangles[0].a - Vec3d(0.0, -1000.0, 0.0)).Length() <= ComponentLineTolerance);
    for (const SplineLineSink::Triangle& face : on.triangles) {
        CHECK(face.color.r == Selected.r && face.color.a > 0 && face.color.a < 128);
    }

    // 첫 점의 감쇠 1000은 100짜리 토막 다섯이다. 폭의 끝에서 멈추지 않고 겹치지 않는다.
    CHECK(on.lines.Size() > off.lines.Size());
    usize dashes = 0;
    for (const SplineLineSink::Line& line : on.lines) {
        if (math::Abs(line.start.x) <= ComponentLineTolerance &&
            math::Abs(line.end.x) <= ComponentLineTolerance && line.start.y < -1000.5) {
            CHECK(math::Abs((line.end - line.start).Length() - 100.0) <= ComponentLineTolerance);
            CHECK(line.color == Plain);
            ++dashes;
        }
    }

    CHECK(dashes == 5);
    // 그림의 크기가 0이면 그림만 없다. 끄면 처음과 같다.
    REQUIRE(scene.With([](TerrainSplinesComponent& value) noexcept {
        return value.ShowForTool({}, {.height = 0.0, .halfSize = 0.0});
    }));
    SplineLineSink bare(owner.allocator);
    REQUIRE(scene.Draw(bare));
    CHECK(bare.sprites.IsEmpty() && bare.triangles.Size() == 4);
    CHECK(bare.points[1].color == Plain);
    REQUIRE(scene.With([](TerrainSplinesComponent& value) noexcept { value.HideForTool(); }));
    SplineLineSink again(owner.allocator);
    REQUIRE(scene.Draw(again));
    CHECK(again.lines.Size() == off.lines.Size() && again.triangles.IsEmpty());
}

// 끄는 동안은 저장하는 값 대신 받은 묶음을 그린다. 모양과 값은 그대로다.
TEST(Terrain_SplinesComponentPreviewsForTool) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    SplineScene scene(owner);
    REQUIRE(scene.Ready());
    REQUIRE(scene.With([&](TerrainSplinesComponent& value) noexcept {
        return value.ShowForTool(Span<const ObjectHandle>(&scene.start, 1), {});
    }));
    TerrainSplineNetwork moved;
    REQUIRE(scene.With(
        [&](TerrainSplinesComponent& value) noexcept { return value.CopyNetwork(moved); }));
    moved.points[1].location = Vec3d(1024.0, 0.0, 700.0);
    TerrainSplinePointValues extra;
    extra.location = Vec3d(-500.0, 0.0, 0.0);
    REQUIRE(moved.points.TryPushBack(extra));
    const uint32 chosen[] = {2};
    const auto shape = [&]() noexcept {
        return scene
            .With([](TerrainSplinesComponent& value) noexcept { return value.ShapeRevision(); })
            .Value();
    };
    const uint64 revision = shape();
    REQUIRE(scene.With([&](TerrainSplinesComponent& value) noexcept {
        auto shown = value.PreviewForTool(moved, chosen, {});
        CHECK(value.HasToolPreview());
        return shown;
    }));
    SplineLineSink preview(owner.allocator);
    REQUIRE(scene.Draw(preview));
    REQUIRE(preview.points.Size() == 3);
    CHECK(preview.points[1].position == Vec3d(1024.0, 0.0, 700.0));
    // 고른 것도 받은 번호를 따른다.
    CHECK(!(preview.points[0].color == SplineLineSink::Selection));
    CHECK(preview.points[2].color == SplineLineSink::Selection);
    CHECK(shape() == revision);
    TerrainSplineNetwork kept;
    REQUIRE(scene.With(
        [&](TerrainSplinesComponent& value) noexcept { return value.CopyNetwork(kept); }));
    CHECK(kept.points.Size() == 2 && kept.points[1].location == Vec3d(1024.0, 0.0, 0.0));

    // 끝내면 앞의 그림이다. 도구를 꺼도 끝난다.
    REQUIRE(scene.With([](TerrainSplinesComponent& value) noexcept { value.EndToolPreview(); }));
    SplineLineSink after(owner.allocator);
    REQUIRE(scene.Draw(after));
    REQUIRE(after.points.Size() == 2);
    CHECK(after.points[0].color == SplineLineSink::Selection);
    REQUIRE(scene.With([&](TerrainSplinesComponent& value) noexcept {
        auto shown = value.PreviewForTool(moved, {}, {});
        value.HideForTool();
        CHECK(!value.HasToolPreview() && !value.IsShownForTool());
        return shown;
    }));
}

TEST(Terrain_SplinesComponentRebuildsChangedShape) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    SplineScene scene(owner);
    REQUIRE(scene.Ready());
    const auto firstSegmentPoint = [&]() noexcept -> const TerrainSplineCurvePoint* {
        const TerrainSplineCurvePoint* found = nullptr;
        (void)scene.With([&](TerrainSplinesComponent& value) noexcept {
            auto shape = value.Shape();
            found = shape ? shape.Value()->SegmentPoints(0).Data() : nullptr;
        });
        return found;
    };
    const auto revision = [&]() noexcept {
        return scene
            .With([](TerrainSplinesComponent& value) noexcept { return value.ShapeRevision(); })
            .Value();
    };
    const auto top = [&]() noexcept {
        return scene
            .With([](TerrainSplinesComponent& value) noexcept {
                const ComponentBounds bounds = value.Bounds();
                return bounds.origin.z + bounds.boxExtent.z;
            })
            .Value();
    };
    CHECK(top() == 0.0);
    const TerrainSplineCurvePoint* const first = firstSegmentPoint();
    REQUIRE(first != nullptr);
    CHECK(first->center == Vec3d(0.0, 0.0, 0.0));
    const uint64 built = revision();
    CHECK(firstSegmentPoint() != nullptr && revision() == built);

    // 점을 옮기면 다음에 물을 때 새 모양이고 상자도 새 것이다.
    REQUIRE(
        scene.world.With<TerrainSplinePoint>(scene.start, [](TerrainSplinePoint& point) noexcept {
            point.location = Vec3d(0.0, 0.0, 50.0);
        }));
    const TerrainSplineCurvePoint* const moved = firstSegmentPoint();
    REQUIRE(moved != nullptr);
    CHECK(moved->center == Vec3d(0.0, 0.0, 50.0));
    CHECK(revision() == built + 1 && top() == 50.0);

    // 비우면 상자는 원점이고 그릴 것이 없다.
    REQUIRE(scene.With([&](TerrainSplinesComponent& value) noexcept -> Result<void> {
        ObjectRegistry& objects = scene.world.Objects();
        if (auto cleared =
                objects.ClearReferences(scene.world.Access(), scene.component, value.segments);
            !cleared) {
            return cleared;
        }

        return objects.ClearReferences(scene.world.Access(), scene.component, value.points);
    }));
    SplineLineSink sink(owner.allocator);
    REQUIRE(scene.Draw(sink));
    CHECK(sink.lines.IsEmpty() && sink.points.IsEmpty());
    REQUIRE(scene.With([](TerrainSplinesComponent& value) noexcept {
        CHECK(value.Bounds().boxExtent == Vec3d());
    }));
}

TEST(Terrain_SplinesComponentWarnsOnceAboutMissingPoints) {
    TerrainTestLogs logs;
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    SplineScene scene(owner);
    REQUIRE(scene.Ready());
    // 끝을 비운 segment는 빼고 점 둘은 그린다.
    REQUIRE(scene.world.With<TerrainSplineSegment>(
        scene.segment, [&](TerrainSplineSegment& value) noexcept {
            return scene.world.Objects().SetReference(scene.world.Access(), scene.segment,
                                                      value.end.point, ObjectHandle{});
        }));
    for (uint32 frame = 0; frame < 3; ++frame) {
        SplineLineSink sink(owner.allocator);
        REQUIRE(scene.Draw(sink));
        CHECK(sink.points.Size() == 2 && sink.lines.Size() == 2);
    }

    CHECK(logs.Warnings() == 1);

    // 유한하지 않은 값도 프레임마다 알리지 않는다.
    REQUIRE(scene.world.With<TerrainSplinePoint>(scene.end, [](TerrainSplinePoint& point) noexcept {
        point.width = platform::BitCast<float>(0x7fc00000u);
    }));
    for (uint32 frame = 0; frame < 3; ++frame) {
        SplineLineSink sink(owner.allocator);
        REQUIRE(scene.Draw(sink));
        CHECK(sink.points.Size() == 1 && sink.lines.Size() == 1);
    }

    CHECK(logs.Warnings() == 2);
}

TEST(Terrain_SplinesComponentSkipsGoneObjects) {
    TerrainTestLogs logs;
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    SplineScene scene(owner);
    REQUIRE(scene.Ready());
    // 목록에 없는 점에 이은 segment, 빈 자리, 목록에 남은 채 없어진 점과 segment다.
    const ObjectHandle loose = MakeSplineObject<TerrainSplinePoint>(scene.world, scene.component);
    REQUIRE(!loose.IsNull());
    REQUIRE(
        !AddSplineSegment(scene.world, scene.component, scene.start, loose, 1.0f, -1.0f).IsNull());
    const ObjectHandle gone =
        AddSplineSegment(scene.world, scene.component, scene.start, scene.end, 1.0f, -1.0f);
    REQUIRE(!gone.IsNull());
    REQUIRE(scene.With([&](TerrainSplinesComponent& value) noexcept {
        return scene.world.Objects().AddReference(scene.world.Access(), scene.component,
                                                  value.points, ObjectHandle{});
    }));
    REQUIRE(scene.world.Objects().RequestDestroy(scene.world.Access(), scene.end));
    REQUIRE(scene.world.Objects().RequestDestroy(scene.world.Access(), gone));

    TerrainSplineNetwork network;
    REQUIRE(scene.With(
        [&](TerrainSplinesComponent& value) noexcept { return value.CopyNetwork(network); }));
    REQUIRE(network.points.Size() == 3 && network.segments.Size() == 3);
    CHECK(!network.points[0].isMissing);
    CHECK(network.points[1].isMissing && network.points[2].isMissing);
    CHECK(network.segments[0].endPoint == 1);
    CHECK(network.segments[1].startPoint == 0);
    CHECK(network.segments[1].endPoint == TerrainSplineSegmentValues::NoPoint);
    CHECK(network.segments[2].startPoint == TerrainSplineSegmentValues::NoPoint);

    // 남은 점 하나만 그린다.
    SplineLineSink sink(owner.allocator);
    REQUIRE(scene.Draw(sink));
    CHECK(sink.points.Size() == 1 && sink.lines.Size() == 1);
    CHECK(logs.Warnings() == 1);
}

TEST(Terrain_SplinesComponentStaysOutOfGames) {
    TerrainTestWorld owner(WorldKind::Game);
    REQUIRE(owner.Ready());
    auto actor = owner.world->SpawnActor<Actor>();
    REQUIRE(actor);
    CHECK(owner.world->AddComponent<TerrainSplinesComponent>(actor.Value()).Error() ==
          ErrorCode::Unsupported);
}

} // namespace rocks::test::terrain_splines_component_tests_file
