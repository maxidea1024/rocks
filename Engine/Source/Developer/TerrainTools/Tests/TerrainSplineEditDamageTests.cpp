// 손상된 spline을 고치는 시험이다(Docs/Design/Terrain 8.12.4절 — 에디터 데이터 빌드): 목록에 거듭
// 든 객체, 목록에 없는 점을 가리키는 끝, 빈 자리, 없는 점을 잃은 segment.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TestSupport/Test.h>

#include "../../../Runtime/Terrain/Tests/TerrainSplineTestSupport.h"
#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_spline_edit_damage_tests_file {

using namespace rocks::test::terrain_edit_layer_ops;
using namespace rocks::test::terrain_spline;

namespace {

constexpr uint32 DamagePoints = 3;
constexpr double DamageSpacing = 30.0;

// 한 줄로 이은 점 셋과 segment 둘이 있는 장면이다.
struct DamageScene {
    DamageScene() noexcept {
        auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner, nullptr);
        if (!scene.ready || !opened) {
            return;
        }

        TerrainSplineEdit& edit = opened.Value();
        for (uint32 index = 0; index < DamagePoints; ++index) {
            TerrainSplinePointValues values;
            values.location.x = static_cast<double>(index) * DamageSpacing;
            if (!edit.AddPoint(values) || (index > 0 && !edit.Join(index - 1, index))) {
                return;
            }
        }

        TerrainDiscardChangeSink sink;
        if (!edit.Apply(sink)) {
            return;
        }

        for (uint32 index = 0; index < DamagePoints; ++index) {
            points[index] = edit.PointAt(index);
        }

        segments[0] = edit.SegmentAt(0);
        segments[1] = edit.SegmentAt(1);
        component = TerrainSplinesComponent::Find(scene.GetWorld(), scene.owner);
        ready = !component.IsNull();
    }

    World& GetWorld() noexcept {
        return scene.GetWorld();
    }

    Result<TerrainSplineEdit> Open() noexcept {
        return TerrainSplineEdit::Open(GetWorld(), scene.owner, nullptr);
    }

    // change(objects, access, component)로 목록을 바로 고친다.
    template <class Change>
    bool Damage(const Change& change) noexcept {
        return GetWorld()
            .With<TerrainSplinesComponent>(
                component,
                [&](TerrainSplinesComponent& value) noexcept -> Result<void> {
                    return change(GetWorld().Objects(), GetWorld().Access(), value);
                })
            .IsOk();
    }

    bool IsAlive(ObjectHandle object) noexcept {
        return GetWorld().With<Object>(object, [](Object&) noexcept {}).IsOk();
    }

    ObjectHandle StartPoint(ObjectHandle segment) noexcept {
        auto point = GetWorld().With<TerrainSplineSegment>(
            segment,
            [](TerrainSplineSegment& value) noexcept { return value.start.point.Handle(); });
        CHECK(point);
        return point ? point.Value() : ObjectHandle{};
    }

    OpsScene scene;
    ObjectHandle component;
    ObjectHandle points[DamagePoints];
    ObjectHandle segments[2];
    bool ready = false;
};

} // namespace

