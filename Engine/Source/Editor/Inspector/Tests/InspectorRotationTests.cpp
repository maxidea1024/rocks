#include "InspectorTestFixture.h"

#include "../Private/InspectorActorLayout.h"

#include <Base/Compiler.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Inspector/InspectorClassLayout.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

#include <Base/InitializerList.h>

// Inspector quaternion 행 회전 편집 시험이다(Docs/Design/RocksStrata 29장 ST6d2b — 창 없이): 회전
// 끌기 단계 여럿 뒤 undo 하나·제목 "Set Rotation", 끌기 중 다른 쓰기 Busy, 취소·제자리 놓기는
// 시작 값·기록 없음, 대상마다 다른 회전의 축 하나 확정은 다른 축을 대상마다 그대로 둔다, Pitch 90을
// 넘나드는 끌기에 Euler 뒤집힘 없음, 회전 행이 아닌 행·끌기 없는 갱신 오류.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_rotation_tests_file {

using editor::FieldHandle;
using editor::InspectorClassLayouts;
using editor::InspectorRotationAxis;
using editor::InspectorSource;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorActor;

namespace {

// Euler·quaternion 왕복 비교 허용 오차다(도·성분).
constexpr double RotationTolerance = 1e-6;

bool Near(double left, double right) noexcept {
    const double difference = left - right;
    return difference <= RotationTolerance && difference >= -RotationTolerance;
}

// 같은 회전인지다(q와 -q는 같은 회전 — 내적 절댓값이 1).
bool SameRotation(const Quatd& left, const Quatd& right) noexcept {
    const double dot = left.x * right.x + left.y * right.y + left.z * right.z + left.w * right.w;
    return Near(dot < 0 ? -dot : dot, 1.0);
}

// 루트 SceneComponent를 가진 시험 Actor를 만들고 루트 상대 회전을 둔다(root에 루트를 준다).
ObjectHandle MakeRotatedActor(Fixture& fixture, const Rotator<double>& rotation,
                              ObjectHandle& root) noexcept {
    auto actor = fixture.world->SpawnActor<InspectorActor>();
    if (!actor) {
        return {};
    }

    auto added = fixture.world->AddComponent<SceneComponent>(actor.Value());
    if (!added) {
        return {};
    }

    root = added.Value();
    auto rooted = fixture.world->With<Actor>(
        actor.Value(), [&](Actor& value) noexcept { return value.SetRootComponent(root); });
    auto turned = fixture.world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeRotation(rotation.ToQuaternion());
    });
    return rooted && turned ? actor.Value() : ObjectHandle{};
}

Quatd RootRotation(Fixture& fixture, ObjectHandle root) noexcept {
    Quatd rotation{};
    (void)fixture.world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        rotation = scene.RelativeTransform().rotation;
        return Result<void>::Success();
    });
    return rotation;
}

// Transform 구획 행(0 Location·1 Rotation·2 Scale)이다.
struct TransformRows {
    uint64 location = 0;
    uint64 rotation = 0;
};

TransformRows FindTransformRows(const InspectorSource& source) noexcept {
    if (source.RootCount() == 0) {
        return {};
    }

    const uint64 transform = source.RootKey(0);
    if (Describe(source, transform).displayName.text.SourcePattern() != StringView("Transform") ||
        source.ChildCount(transform) < 3) {
        return {};
    }

    return TransformRows{.location = source.ChildKey(transform, 0),
                         .rotation = source.ChildKey(transform, 1)};
}

FieldValue Float64Value(Allocator& allocator, double number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float64;
    value.float64 = number;
    return value;
}

} // namespace

