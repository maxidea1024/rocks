// component 크기를 바꿀 때 spline을 옮기는 시험이다(Docs/Design/Terrain 8.12.6절, 8.12.8절 — 에디터
// 데이터 빌드): World의 자리와 폭, 돌리고 키운 지형, 손상된 점, 실패하면 옛 지형 그대로.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::resize_spline_tests_file {

namespace {

constexpr double RoadTolerance = 1.0e-6;
constexpr float RoadWidth = 25.0f;

// World에서 본 점 하나다.
struct RoadPoint {
    Vec3d location;
    Vec3d right;
    float falloff = 0.0f;
};

bool RoadNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= RoadTolerance;
}

// 세 점과 두 segment를 놓는다.
bool PlaceRoad(World& world, ObjectHandle owner) noexcept {
    auto edit = TerrainSplineEdit::Open(world, owner, nullptr);
    if (!edit) {
        return false;
    }

    TerrainSplinePointValues values;
    values.width = RoadWidth;
    for (const Vec3d& location :
         {Vec3d(10.0, 20.0, 5.0), Vec3d(310.0, 40.0, -15.0), Vec3d(420.0, 260.0, 30.0)}) {
        values.location = location;
        values.sideFalloff += 100.0f;
        if (!edit.Value().AddPoint(values)) {
            return false;
        }
    }

    TerrainDiscardChangeSink sink;
    return edit.Value().Join(0, 1) && edit.Value().Join(1, 2) && edit.Value().Apply(sink);
}

bool ReadRoad(World& world, ObjectHandle owner, Array<RoadPoint>& out,
              TerrainSplineNetwork& network) noexcept {
    out.Clear();
    auto edit = TerrainSplineEdit::Open(world, owner, nullptr);
    if (!edit) {
        return false;
    }

    const Mat4d& toWorld = edit.Value().ComponentToWorld();
    for (const TerrainSplinePointValues& point : edit.Value().Network().points) {
        const RoadPoint seen{toWorld.TransformPoint(point.location),
                             toWorld.TransformVector(Vec3d(0.0, double{point.width}, 0.0)),
                             point.sideFalloff};
        if (!out.TryPushBack(seen)) {
            return false;
        }
    }

    return network.TryCopyFrom(edit.Value().Network()).IsOk();
}

bool TurnTerrain(World& world, ObjectHandle owner, const Transform& frame) noexcept {
    auto root =
        world.With<Actor>(owner, [](Actor& actor) noexcept { return actor.RootComponent(); });
    return root && world
                       .With<SceneComponent>(root.Value(),
                                             [&](SceneComponent& component) noexcept {
                                                 return component.SetRelativeTransform(frame);
                                             })
                       .IsOk();
}

} // namespace

// 어느 방식이든 World의 자리와 폭이 같고 새 객체다. 놓은 뒤에 지형을 돌리고 키워도 같다.
TEST(Terrain_ResizeMovesSplines) {
    for (const TerrainResizeMode mode :
         {TerrainResizeMode::Expand, TerrainResizeMode::Clip, TerrainResizeMode::Resample}) {
        SculptScene scene(3, 2, true);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        REQUIRE(PlaceRoad(world, scene.owner));
        REQUIRE(TurnTerrain(world, scene.owner,
                            Transform(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion(),
                                      Vec3d(70.0, -40.0, 12.0), Vec3d(200.0, 300.0, 50.0))));
        Array<RoadPoint> before(TerrainAllocator());
        Array<RoadPoint> after(TerrainAllocator());
        TerrainSplineNetwork old;
        TerrainSplineNetwork moved;
        REQUIRE(ReadRoad(world, scene.owner, before, old));
        REQUIRE(before.Size() == 3);
        const ObjectHandle oldComponent = TerrainSplinesComponent::Find(world, scene.owner);

        TerrainDiscardChangeSink sink;
        auto resized = ResizeTerrain(
            world, scene.guid,
            TerrainResize{.subsectionSizeQuads = 15, .numSubsections = 1, .mode = mode}, sink);
        REQUIRE(resized && world.Settle());
        CHECK(TerrainSplinesComponent::Find(world, resized.Value()) != oldComponent);
        REQUIRE(ReadRoad(world, resized.Value(), after, moved));
        REQUIRE(after.Size() == 3);
        for (usize index = 0; index < after.Size(); ++index) {
            CHECK(RoadNear(after[index].location, before[index].location));
            CHECK(RoadNear(after[index].right, before[index].right));
            CHECK(after[index].falloff == before[index].falloff);
        }

        // 값은 바꾸지 않고 자리만 맞춘다.
        CHECK(moved.IsSame(old));
        CHECK(scene.logs.ToolErrors() == 0 && scene.logs.ToolWarnings() == 0);
    }
}

// 손상된 점과 거기 이어진 segment는 빼고 옮기며 알린다.
TEST(Terrain_ResizeSkipsBrokenSplines) {
    SculptScene scene(2, 2, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    REQUIRE(PlaceRoad(world, scene.owner));
    auto edit = TerrainSplineEdit::Open(world, scene.owner, nullptr);
    REQUIRE(edit);
    REQUIRE(world.With<TerrainSplinePoint>(
        edit.Value().PointAt(2), [](TerrainSplinePoint& point) noexcept {
            point.location.x = platform::PlatformMath::Infinity<double>();
        }));
    TerrainDiscardChangeSink sink;
    auto resized = ResizeTerrain(world, scene.guid,
                                 TerrainResize{.subsectionSizeQuads = 15,
                                               .numSubsections = 1,
                                               .mode = TerrainResizeMode::Expand},
                                 sink);
    REQUIRE(resized);
    auto moved = TerrainSplineEdit::Open(world, resized.Value(), nullptr);
    REQUIRE(moved);
    CHECK(moved.Value().Network().points.Size() == 2);
    CHECK(moved.Value().Network().segments.Size() == 1);
    CHECK(scene.logs.ToolWarnings() == 1 && scene.logs.ToolErrors() == 0);
}

// spline을 옮기지 못하면 새 지형을 없애고 옛 지형을 남긴다.
TEST(Terrain_ResizeKeepsOldWithoutSplines) {
    // spline 객체를 만들지 못하는 sink다.
    class PointlessSink final : public TerrainChangeSink {
    public:
        Result<void> RecordChange(const TerrainChangeRecord&) noexcept override {
            return Result<void>::Success();
        }

        Result<void> RecordLayerEntry(const TerrainLayerEntryRecord&) noexcept override {
            return Result<void>::Success();
        }

        Result<ObjectHandle> CreateSubobject(World&, ObjectHandle, TypeId,
                                             StringView) noexcept override {
            return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
        }
    };

    SculptScene scene(2, 2, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    REQUIRE(PlaceRoad(world, scene.owner));
    PointlessSink sink;
    const auto resized = ResizeTerrain(world, scene.guid,
                                       TerrainResize{.subsectionSizeQuads = 15,
                                                     .numSubsections = 1,
                                                     .mode = TerrainResizeMode::Expand},
                                       sink);
    CHECK(!resized && resized.Error() == ErrorCode::Unsupported);
    REQUIRE(world.Settle());
    CHECK(scene.Subsystem().InfoCount() == 1);
    CHECK(PartsInfo(world, scene.guid)->ComponentCount() == 4);
    Array<RoadPoint> kept(TerrainAllocator());
    TerrainSplineNetwork network;
    REQUIRE(ReadRoad(world, scene.owner, kept, network));
    CHECK(kept.Size() == 3);
}

} // namespace rocks::test::terrain_sculpt_world::resize_spline_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
