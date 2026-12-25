// spline 조작 묶음 시험이다(Docs/Design/Terrain 8.12.4절, 8.12.8절 — 에디터 데이터 빌드):
// 조작마다의 값과 거부 까닭, World에 쓰기, component를 만드는 자리, 그사이 바뀐 spline의 거부,
// 중간에 실패한 쓰기의 정리.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

#include "../../../Runtime/Terrain/Tests/TerrainSplineTestSupport.h"
#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_spline_edit_tests_file {

using namespace rocks::test::terrain_edit_layer_ops;
using namespace rocks::test::terrain_spline;

namespace {

constexpr uint32 EditNone = TerrainSplineEdit::NoIndex;
constexpr double EditTolerance = 1.0e-3;
constexpr double EditFrame = 1.0 / 60.0;

bool EditNear(double left, double right) noexcept {
    return math::Abs(left - right) <= EditTolerance;
}

bool EditNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= EditTolerance;
}

TerrainSplinePointValues EditPoint(double x, double y, double z = 0.0) noexcept {
    TerrainSplinePointValues values;
    values.location = Vec3d(x, y, z);
    return values;
}

// 점을 더하고 번호를 준다. 실패하면 EditNone이다.
uint32 EditAdd(TerrainSplineEdit& edit, const TerrainSplinePointValues& values) noexcept {
    auto added = edit.AddPoint(values);
    CHECK(added);
    return added ? added.Value() : EditNone;
}

uint32 EditJoin(TerrainSplineEdit& edit, uint32 start, uint32 end) noexcept {
    auto joined = edit.Join(start, end);
    CHECK(joined);
    return joined ? joined.Value() : EditNone;
}

bool EditJoins(const TerrainSplineEdit& edit, uint32 segment, uint32 start, uint32 end) noexcept {
    const TerrainSplineSegmentValues& values = edit.Network().segments[segment];
    return values.startPoint == start && values.endPoint == end;
}

bool EditTangents(const TerrainSplineEdit& edit, uint32 segment, double start,
                  double end) noexcept {
    const TerrainSplineSegmentValues& values = edit.Network().segments[segment];
    return EditNear(static_cast<double>(values.startTangentLength), start) &&
           EditNear(static_cast<double>(values.endTangentLength), end);
}

// 정해 준 횟수를 넘으면 하위 객체를 만들지 못하는 sink다.
class EditLimitedSink final : public TerrainChangeSink {
public:
    explicit EditLimitedSink(usize limit) noexcept : limit_(limit) {
    }

    Result<void> RecordChange(const TerrainChangeRecord&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord&) noexcept override {
        return Result<void>::Success();
    }

    Result<ObjectHandle> CreateSubobject(World& world, ObjectHandle outer, TypeId type,
                                         StringView name) noexcept override {
        if (limit_ == 0) {
            return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
        }

        --limit_;
        return TerrainChangeSink::CreateSubobject(world, outer, type, name);
    }

private:
    usize limit_;
};

// component가 쥔 점과 segment의 수다.
struct EditCounts {
    usize points = 0;
    usize segments = 0;
};

EditCounts EditCountsOf(OpsScene& scene) noexcept {
    EditCounts counts;
    CHECK(scene.GetWorld().With<TerrainSplinesComponent>(
        TerrainSplinesComponent::Find(scene.GetWorld(), scene.owner),
        [&](TerrainSplinesComponent& component) noexcept {
            counts = {component.points.Size(), component.segments.Size()};
        }));
    return counts;
}

} // namespace

