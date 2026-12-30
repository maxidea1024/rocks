#include "InspectorTestFixture.h"

#include "../Private/InspectorActorLayout.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorValueEditors.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <UiFramework/Application/Application.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

#include <Base/InitializerList.h>

// Inspector 배율 잠금 시험이다(Docs/Design/RocksStrata 29장 ST6d2c2 — 창 없이): 잠금 켜고 축 하나
// 확정은 대상마다 그 대상 비율로 다른 축을 맞춘다(Transaction 하나·제목 "Set Scale"), 옛 값이 0
// 근처면 다른 축은 그대로, 끌기는 시작 비율(0을 지나도)·undo 하나·취소·제자리 놓기 기록 없음,
// 잠금 끔·설정 없음은 그 축만, 이름 칸 잠금 버튼이 설정을 바꾼다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_scale_lock_tests_file {

using editor::FieldHandle;
using editor::InspectorClassLayouts;
using editor::InspectorPreferences;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorActor;
using inspector_test_fixture::InspectorTestShaper;

namespace {

// 배율 비교 허용 오차다.
constexpr double ScaleTolerance = 1e-9;
// 버튼 누름 시험의 화면 크기다.
constexpr Vec2 ScaleLockTestView{24, 24};

bool SameScale(const Vec3d& actual, const Vec3d& expected) noexcept {
    return math::Abs(actual.x - expected.x) <= ScaleTolerance &&
           math::Abs(actual.y - expected.y) <= ScaleTolerance &&
           math::Abs(actual.z - expected.z) <= ScaleTolerance;
}

// 루트 SceneComponent를 가진 시험 Actor를 만들고 루트 상대 배율을 둔다(root에 루트를 준다).
ObjectHandle MakeScaledActor(Fixture& fixture, const Vec3d& scale, ObjectHandle& root) noexcept {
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
    auto scaled = fixture.world->With<SceneComponent>(
        root, [&](SceneComponent& scene) noexcept { return scene.SetRelativeScale(scale); });
    return rooted && scaled ? actor.Value() : ObjectHandle{};
}

Vec3d RootScale(Fixture& fixture, ObjectHandle root) noexcept {
    Vec3d scale{};
    (void)fixture.world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        scale = scene.RelativeTransform().scale;
        return Result<void>::Success();
    });
    return scale;
}

// Transform 구획 행(0 Location·1 Rotation·2 Scale)이다.
struct TransformRows {
    uint64 location = 0;
    uint64 scale = 0;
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
                         .scale = source.ChildKey(transform, 2)};
}

FieldValue Float64Value(Allocator& allocator, double number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float64;
    value.float64 = number;
    return value;
}

// Actor 기본 배치와 설정을 쓰는 원본이다.
struct ScaleSource {
    explicit ScaleSource(Fixture& fixture, InspectorPreferences* settings) noexcept
        : layouts(fixture.allocator), source(fixture.allocator) {
        ready = editor::RegisterDefaultClassLayouts(layouts).IsOk();
        source.SetClassLayouts(&layouts);
        source.SetPreferences(settings);
    }

    InspectorClassLayouts layouts;
    InspectorSource source;
    bool ready = false;
};

} // namespace

TEST(InspectorScaleLock_CommitScalesOtherAxesPerTarget) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle firstRoot;
    ObjectHandle secondRoot;
    const ObjectHandle first = MakeScaledActor(fixture, Vec3d(1.0, 2.0, 4.0), firstRoot);
    const ObjectHandle second = MakeScaledActor(fixture, Vec3d(2.0, 2.0, 2.0), secondRoot);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    InspectorPreferences settings;
    REQUIRE(settings.SetPreserveScaleRatio(true));
    ScaleSource scale(fixture, &settings);
    REQUIRE(scale.ready);
    const ObjectHandle both[] = {first, second};
    REQUIRE(scale.source.SetTargets(fixture.Targets(both)).IsOk());
    const TransformRows rows = FindTransformRows(scale.source);
    REQUIRE(rows.scale != 0);
    const FieldHandle x = scale.source.Handle(rows.scale).Child("x");
    REQUIRE(x.IsValid());

    // X 3은 대상마다 그 대상의 X 비율로 다른 축을 맞춘다(첫 대상 3배, 둘째 1.5배).
    auto set = x.Set(Float64Value(fixture.allocator, 3.0));
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    CHECK(SameScale(RootScale(fixture, firstRoot), Vec3d(3.0, 6.0, 12.0)));
    CHECK(SameScale(RootScale(fixture, secondRoot), Vec3d(3.0, 3.0, 3.0)));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Scale"));

    // 모든 대상이 이미 그 값이면 명령이 없다.
    REQUIRE(x.Set(Float64Value(fixture.allocator, 3.0)).IsOk());
    CHECK(fixture.History().UndoCount() == 1);

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(SameScale(RootScale(fixture, firstRoot), Vec3d(1.0, 2.0, 4.0)));
    CHECK(SameScale(RootScale(fixture, secondRoot), Vec3d(2.0, 2.0, 2.0)));
}

