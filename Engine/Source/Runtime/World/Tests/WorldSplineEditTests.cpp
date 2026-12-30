#include <Base/Compiler.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Spline/SplineComponent.generated.h>
#include <World/Spline/SplineComponent.h>
#include <World/Tests/ComponentEditRig.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>

// SplineComponent 필드 편집 시험이다(Docs/Design/EngineRuntime 25.10절 — CR8, ERD187): 필드마다
// setter, 범위 맞춤, 편집과 undo 뒤의 길이·루프, 세 곡선의 점 맞추기.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace world_spline_edit_tests_file {

using namespace component_edit_test_support;

namespace {

// 쓸 때 읽는 필드다(스플라인은 duration, 나머지는 Primitive의 것).
constexpr const char* FieldsWithoutApply[] = {
    "duration_",          "canCharacterStepUpOn_", "ignoreRadialImpulse_",
    "ignoreRadialForce_", "returnMaterialOnMove_", "traceComplexOnMove_"};
constexpr double DefaultLength = 100.0;
constexpr double LengthTolerance = 1.0e-3;

double LengthOf(ComponentEditRig& rig) noexcept {
    return rig.Of<SplineComponent>(
        [](const SplineComponent& spline) noexcept { return spline.SplineLength(); });
}

bool NearLength(ComponentEditRig& rig, double expected) noexcept {
    return math::Abs(LengthOf(rig) - expected) < LengthTolerance;
}

// 배열 원소 하나를 복제하는 편집이다(Inspector의 원소 메뉴와 같은 길).
struct DuplicatePoint {
    ComponentEditRig* rig = nullptr;
    PropertyPath path;

    static EditWrite Write(void* user, ObjectHandle object, uint32) noexcept {
        const auto& self = *static_cast<const DuplicatePoint*>(user);
        World& world = *self.rig->world;
        auto added = PathDuplicateElement(world.Objects(), world.Access(), object, self.path);
        return added ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                     : EditWrite{EditWriteState::NotWritten, false, added.Error()};
    }
};

bool DuplicateLastPoint(ComponentEditRig& rig, EditOrigin origin = EditOrigin::User) noexcept {
    PropertyPathBuffer container;
    PropertyPathBuffer path;
    if (!rig.PathOf("position.points", container) || !rig.PathOf("position.points[1]", path)) {
        return false;
    }

    DuplicatePoint duplicate{&rig, path.View()};
    const EditItem items[] = {{container.View(), EditChangeKind::ElementDuplicated, 1}};
    const ObjectHandle objects[] = {rig.component};
    auto edited = EditObjects(rig.world->Objects(), rig.world->Access(), {objects, items, origin},
                              &DuplicatePoint::Write, &duplicate);
    return edited && edited.Value().written == 1;
}

// 세 곡선의 점 수와 키가 같은지다.
bool CurvesMatch(const SplineComponent& spline, usize count) noexcept {
    const auto& position = spline.PositionCurve();
    const auto& rotation = spline.RotationCurve();
    const auto& scale = spline.ScaleCurve();
    if (position.PointCount() != count || rotation.PointCount() != count ||
        scale.PointCount() != count) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        const float key = position.GetPoint(index).inValue;
        if (rotation.GetPoint(index).inValue != key || scale.GetPoint(index).inValue != key) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(SplineEdit_EveryEditFieldHasASetter) {
    ComponentEditRig rig;
    REQUIRE(rig.ready);
    CHECK(BrokenEditFields<SplineComponent>(rig, FieldsWithoutApply) == 0);
}

TEST(SplineEdit_ClampsToTheUnrealRange) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SplineComponent>());
    using Spline = SplineComponent;
    const auto steps = [](const Spline& spline) noexcept {
        return spline.ReparamStepsPerSegment();
    };
    CHECK(Settles<Spline>(rig, "reparamStepsPerSegment", 1, Spline::MinReparamStepsPerSegment,
                          steps));
    CHECK(Settles<Spline>(rig, "reparamStepsPerSegment", 1000, Spline::MaxReparamStepsPerSegment,
                          steps));
    CHECK(Settles<Spline>(rig, "duration", -2.0f, 0.0f,
                          [](const Spline& spline) noexcept { return spline.Duration(); }));

    // 0은 방향이 아니므로 기본값으로 돌아간다.
    REQUIRE(rig.Edit("defaultUpVector.x", 1.0) && rig.Edit("defaultUpVector.z", 0.0));
    REQUIRE(rig.Edit("defaultUpVector.x", 0.0));
    CHECK(rig.Of<Spline>([](const Spline& spline) noexcept {
        return spline.DefaultUpVector(SplineCoordinateSpace::Local) == Vec3d(0.0, 0.0, 1.0);
    }));
}