// 잇기는 거리만큼의 접선을 이웃 쪽으로 놓고, 옵션은 시작 점의 첫 segment에서 복사한다.
TEST(Terrain_SplineEditJoins) {
    OpsScene scene;
    REQUIRE(scene.ready);
    auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner, nullptr);
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    const uint32 a = EditAdd(edit, EditPoint(0.0, 0.0));
    const uint32 b = EditAdd(edit, EditPoint(10.0, 0.0));
    const uint32 c = EditAdd(edit, EditPoint(10.0, 20.0));
    REQUIRE(c == 2);
    CHECK(edit.CheckJoin(a, a) == TerrainSplineJoinRefusal::SamePoint);
    CHECK(edit.CheckJoin(a, 3) == TerrainSplineJoinRefusal::MissingPoint);
    CHECK(edit.CheckJoin(a, b) == TerrainSplineJoinRefusal::None);
    const uint32 first = EditJoin(edit, a, b);
    REQUIRE(first == 0);
    CHECK(EditJoins(edit, first, a, b) && EditTangents(edit, first, 10.0, -10.0));
    CHECK(edit.Network().segments[first].layerName.IsNone());
    CHECK(edit.CheckJoin(b, a) == TerrainSplineJoinRefusal::AlreadyJoined);
    CHECK(edit.Join(b, a).Error() == ErrorCode::InvalidArgument);
    CHECK(edit.Network().segments.Size() == 1);

    TerrainSplineSegmentValues options = edit.Network().segments[first];
    options.layerName = scene.fixture.Intern("Grass");
    options.raisesTerrain = false;
    options.startPoint = c;
    REQUIRE(edit.SetSegment(first, options));
    // 끝 점은 바뀌지 않는다.
    CHECK(EditJoins(edit, first, a, b));
    const uint32 second = EditJoin(edit, b, c);
    REQUIRE(second == 1);
    CHECK(EditTangents(edit, second, 20.0, 20.0));
    CHECK(edit.Network().segments[second].layerName == options.layerName);
    CHECK(!edit.Network().segments[second].raisesTerrain);
    CHECK(edit.Network().segments[second].lowersTerrain);
}

// 받을 수 없는 값과 없는 번호다. 거부하면 아무것도 바뀌지 않는다.
TEST(Terrain_SplineEditRefusesBadValues) {
    OpsScene scene;
    REQUIRE(scene.ready);
    auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner, nullptr);
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    TerrainSplinePointValues bad = EditPoint(0.0, 0.0);
    bad.width = 0.0f;
    CHECK(edit.AddPoint(bad).Error() == ErrorCode::InvalidArgument);
    const uint32 a = EditAdd(edit, EditPoint(0.0, 0.0));
    const uint32 b = EditAdd(edit, EditPoint(10.0, 0.0));
    const uint32 segment = EditJoin(edit, a, b);
    REQUIRE(segment == 0);
    CHECK(edit.SetPoint(a, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(edit.SetPoint(2, EditPoint(1.0, 1.0)).Error() == ErrorCode::NotFound);
    TerrainSplineSegmentValues values = edit.Network().segments[segment];
    values.endTangentLength = platform::PlatformMath::QuietNaN<float>();
    CHECK(edit.SetSegment(segment, values).Error() == ErrorCode::InvalidArgument);
    CHECK(edit.SetSegment(1, {}).Error() == ErrorCode::NotFound);
    CHECK(edit.Split(1, Vec3d()).Error() == ErrorCode::NotFound);
    const Vec3d lost(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0);
    CHECK(edit.Split(segment, lost).Error() == ErrorCode::InvalidArgument);
    CHECK(edit.DeletePoint(2, true, true).Error() == ErrorCode::NotFound);
    CHECK(edit.DeleteSegment(1, true).Error() == ErrorCode::NotFound);
    edit.Flip(1);
    edit.AutoRotate(2, true);
    edit.AutoFlipTangents(1);
    CHECK(edit.Network().points.Size() == 2 && edit.Network().segments.Size() == 1);
    CHECK(edit.Network().points[a] == EditPoint(0.0, 0.0));
    CHECK(EditTangents(edit, segment, 10.0, -10.0));
    CHECK(TerrainSplineEdit::Open(scene.GetWorld(), scene.component, nullptr).Error() ==
          ErrorCode::TypeMismatch);
}

// 나누기는 가까운 자리에 섞은 값의 점을 넣고, 새 segment를 바로 뒤에 둔다.
TEST(Terrain_SplineEditSplits) {
    OpsScene scene;
    REQUIRE(scene.ready);
    auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner, nullptr);
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    TerrainSplinePointValues start = EditPoint(0.0, 0.0);
    start.width = 10.0f;
    start.leftSideFalloffFactor = 0.0f;
    TerrainSplinePointValues end = EditPoint(30.0, 0.0);
    end.width = 40.0f;
    end.rotation.roll = 30.0;
    const uint32 a = EditAdd(edit, start);
    const uint32 b = EditAdd(edit, end);
    const uint32 c = EditAdd(edit, EditPoint(60.0, 0.0));
    REQUIRE(EditJoin(edit, a, b) == 0);
    TerrainSplineSegmentValues options = edit.Network().segments[0];
    options.layerName = scene.fixture.Intern("Grass");
    REQUIRE(edit.SetSegment(0, options));
    REQUIRE(EditJoin(edit, b, c) == 1);

    auto split = edit.Split(0, Vec3d(10.0, 5.0, 0.0));
    REQUIRE(split);
    const uint32 middle = split.Value();
    REQUIRE(middle == 3 && edit.Network().segments.Size() == 3);
    CHECK(EditJoins(edit, 0, a, middle) && EditTangents(edit, 0, 10.0, -10.0));
    CHECK(EditJoins(edit, 1, middle, b) && EditTangents(edit, 1, 20.0, -20.0));
    CHECK(EditJoins(edit, 2, b, c));
    CHECK(edit.Network().segments[1].layerName == options.layerName);
    const TerrainSplinePointValues& values = edit.Network().points[middle];
    CHECK(EditNear(values.location, Vec3d(10.0, 0.0, 0.0)));
    CHECK(EditNear(static_cast<double>(values.width), 20.0));
    CHECK(EditNear(static_cast<double>(values.leftSideFalloffFactor), 1.0 / 3.0));
    CHECK(EditNear(values.rotation.roll, 10.0));
    CHECK(EditNear(values.rotation.yaw, 0.0) && EditNear(values.rotation.pitch, 0.0));
}