TEST(InspectorScaleLock_NearZeroKeepsOtherAxes) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle firstRoot;
    ObjectHandle secondRoot;
    // 둘째 대상의 Y는 TransformScaleRatioEpsilon 이하다.
    const ObjectHandle first = MakeScaledActor(fixture, Vec3d(0.0, 2.0, 4.0), firstRoot);
    const ObjectHandle second = MakeScaledActor(fixture, Vec3d(1.0, 0.00001, 3.0), secondRoot);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    InspectorPreferences settings;
    REQUIRE(settings.SetPreserveScaleRatio(true));
    ScaleSource scale(fixture, &settings);
    REQUIRE(scale.ready);
    const ObjectHandle both[] = {first, second};
    REQUIRE(scale.source.SetTargets(fixture.Targets(both)).IsOk());
    const FieldHandle row = scale.source.Handle(FindTransformRows(scale.source).scale);
    REQUIRE(row.IsValid());

    // 옛 X 0인 대상은 다른 축이 그대로, 다른 대상은 비율(5배)이다.
    REQUIRE(row.Child("x").Set(Float64Value(fixture.allocator, 5.0)).IsOk());
    CHECK(SameScale(RootScale(fixture, firstRoot), Vec3d(5.0, 2.0, 4.0)));
    CHECK(SameScale(RootScale(fixture, secondRoot), Vec3d(5.0, 0.00005, 15.0)));

    // 옛 Y가 0 근처인 대상은 다른 축이 그대로다(첫 대상은 2 → 4, 2배).
    REQUIRE(row.Child("y").Set(Float64Value(fixture.allocator, 4.0)).IsOk());
    CHECK(SameScale(RootScale(fixture, firstRoot), Vec3d(10.0, 4.0, 8.0)));
    CHECK(SameScale(RootScale(fixture, secondRoot), Vec3d(5.0, 4.0, 15.0)));
    CHECK(fixture.History().UndoCount() == 2);
}