TEST(SplineEdit_PointEditMovesTheLength) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SplineComponent>());
    CHECK(NearLength(rig, DefaultLength));
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("position.points[1].outValue.x", 300.0));
    CHECK(recorder.ready && recorder.count == 3);
    CHECK(NearLength(rig, 300.0));
    REQUIRE(recorder.Undo());
    CHECK(NearLength(rig, DefaultLength));
}

TEST(SplineEdit_ClosedLoopFollowsTheEdit) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SplineComponent>());
    const auto looped = [](const SplineComponent& spline) noexcept {
        return spline.PositionCurve().IsLooped() && spline.RotationCurve().IsLooped() &&
               spline.ScaleCurve().IsLooped();
    };
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("closedLoop", true));
    CHECK(recorder.ready && recorder.count == 4);
    CHECK(rig.Of<SplineComponent>(looped));
    CHECK(LengthOf(rig) > DefaultLength + LengthTolerance);

    // 루프 키를 늦추면 닫는 구간의 끝 키가 따라간다.
    REQUIRE(rig.Edit("loopPositionOverride", true) && rig.Edit("loopPosition", 3.0f));
    CHECK(rig.Of<SplineComponent>(
        [](const SplineComponent& spline) noexcept { return spline.InputKeyRange().max == 3.0f; }));
    REQUIRE(rig.Edit("loopPositionOverride", false) && rig.Edit("closedLoop", false));
    CHECK(!rig.Of<SplineComponent>(looped));
    CHECK(NearLength(rig, DefaultLength));
}

// 설정 API가 낸 통지 안의 편집도 접선, 길이, 세 곡선의 점을 맞춘다.
TEST(SplineEdit_KeepsAnEditMadeInsideANotification) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SplineComponent>());
    {
        NotifiedEdit nested(rig, "closedLoop", [&]() noexcept { return DuplicateLastPoint(rig); });
        REQUIRE(rig.Of<SplineComponent>([](SplineComponent& spline) noexcept {
            spline.SetClosedLoop(true, false);
            return true;
        }));
        CHECK(nested.Edited());
    }

    CHECK(rig.world->DeferredEditEffectCount() == 1);
    REQUIRE(rig.Frame());
    CHECK(rig.Of<SplineComponent>(
        [](const SplineComponent& spline) noexcept { return CurvesMatch(spline, 3); }));
}

// body를 다시 만들 일이 밀려 있어도 스플라인 편집은 바로 모양을 바꾼다.
TEST(SplineEdit_WorksWhileABodyEditIsPending) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SplineComponent>());
    CHECK(NearLength(rig, DefaultLength));
    REQUIRE(rig.Edit("generateOverlapEvents", true));
    REQUIRE(rig.Edit("position.points[1].outValue.x", 300.0));
    CHECK(NearLength(rig, 300.0));
}

// 전파는 곡선 하나만 쓸 수 있다. 다음 편집 프레임에 나머지를 맞추고, 그 전의 점 질의는 거부한다.
TEST(SplineEdit_PropagatedPointIsMatchedAfterTheFlush) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SplineComponent>());
    REQUIRE(DuplicateLastPoint(rig, EditOrigin::Propagation));
    CHECK(rig.Of<SplineComponent>([](const SplineComponent& spline) noexcept {
        return spline.PositionCurve().PointCount() == 3 &&
               spline.RotationCurve().PointCount() == 2 && !spline.ScaleAtSplinePoint(2).IsOk();
    }));
    rig.world->FlushDeferredEditEffects();
    CHECK(rig.Of<SplineComponent>(
        [](const SplineComponent& spline) noexcept { return CurvesMatch(spline, 3); }));
}

TEST(SplineEdit_AddedPointReachesEveryCurve) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SplineComponent>());
    EditRecorder recorder(rig);
    REQUIRE(DuplicateLastPoint(rig));
    REQUIRE(recorder.ready && recorder.count == 3);
    CHECK(rig.Of<SplineComponent>(
        [](const SplineComponent& spline) noexcept { return CurvesMatch(spline, 3); }));
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<SplineComponent>(
        [](const SplineComponent& spline) noexcept { return CurvesMatch(spline, 2); }));
    CHECK(NearLength(rig, DefaultLength));

    // 키만 옮겨도 다른 두 곡선이 따라온다.
    REQUIRE(rig.Edit("position.points[1].inValue", 2.0f));
    CHECK(rig.Of<SplineComponent>(
        [](const SplineComponent& spline) noexcept { return CurvesMatch(spline, 2); }));
}

} // namespace world_spline_edit_tests_file
#endif