// 이웃이 둘인 점은 지우면서 두 이웃을 이을 수 있다. 이미 이어진 이웃은 잇지 않는다.
TEST(Terrain_SplineEditDeletes) {
    OpsScene scene;
    REQUIRE(scene.ready);
    auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner, nullptr);
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    const uint32 a = EditAdd(edit, EditPoint(0.0, 0.0));
    const uint32 b = EditAdd(edit, EditPoint(10.0, 0.0));
    const uint32 c = EditAdd(edit, EditPoint(30.0, 0.0));
    REQUIRE(EditJoin(edit, a, b) == 0 && EditJoin(edit, b, c) == 1);
    CHECK(!edit.CanJoinNeighbors(a) && edit.CanJoinNeighbors(b));
    REQUIRE(edit.DeletePoint(b, true, false));
    CHECK(!edit.HasPoint(b) && edit.HasPoint(a) && edit.HasPoint(c));
    CHECK(edit.HasSegment(0) && !edit.HasSegment(1));
    CHECK(EditJoins(edit, 0, a, c) && EditTangents(edit, 0, 10.0, -20.0));
    CHECK(!edit.CanJoinNeighbors(b));

    // 세모의 한 점이다: 남은 두 점은 이미 이어졌다.
    const uint32 d = EditAdd(edit, EditPoint(15.0, 20.0));
    REQUIRE(EditJoin(edit, c, d) == 2 && EditJoin(edit, d, a) == 3);
    CHECK(!edit.CanJoinNeighbors(d));
    REQUIRE(edit.DeletePoint(d, true, true));
    CHECK(edit.HasSegment(0) && !edit.HasSegment(2) && !edit.HasSegment(3));
    CHECK(edit.HasPoint(a) && edit.HasPoint(c) && !edit.HasPoint(d));

    // 홀로 남은 점은 원할 때만 지운다.
    REQUIRE(edit.DeleteSegment(0, false));
    CHECK(edit.HasPoint(a) && edit.HasPoint(c) && !edit.HasSegment(0));
    REQUIRE(EditJoin(edit, a, c) == 4);
    REQUIRE(edit.DeletePoint(a, false, true));
    CHECK(!edit.HasPoint(a) && !edit.HasPoint(c) && !edit.HasSegment(4));
}