TEST(InspectorScaleLock_DragIsOneUndoAndCancels) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const Vec3d start(1.0, 2.0, 4.0);
    const ObjectHandle actor = MakeScaledActor(fixture, start, root);
    REQUIRE(!actor.IsNull());

    InspectorPreferences settings;
    REQUIRE(settings.SetPreserveScaleRatio(true));
    ScaleSource scale(fixture, &settings);
    REQUIRE(scale.ready);
    const ObjectHandle targets[] = {actor};
    REQUIRE(scale.source.SetTargets(fixture.Targets(targets)).IsOk());
    const TransformRows rows = FindTransformRows(scale.source);
    REQUIRE(rows.scale != 0);
    const FieldHandle x = scale.source.Handle(rows.scale).Child("x");

    // 단계마다 시작 비율이다(0을 지나도 비율을 잃지 않는다).
    auto begun = x.BeginDrag();
    REQUIRE(begun.IsOk());
    REQUIRE(begun.Value().IsSuccess());
    CHECK(x.IsDragging());
    for (const double value : {2.0, 0.0, -1.0, 3.0}) {
        auto step = x.UpdateDrag(Float64Value(fixture.allocator, value));
        REQUIRE(step.IsOk());
        CHECK(step.Value().IsSuccess());
        CHECK(SameScale(RootScale(fixture, root), Vec3d(value, value * 2.0, value * 4.0)));
    }

    // 끌기 중 다른 쓰기는 Busy다.
    auto busy =
        scale.source.Handle(rows.location).Child("x").Set(Float64Value(fixture.allocator, 1.0));
    REQUIRE(!busy.IsOk());
    CHECK(busy.Error() == ErrorCode::Busy);

    auto committed = x.CommitDrag(Float64Value(fixture.allocator, 2.5));
    REQUIRE(committed.IsOk());
    CHECK(committed.Value().IsSuccess());
    CHECK(!x.IsDragging());
    CHECK(SameScale(RootScale(fixture, root), Vec3d(2.5, 5.0, 10.0)));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Scale"));
    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(SameScale(RootScale(fixture, root), start));
    // undo는 원본 밖의 바꿈이다 — 다시 읽어 명령 revision을 맞춘다.
    scale.source.ReadValues();
    const usize undos = fixture.History().UndoCount();

    // 취소는 시작 값으로 돌리고 기록이 없다.
    REQUIRE(x.BeginDrag().IsOk());
    REQUIRE(x.UpdateDrag(Float64Value(fixture.allocator, 7.0)).IsOk());
    auto cancelled = x.CancelDrag();
    REQUIRE(cancelled.IsOk());
    CHECK(cancelled.Value().IsSuccess());
    CHECK(!x.IsDragging());
    CHECK(SameScale(RootScale(fixture, root), start));
    CHECK(fixture.History().UndoCount() == undos);

    // 시작 값으로 놓은 끌기(제자리)도 기록이 없다.
    REQUIRE(x.BeginDrag().IsOk());
    REQUIRE(x.UpdateDrag(Float64Value(fixture.allocator, 4.0)).IsOk());
    REQUIRE(x.CommitDrag(Float64Value(fixture.allocator, 1.0)).IsOk());
    CHECK(!x.IsDragging());
    CHECK(SameScale(RootScale(fixture, root), start));
    CHECK(fixture.History().UndoCount() == undos);
}

TEST(InspectorScaleLock_UnlockedOrNoSettingsChangesOneAxis) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor = MakeScaledActor(fixture, Vec3d(1.0, 2.0, 4.0), root);
    REQUIRE(!actor.IsNull());
    const ObjectHandle targets[] = {actor};

    // 잠금 꺼짐: 그 축만(명령 끌기·SetProperty — 제목도 행 제목).
    InspectorPreferences settings;
    ScaleSource scale(fixture, &settings);
    REQUIRE(scale.ready);
    REQUIRE(scale.source.SetTargets(fixture.Targets(targets)).IsOk());
    const FieldHandle x = scale.source.Handle(FindTransformRows(scale.source).scale).Child("x");
    REQUIRE(x.Set(Float64Value(fixture.allocator, 3.0)).IsOk());
    CHECK(SameScale(RootScale(fixture, root), Vec3d(3.0, 2.0, 4.0)));
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Scale"));
    REQUIRE(x.BeginDrag().IsOk());
    REQUIRE(x.UpdateDrag(Float64Value(fixture.allocator, 6.0)).IsOk());
    REQUIRE(x.CommitDrag(Float64Value(fixture.allocator, 6.0)).IsOk());
    CHECK(SameScale(RootScale(fixture, root), Vec3d(6.0, 2.0, 4.0)));

    // 설정이 없는 원본도 그 축만이다.
    ScaleSource plain(fixture, nullptr);
    REQUIRE(plain.ready);
    REQUIRE(plain.source.SetTargets(fixture.Targets(targets)).IsOk());
    const FieldHandle y = plain.source.Handle(FindTransformRows(plain.source).scale).Child("y");
    REQUIRE(y.Set(Float64Value(fixture.allocator, 5.0)).IsOk());
    CHECK(SameScale(RootScale(fixture, root), Vec3d(6.0, 5.0, 4.0)));

    // 잠금은 비율 행 멤버만이다(Location X는 그 축만 — 다른 원본이 바꿨으니 다시 읽는다).
    scale.source.ReadValues();
    REQUIRE(settings.SetPreserveScaleRatio(true));
    const FieldHandle locationX =
        scale.source.Handle(FindTransformRows(scale.source).location).Child("x");
    REQUIRE(locationX.Set(Float64Value(fixture.allocator, 9.0)).IsOk());
    CHECK(SameScale(RootScale(fixture, root), Vec3d(6.0, 5.0, 4.0)));
}