TEST(InspectorRotation_DragIsOneUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const Rotator<double> start(10.0, 20.0, 30.0);
    const ObjectHandle actor = MakeRotatedActor(fixture, start, root);
    REQUIRE(!actor.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const TransformRows rows = FindTransformRows(source);
    REQUIRE(rows.rotation != 0);
    const FieldHandle rotation = source.Handle(rows.rotation);

    // 끌기 단계마다 쓰고(시작 Euler의 Yaw만 바꾼다) 끝은 undo 하나다.
    auto begun = rotation.BeginRotationDrag();
    REQUIRE(begun.IsOk());
    REQUIRE(begun.Value().IsSuccess());
    CHECK(rotation.IsDragging());
    for (const double yaw : {30.0, 40.0, 50.0}) {
        auto step = rotation.UpdateRotationDrag(InspectorRotationAxis::Yaw, yaw);
        REQUIRE(step.IsOk());
        CHECK(step.Value().IsSuccess());
        CHECK(SameRotation(RootRotation(fixture, root),
                           Rotator<double>(10.0, yaw, 30.0).ToQuaternion()));
    }

    // 끌기 중 다른 쓰기는 Busy다.
    auto busy = source.Handle(rows.location).Child("x").Set(Float64Value(fixture.allocator, 1.0));
    REQUIRE(!busy.IsOk());
    CHECK(busy.Error() == ErrorCode::Busy);
    auto second = rotation.SetRotationAxis(InspectorRotationAxis::Roll, 5.0);
    REQUIRE(!second.IsOk());
    CHECK(second.Error() == ErrorCode::Busy);

    auto committed = rotation.CommitRotationDrag(InspectorRotationAxis::Yaw, 70.0);
    REQUIRE(committed.IsOk());
    CHECK(committed.Value().IsSuccess());
    CHECK(!rotation.IsDragging());
    CHECK(SameRotation(RootRotation(fixture, root),
                       Rotator<double>(10.0, 70.0, 30.0).ToQuaternion()));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Rotation"));

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(SameRotation(RootRotation(fixture, root), start.ToQuaternion()));
}

TEST(InspectorRotation_CancelAndUnmovedDragLeaveNoRecord) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const Rotator<double> start(10.0, 20.0, 30.0);
    const ObjectHandle actor = MakeRotatedActor(fixture, start, root);
    REQUIRE(!actor.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const FieldHandle rotation = source.Handle(FindTransformRows(source).rotation);
    REQUIRE(rotation.IsValid());

    // 취소는 시작 값으로 돌리고 기록이 없다.
    REQUIRE(rotation.BeginRotationDrag().IsOk());
    REQUIRE(rotation.UpdateRotationDrag(InspectorRotationAxis::Roll, 90.0).IsOk());
    auto cancelled = rotation.CancelDrag();
    REQUIRE(cancelled.IsOk());
    CHECK(cancelled.Value().IsSuccess());
    CHECK(!rotation.IsDragging());
    CHECK(SameRotation(RootRotation(fixture, root), start.ToQuaternion()));
    CHECK(fixture.History().UndoCount() == 0);

    // 시작 각(칸이 보이는 각 — 같은 변환)으로 놓은 끌기(제자리)도 기록이 없다.
    Optional<double> shown[editor::InspectorRotationAxisCount];
    REQUIRE(rotation.ReadRotationAxes(shown).IsOk());
    REQUIRE(shown[static_cast<uint32>(InspectorRotationAxis::Roll)].HasValue());
    REQUIRE(rotation.BeginRotationDrag().IsOk());
    REQUIRE(rotation.UpdateRotationDrag(InspectorRotationAxis::Roll, 45.0).IsOk());
    auto unmoved = rotation.CommitRotationDrag(
        InspectorRotationAxis::Roll, *shown[static_cast<uint32>(InspectorRotationAxis::Roll)]);
    REQUIRE(unmoved.IsOk());
    CHECK(!rotation.IsDragging());
    CHECK(SameRotation(RootRotation(fixture, root), start.ToQuaternion()));
    CHECK(fixture.History().UndoCount() == 0);
}

TEST(InspectorRotation_AxisEditKeepsOtherAxesPerTarget) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle firstRoot;
    ObjectHandle secondRoot;
    const ObjectHandle first =
        MakeRotatedActor(fixture, Rotator<double>(10.0, 20.0, 30.0), firstRoot);
    const ObjectHandle second =
        MakeRotatedActor(fixture, Rotator<double>(40.0, 50.0, 60.0), secondRoot);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const FieldHandle rotation = source.Handle(FindTransformRows(source).rotation);
    REQUIRE(rotation.IsValid());

    // 축 하나 확정은 대상마다 그 축만 바꾼다(Transaction 하나 — 29.7절 한계를 푼다).
    auto set = rotation.SetRotationAxis(InspectorRotationAxis::Yaw, 90.0);
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    CHECK(SameRotation(RootRotation(fixture, firstRoot),
                       Rotator<double>(10.0, 90.0, 30.0).ToQuaternion()));
    CHECK(SameRotation(RootRotation(fixture, secondRoot),
                       Rotator<double>(40.0, 90.0, 60.0).ToQuaternion()));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Rotation"));

    // 모든 대상이 이미 그 각이면 명령이 없다.
    REQUIRE(rotation.SetRotationAxis(InspectorRotationAxis::Yaw, 90.0).IsOk());
    CHECK(fixture.History().UndoCount() == 1);

    // 끌기도 대상마다 자기 시작 회전에서 그 축만 바꾼다.
    REQUIRE(rotation.BeginRotationDrag().IsOk());
    REQUIRE(rotation.UpdateRotationDrag(InspectorRotationAxis::Pitch, 15.0).IsOk());
    auto committed = rotation.CommitRotationDrag(InspectorRotationAxis::Pitch, 25.0);
    REQUIRE(committed.IsOk());
    CHECK(committed.Value().IsSuccess());
    CHECK(SameRotation(RootRotation(fixture, firstRoot),
                       Rotator<double>(25.0, 90.0, 30.0).ToQuaternion()));
    CHECK(SameRotation(RootRotation(fixture, secondRoot),
                       Rotator<double>(25.0, 90.0, 60.0).ToQuaternion()));
    CHECK(fixture.History().UndoCount() == 2);

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(SameRotation(RootRotation(fixture, secondRoot),
                       Rotator<double>(40.0, 90.0, 60.0).ToQuaternion()));
}