// 뒤집기, 자동 회전, 접선의 자동 뒤집기다.
TEST(Terrain_SplineEditTurns) {
    OpsScene scene;
    REQUIRE(scene.ready);
    for (const bool isForward : {false, true}) {
        auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner, nullptr);
        REQUIRE(opened);
        TerrainSplineEdit& edit = opened.Value();
        const uint32 a = EditAdd(edit, EditPoint(0.0, 0.0));
        const uint32 b = EditAdd(edit, EditPoint(10.0, 0.0));
        const uint32 c = EditAdd(edit, EditPoint(10.0, 10.0));
        REQUIRE(EditJoin(edit, a, b) == 0 && EditJoin(edit, b, c) == 1);
        // 들어오는 방향 0도와 나가는 방향 90도의 가운데다.
        edit.AutoRotate(b, isForward);
        const Rotator<double> turned = edit.Network().points[b].rotation;
        CHECK(EditNear(turned.yaw, 45.0) && EditNear(turned.pitch, 0.0));
        CHECK(EditNear(turned.roll, 0.0));
        CHECK(EditTangents(edit, 0, 10.0, -10.0) && EditTangents(edit, 1, 10.0, 10.0));
        // 이웃이 하나면 그쪽을 향한다.
        edit.AutoRotate(c, isForward);
        CHECK(EditNear(math::Abs(edit.Network().points[c].rotation.yaw), 90.0));

        TerrainSplineSegmentValues values = edit.Network().segments[0];
        values.startTangentLength = -10.0f;
        REQUIRE(edit.SetSegment(0, values));
        edit.AutoFlipTangents(0);
        CHECK(EditTangents(edit, 0, 10.0, -10.0));
        edit.Flip(0);
        CHECK(EditJoins(edit, 0, b, a) && EditTangents(edit, 0, -10.0, 10.0));

        const uint32 lone = EditAdd(edit, EditPoint(50.0, 50.0));
        edit.AutoRotate(lone, isForward);
        CHECK(edit.Network().points[lone] == EditPoint(50.0, 50.0));
    }
}