TEST(InspectorScaleLock_ButtonChangesSettings) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor = MakeScaledActor(fixture, Vec3d(1.0, 2.0, 4.0), root);
    REQUIRE(!actor.IsNull());

    InspectorValueEditors editors(fixture.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper.IsOk());
    InspectorPreferences settings;
    REQUIRE(settings.SetPreserveScaleRatio(true));
    ScaleSource scale(fixture, &settings);
    REQUIRE(scale.ready);
    scale.source.SetValueEditors(&editors, InspectorUiContext{.shaper = shaper.Value()});
    const ObjectHandle targets[] = {actor};
    REQUIRE(scale.source.SetTargets(fixture.Targets(targets)).IsOk());
    const TransformRows rows = FindTransformRows(scale.source);
    REQUIRE(rows.scale != 0);

    // 비율 행 값 칸은 배율 칸이고(설정의 잠금을 보인다) 이름 뒤 확장은 그 칸의 잠금 버튼이다.
    const ui::PropertyGridItem item = Describe(scale.source, rows.scale);
    auto made = scale.source.MakeValueElement(item, fixture.allocator);
    REQUIRE(made.IsOk());
    auto* value = ui::ElementCast<ui::TransformRowValue>(made.Value().Get());
    REQUIRE(value != nullptr);
    CHECK(value->Row() == ui::TransformRow::Scale);
    CHECK(value->IsPreserveScaleRatio());
    REQUIRE(value->GetComponent(2).HasValue());
    CHECK(*value->GetComponent(2) == 4.0);
    auto extension = scale.source.MakeNameExtension(item, fixture.allocator);
    REQUIRE(extension.IsOk());
    REQUIRE(extension.Value());
    CHECK(extension.Value().Get() == value->ScaleLock().Get());

    // 다른 행은 이름 뒤 확장이 없다.
    const ui::PropertyGridItem location = Describe(scale.source, rows.location);
    auto locationValue = scale.source.MakeValueElement(location, fixture.allocator);
    REQUIRE(locationValue.IsOk());
    auto none = scale.source.MakeNameExtension(location, fixture.allocator);
    REQUIRE(none.IsOk());
    CHECK(!none.Value());

    // 버튼 누름이 설정을 바꾼다.
    ui::Application app(fixture.allocator);
    app.SetRoot(extension.Value());
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(ScaleLockTestView, {}), 1).IsOk());
    const ui::Element& lock = *extension.Value();
    const Vec2 at = lock.GetGeometry().render.Apply(lock.GetGeometry().size * 0.5f);
    REQUIRE(app.RoutePointer({ui::PointerEventType::Down, at}).IsOk());
    REQUIRE(app.RoutePointer({ui::PointerEventType::Up, at}).IsOk());
    CHECK(!settings.Values().preserveScaleRatio);
    CHECK(!value->IsPreserveScaleRatio());
    REQUIRE(app.RoutePointer({ui::PointerEventType::Down, at}).IsOk());
    REQUIRE(app.RoutePointer({ui::PointerEventType::Up, at}).IsOk());
    CHECK(settings.Values().preserveScaleRatio);

    // 다른 곳에서 바뀐 설정은 다시 보이기가 따른다.
    REQUIRE(settings.SetPreserveScaleRatio(false));
    scale.source.SyncCells(nullptr);
    CHECK(!value->IsPreserveScaleRatio());
    app.Shutdown();

    // 설정이 없는 원본은 잠금 버튼을 이름 칸에 두지 않는다.
    ScaleSource plain(fixture, nullptr);
    REQUIRE(plain.ready);
    plain.source.SetValueEditors(&editors, InspectorUiContext{.shaper = shaper.Value()});
    REQUIRE(plain.source.SetTargets(fixture.Targets(targets)).IsOk());
    const ui::PropertyGridItem plainItem =
        Describe(plain.source, FindTransformRows(plain.source).scale);
    REQUIRE(plain.source.MakeValueElement(plainItem, fixture.allocator).IsOk());
    auto absent = plain.source.MakeNameExtension(plainItem, fixture.allocator);
    REQUIRE(absent.IsOk());
    CHECK(!absent.Value());
}

} // namespace inspector_scale_lock_tests_file

#endif