TEST(InspectorRotation_DragAcrossPitch90KeepsEuler) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor = MakeRotatedActor(fixture, Rotator<double>(80.0, 30.0, 20.0), root);
    REQUIRE(!actor.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const FieldHandle rotation = source.Handle(FindTransformRows(source).rotation);
    REQUIRE(rotation.IsValid());

    // Pitch 90을 넘었다 돌아와도 Yaw·Roll은 시작 값이다(단계마다 quaternion을 다시 읽어 Euler로
    // 바꾸면 90 너머에서 Yaw·Roll이 180 뒤집힌다).
    REQUIRE(rotation.BeginRotationDrag().IsOk());
    for (const double pitch : {85.0, 89.9, 95.0, 100.0, 88.0}) {
        REQUIRE(rotation.UpdateRotationDrag(InspectorRotationAxis::Pitch, pitch).IsOk());
    }

    REQUIRE(rotation.CommitRotationDrag(InspectorRotationAxis::Pitch, 70.0).IsOk());
    CHECK(SameRotation(RootRotation(fixture, root),
                       Rotator<double>(70.0, 30.0, 20.0).ToQuaternion()));
    CHECK(fixture.History().UndoCount() == 1);
}

TEST(InspectorRotation_Errors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor = MakeRotatedActor(fixture, Rotator<double>(0.0, 0.0, 0.0), root);
    REQUIRE(!actor.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const TransformRows rows = FindTransformRows(source);
    REQUIRE(rows.rotation != 0);

    // quaternion 행이 아니면 Unsupported, 끌기 없는 갱신·확정은 WrongContext다.
    auto vector = source.Handle(rows.location).SetRotationAxis(InspectorRotationAxis::Yaw, 1.0);
    REQUIRE(!vector.IsOk());
    CHECK(vector.Error() == ErrorCode::Unsupported);
    const FieldHandle rotation = source.Handle(rows.rotation);
    auto idle = rotation.UpdateRotationDrag(InspectorRotationAxis::Yaw, 1.0);
    REQUIRE(!idle.IsOk());
    CHECK(idle.Error() == ErrorCode::WrongContext);

    // 보통 끌기 중 회전 끌기는 Busy, 회전 끌기를 보통 끌기 갱신으로 끝낼 수 없다.
    const FieldHandle x = source.Handle(rows.location).Child("x");
    REQUIRE(x.BeginDrag().IsOk());
    auto blocked = rotation.BeginRotationDrag();
    REQUIRE(!blocked.IsOk());
    CHECK(blocked.Error() == ErrorCode::Busy);
    REQUIRE(x.CancelDrag().IsOk());
    REQUIRE(rotation.BeginRotationDrag().IsOk());
    auto wrong = rotation.UpdateDrag(Float64Value(fixture.allocator, 1.0));
    REQUIRE(!wrong.IsOk());
    CHECK(wrong.Error() == ErrorCode::WrongContext);
    REQUIRE(rotation.CancelDrag().IsOk());
    CHECK(fixture.History().UndoCount() == 0);
}

} // namespace inspector_rotation_tests_file

#endif