// 처음 쓸 때 component를 만들어 root에 붙이고 지형의 scale을 상쇄한다. 좌표는 묶음이 알려 준 것과
// 같다.
TEST(Terrain_SplineEditMakesComponent) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    auto root =
        world.With<Actor>(scene.owner, [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root);
    REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& component) noexcept {
        return component.SetRelativeScale(Vec3d(100.0, 100.0, 50.0));
    }));
    auto opened = TerrainSplineEdit::Open(world, scene.owner, nullptr);
    REQUIRE(opened);
    TerrainSplineEdit& edit = opened.Value();
    CHECK(edit.Network().points.IsEmpty());
    const Vec3d at(120.0, 340.0, 5.0);
    CHECK(EditNear(edit.ComponentToWorld().TransformPoint(at), at));
    TerrainDiscardChangeSink sink;
    auto nothing = edit.Apply(sink);
    REQUIRE(nothing);
    CHECK(!nothing.Value());
    CHECK(TerrainSplinesComponent::Find(world, scene.owner).IsNull());

    const uint32 a = EditAdd(edit, EditPoint(0.0, 0.0));
    const uint32 b = EditAdd(edit, EditPoint(300.0, 0.0));
    REQUIRE(EditJoin(edit, a, b) == 0);
    CHECK(edit.PointAt(a).IsNull() && edit.SegmentAt(0).IsNull());
    auto applied = edit.Apply(sink);
    REQUIRE(applied);
    CHECK(applied.Value());
    const ObjectHandle made = TerrainSplinesComponent::Find(world, scene.owner);
    REQUIRE(!made.IsNull());
    CHECK(world.With<TerrainSplinesComponent>(made, [&](TerrainSplinesComponent& value) noexcept {
        CHECK(value.Parent() == root.Value() && value.IsRegistered());
        CHECK(EditNear(value.WorldMatrix().TransformPoint(at), at));
        TerrainSplineNetwork network;
        REQUIRE(value.CopyNetwork(network));
        CHECK(network.IsSame(edit.Network()));
        REQUIRE(value.points.Size() == 2 && value.segments.Size() == 1);
        CHECK(value.points[b] == edit.PointAt(b) && value.segments[0] == edit.SegmentAt(0));
    }));
    CHECK(edit.FindPoint(edit.PointAt(b)) == b && edit.FindPoint({}) == EditNone);
    CHECK(edit.FindSegment(edit.SegmentAt(0)) == 0);
    CHECK(scene.Subsystem().SplineRequest(OpsTerrainGuid()) != 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 있던 객체는 그대로 두고 달라진 값만 쓴다. 나눈 segment는 목록에서도 바로 뒤고, 지운 객체는
// 없어진다.
TEST(Terrain_SplineEditAppliesChanges) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainDiscardChangeSink sink;
    ObjectHandle points[3];
    ObjectHandle segments[2];
    {
        auto opened = TerrainSplineEdit::Open(world, scene.owner, nullptr);
        REQUIRE(opened);
        TerrainSplineEdit& edit = opened.Value();
        for (uint32 index = 0; index < 3; ++index) {
            REQUIRE(EditAdd(edit, EditPoint(static_cast<double>(index) * 30.0, 0.0)) == index);
        }

        REQUIRE(EditJoin(edit, 0, 1) == 0 && EditJoin(edit, 1, 2) == 1);
        REQUIRE(edit.Apply(sink));
        for (uint32 index = 0; index < 3; ++index) {
            points[index] = edit.PointAt(index);
        }

        segments[0] = edit.SegmentAt(0);
        segments[1] = edit.SegmentAt(1);
    }

    {
        auto opened = TerrainSplineEdit::Open(world, scene.owner, nullptr);
        REQUIRE(opened);
        TerrainSplineEdit& edit = opened.Value();
        CHECK(edit.FindPoint(points[2]) == 2 && edit.FindSegment(segments[1]) == 1);
        TerrainSplinePointValues moved = edit.Network().points[0];
        moved.location.y = 7.0;
        moved.width = 25.0f;
        REQUIRE(edit.SetPoint(0, moved));
        auto split = edit.Split(0, Vec3d(15.0, 0.0, 0.0));
        REQUIRE(split);
        auto applied = edit.Apply(sink);
        REQUIRE(applied);
        CHECK(applied.Value());
        CHECK(edit.PointAt(0) == points[0] && edit.SegmentAt(0) == segments[0]);
        CHECK(edit.SegmentAt(2) == segments[1] && !edit.SegmentAt(1).IsNull());
        CHECK(world.With<TerrainSplinePoint>(points[0], [&](TerrainSplinePoint& point) noexcept {
            const auto kept = point.Values();
            CHECK(kept && kept.Value() == moved);
        }));
        auto again = TerrainSplineEdit::Open(world, scene.owner, nullptr);
        REQUIRE(again);
        CHECK(again.Value().Network().IsSame(edit.Network()));
        CHECK(again.Value().SegmentAt(1) == edit.SegmentAt(1));
    }

    {
        auto opened = TerrainSplineEdit::Open(world, scene.owner, nullptr);
        REQUIRE(opened);
        TerrainSplineEdit& edit = opened.Value();
        REQUIRE(edit.DeletePoint(1, false, true));
        REQUIRE(edit.Apply(sink));
        // 끝 점은 홀로 남아 함께 없어지고, 나눈 점은 첫 segment가 쥔다.
        const EditCounts counts = EditCountsOf(scene);
        CHECK(counts.points == 2 && counts.segments == 1);
        const auto ignore = [](Object&) noexcept {};
        CHECK(!world.With<Object>(points[1], ignore) && !world.With<Object>(points[2], ignore));
        CHECK(!world.With<Object>(segments[1], ignore));
        CHECK(world.With<Object>(segments[0], ignore) && world.With<Object>(points[0], ignore));
    }

    CHECK(scene.logs.ToolErrors() == 0);
}