// 거듭 든 객체는 첫째만 쓴다. 하나를 지우면 객체가 한 번만 없어지고, 쓴 목록에서 거듭 든 것이
// 빠진다.
TEST(Terrain_SplineEditIgnoresRepeats) {
    DamageScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Damage([&](ObjectRegistry& objects, const ObjectAccessContext& access,
                             TerrainSplinesComponent& component) noexcept {
        if (auto added =
                objects.AddReference(access, scene.component, component.points, scene.points[1]);
            !added) {
            return added;
        }

        return objects.AddReference(access, scene.component, component.segments, scene.segments[0]);
    }));
    TerrainDiscardChangeSink sink;
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    REQUIRE(edit.Network().points.Size() == 4 && edit.Network().segments.Size() == 3);
    CHECK(!edit.HasPoint(3) && !edit.HasSegment(2));
    CHECK(edit.PointAt(3).IsNull() && edit.SegmentAt(2).IsNull());
    CHECK(edit.FindPoint(scene.points[1]) == 1 && edit.FindSegment(scene.segments[0]) == 0);
    auto nothing = edit.Apply(sink);
    CHECK(nothing && !nothing.Value());

    auto again = scene.Open();
    REQUIRE(again);
    REQUIRE(again.Value().DeletePoint(1, false, false));
    REQUIRE(again.Value().Apply(sink));
    CHECK(!scene.IsAlive(scene.points[1]) && !scene.IsAlive(scene.segments[0]));
    CHECK(scene.IsAlive(scene.points[0]) && scene.IsAlive(scene.points[2]));
    auto now = scene.Open();
    REQUIRE(now);
    CHECK(now.Value().Network().points.Size() == 2 && now.Value().Network().segments.IsEmpty());
    CHECK(now.Value().HasPoint(0) && now.Value().HasPoint(1));
    CHECK(scene.scene.logs.ToolErrors() == 0);
}

// 목록에 없는 점은 없는 점으로 읽지만, 다른 값을 고칠 때 그 참조를 지우지 않는다.
TEST(Terrain_SplineEditKeepsUnlistedPoint) {
    DamageScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Damage([&](ObjectRegistry& objects, const ObjectAccessContext& access,
                             TerrainSplinesComponent& component) noexcept {
        return objects.RemoveReferenceAt(access, scene.component, component.points, 0);
    }));
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    REQUIRE(edit.Network().points.Size() == 2 && edit.HasSegment(0));
    CHECK(edit.Network().segments[0].startPoint == TerrainSplineEdit::NoIndex);
    TerrainSplineSegmentValues values = edit.Network().segments[0];
    values.layerName = scene.scene.fixture.Intern("Grass");
    values.endTangentLength = -5.0f;
    REQUIRE(edit.SetSegment(0, values));
    TerrainDiscardChangeSink sink;
    REQUIRE(edit.Apply(sink));
    CHECK(scene.StartPoint(scene.segments[0]) == scene.points[0]);
    auto now = scene.Open();
    REQUIRE(now);
    CHECK(now.Value().Network().segments[0].layerName == values.layerName);
    CHECK(now.Value().Network().segments[0].endTangentLength == -5.0f);
    // 점이 없는 segment도 지울 수 있다.
    REQUIRE(now.Value().DeleteSegment(0, true));
    REQUIRE(now.Value().Apply(sink));
    CHECK(!scene.IsAlive(scene.segments[0]) && scene.IsAlive(scene.points[1]));
    CHECK(scene.scene.logs.ToolErrors() == 0);
}

// 없어진 객체의 자리는 비어 있고, 다음에 목록을 쓸 때 빠진다.
TEST(Terrain_SplineEditDropsGoneObjects) {
    DamageScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    // 목록과 segment가 쥔 채로 없앤 객체다.
    REQUIRE(world.Objects().Discard(world.Access(), scene.points[1]));
    auto opened = scene.Open();
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    REQUIRE(edit.Network().points.Size() == 3 && edit.Network().segments.Size() == 2);
    CHECK(!edit.HasPoint(1) && edit.HasSegment(0) && edit.HasSegment(1));
    CHECK(edit.Split(0, Vec3d()).Error() == ErrorCode::InvalidArgument);
    CHECK(!edit.CanJoinNeighbors(0));
    REQUIRE(edit.DeleteSegment(0, false) && edit.DeleteSegment(1, false));
    TerrainDiscardChangeSink sink;
    REQUIRE(edit.Apply(sink));
    auto now = scene.Open();
    REQUIRE(now);
    CHECK(now.Value().Network().points.Size() == 2 && now.Value().Network().segments.IsEmpty());
    CHECK(now.Value().PointAt(0) == scene.points[0] && now.Value().PointAt(1) == scene.points[2]);
    CHECK(scene.scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_spline_edit_damage_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