// 연 뒤에 다른 조작이 spline을 바꿨으면 덮지 않는다.
TEST(Terrain_SplineEditRefusesStale) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainDiscardChangeSink sink;
    const auto open = [&]() noexcept {
        return TerrainSplineEdit::Open(world, scene.owner, nullptr);
    };
    auto early = open();
    auto first = open();
    REQUIRE(early && first);
    (void)EditAdd(early.Value(), EditPoint(5.0, 5.0));
    (void)EditAdd(first.Value(), EditPoint(0.0, 0.0));
    REQUIRE(first.Value().Apply(sink));
    // component가 그사이 생겼다.
    CHECK(early.Value().Apply(sink).Error() == ErrorCode::StaleHandle);

    auto late = open();
    auto second = open();
    auto idle = open();
    REQUIRE(late && second && idle);
    REQUIRE(second.Value().SetPoint(0, EditPoint(1.0, 0.0)));
    REQUIRE(second.Value().Apply(sink));
    REQUIRE(late.Value().SetPoint(0, EditPoint(2.0, 0.0)));
    CHECK(late.Value().Apply(sink).Error() == ErrorCode::StaleHandle);
    // 바꾼 것이 없으면 쓸 것도 없다.
    auto unchanged = idle.Value().Apply(sink);
    CHECK(unchanged && !unchanged.Value());
    auto now = open();
    REQUIRE(now);
    CHECK(now.Value().Network().points.Size() == 1);
    CHECK(now.Value().Network().points[0] == EditPoint(1.0, 0.0));
    CHECK(scene.logs.ToolErrors() == 2);
}

// 만들다 실패하면 만든 것을 모두 없애고 있던 것은 그대로다.
TEST(Terrain_SplineEditCleansFailedWrite) {
    for (const bool hasComponent : {false, true}) {
        // 점 둘과 segment 하나 가운데 몇을 만든 뒤 실패하는지다.
        for (usize limit = 0; limit < 3; ++limit) {
            OpsScene scene;
            REQUIRE(scene.ready);
            World& world = scene.GetWorld();
            if (hasComponent) {
                auto opened = TerrainSplineEdit::Open(world, scene.owner, nullptr);
                REQUIRE(opened);
                (void)EditAdd(opened.Value(), EditPoint(0.0, 50.0));
                TerrainDiscardChangeSink sink;
                REQUIRE(opened.Value().Apply(sink));
            }

            auto opened = TerrainSplineEdit::Open(world, scene.owner, nullptr);
            REQUIRE(opened);
            TerrainSplineEdit& edit = opened.Value();
            const uint32 a = EditAdd(edit, EditPoint(0.0, 0.0));
            const uint32 b = EditAdd(edit, EditPoint(10.0, 0.0));
            (void)EditJoin(edit, a, b);
            EditLimitedSink sink(limit);
            CHECK(edit.Apply(sink).Error() == ErrorCode::Unsupported);
            CHECK(scene.logs.ToolErrors() == 1);
            REQUIRE(world.Tick(EditFrame));
            const ObjectHandle component = TerrainSplinesComponent::Find(world, scene.owner);
            REQUIRE(component.IsNull() == !hasComponent);
            if (hasComponent) {
                const EditCounts counts = EditCountsOf(scene);
                CHECK(counts.points == 1 && counts.segments == 0);
            }
        }
    }
}

} // namespace rocks::test::terrain_spline_edit_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
