// 액터의 표면 채우기와 지우기의 시험이다(Docs/Design/Foliage 9.8절, 9.11절 FL2d).
#include "FoliageFillTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageTools/Edit/FoliageInvalidSearch.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks::test::foliage_fill_tests_file {

namespace {

using namespace rocks::test::foliage_fill;

Transform At(const Vec3d& place, const Vec3d& scale = Vec3d::One(),
             const Quatd& turn = Quatd::Identity()) noexcept {
    return Transform(turn, place, scale);
}

} // namespace

// 충돌이 없는 메시도 채우고, 삼각형을 잘게 나눠도 밀도가 같다. 다시 누르면 더 는다.
TEST(FoliageTools_FillCoversAMeshWithoutCollision) {
    FillBench bench;
    const ObjectHandle actor = bench.AddFloor<StaticMeshComponent>(PlainFloor);
    {
        // 메시를 아직 읽지 않았다.
        FoliageStroke early = bench.Begin();
        CHECK(early.Fill(*bench.grass, actor).Error() == ErrorCode::NotReady);
        CHECK(early.EstimateFill(*bench.grass, actor).Error() == ErrorCode::NotReady);
    }

    REQUIRE(bench.surface.rig.Settle());
    {
        FoliageStroke asking = bench.Begin();
        auto estimate = asking.EstimateFill(*bench.grass, actor);
        CHECK(estimate && math::Abs(static_cast<double>(estimate.Value()) - FloorCount) <= 1.0);
        CHECK(!asking.EstimateFill(*bench.grass, ObjectHandle{}));
        CHECK(!asking.Fill(*bench.grass, ObjectHandle{}));
        auto unchanged = asking.Finish();
        CHECK(unchanged && !unchanged.Value());
    }

    const usize first = bench.FillOnce(*bench.grass, actor);
    CHECK(IsFull(first) && bench.CountAll() == first);
    usize quarter = 0;
    for (const FoliageFoundInstance& found : bench.Find(Vec3d::Zero(), 1000.0)) {
        CHECK(IsNear(found.position.z, 0.0));
        CHECK(math::Abs(found.position.x) <= 200.01 && math::Abs(found.position.y) <= 200.01);
        quarter += found.position.x > 0.0 && found.position.y > 0.0 ? 1 : 0;
        CHECK(bench.Current().With<FoliageCellComponent>(
            found.key.cell,
            [](const FoliageCellComponent& cell) noexcept { CHECK(cell.Bases().Size() == 1); }));
    }

    CHECK(math::Abs(static_cast<double>(quarter) - FloorCount / 4.0) < FloorTolerance);
    CHECK(IsFull(bench.FillOnce(*bench.grass, actor)) && IsFull(bench.CountAll() - first));

    // 필터가 정적 메시를 받지 않는다.
    FoliagePaintSettings filtered;
    filtered.filter.staticMeshes = false;
    FoliageStroke guarded = bench.Begin(Move(filtered));
    auto none = guarded.Fill(*bench.grass, actor);
    CHECK(none && none.Value().added == 0);
}

// 정점 색, 높이, 기울기, radius의 규칙이다. 색이 없는 메시는 흰색이다.
TEST(FoliageTools_FillFollowsTheRules) {
    FillBench bench;
    const auto masked = [&](bool invert) noexcept {
        return bench.Capture([invert](FoliageTypeStaticMesh& type) noexcept {
            FillDense(type);
            type.vertexColorMasks.red.enabled = true;
            type.vertexColorMasks.red.invert = invert;
        });
    };
    // 종류를 쓰는 식생이 없으면 에셋은 다음 Settle에 내려간다. 먼저 모두 만든다.
    const auto red = masked(false);
    const auto dark = masked(true);
    const auto steep = bench.Capture([](FoliageTypeStaticMesh& type) noexcept {
        FillDense(type);
        type.groundSlopeAngle = Interval<float>(10.0f, 90.0f);
    });
    const auto high = bench.Capture([](FoliageTypeStaticMesh& type) noexcept {
        FillDense(type);
        type.height = Interval<float>(1.0f, 100.0f);
    });
    REQUIRE(red && dark && steep && high);
    const ObjectHandle painted = bench.AddFloor<StaticMeshComponent>(PaintedFloor);
    const ObjectHandle plain =
        bench.AddFloor<StaticMeshComponent>(PlainFloor, At(Vec3d(2000.0, 0.0, 0.0)));
    REQUIRE(bench.surface.rig.Settle());
    const usize onRed = bench.FillOnce(*red, painted);
    CHECK(math::Abs(static_cast<double>(onRed) - FloorCount * 0.525) < FloorTolerance);
    for (const FoliageFoundInstance& found : bench.Find(Vec3d::Zero(), 1000.0)) {
        CHECK(found.position.x > -static_cast<double>(SquareSide));
    }

    CHECK(IsFull(bench.FillOnce(*red, plain)) && bench.FillOnce(*dark, plain) == 0);
    CHECK(bench.FillOnce(*steep, plain) == 0 && bench.FillOnce(*high, plain) == 0);
}

// 이번에 놓은 것끼리도, 이미 있던 것과도 radius를 지킨다. 바닥 둘이 겹쳐 있다.
TEST(FoliageTools_FillKeepsTheSpacing) {
    constexpr float Spacing = 25.0f;
    FillBench bench([](FoliageTypeStaticMesh& type) noexcept {
        FillDense(type);
        type.radius = Spacing;
    });
    const ObjectHandle first = bench.AddFloor<StaticMeshComponent>(PlainFloor);
    const ObjectHandle second =
        bench.AddFloor<StaticMeshComponent>(PlainFloor, At(Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(bench.surface.rig.Settle());
    CHECK(bench.FillOnce(*bench.grass, first) > 50 && bench.FillOnce(*bench.grass, second) > 5);
    const Array<FoliageFoundInstance> all = bench.Find(Vec3d::Zero(), 1000.0);
    for (usize left = 0; left < all.Size(); ++left) {
        for (usize right = left + 1; right < all.Size(); ++right) {
            CHECK((all[left].position - all[right].position).Length() >
                  static_cast<double>(Spacing));
        }
    }
}

// 인스턴스 컴포넌트는 인스턴스마다 제자리에서 채운다.
TEST(FoliageTools_FillEveryInstance) {
    FillBench bench;
    const ObjectHandle actor =
        bench.AddFloor<InstancedStaticMeshComponent>(PlainFloor, At(Vec3d(0.0, 0.0, 50.0)));
    REQUIRE(bench.Current().With<InstancedStaticMeshComponent>(
        bench.floor, [](InstancedStaticMeshComponent& mesh) noexcept {
            const Transform places[] = {At(Vec3d(1000.0, 0.0, 0.0)), At(Vec3d(3000.0, 0.0, 0.0))};
            return mesh.AddInstances(Span<const Transform>(places));
        }));
    REQUIRE(bench.surface.rig.Settle());
    (void)bench.FillOnce(*bench.grass, actor);
    CHECK(bench.Find(Vec3d(0.0, 0.0, 50.0), 500.0).IsEmpty());
    for (const double x : {1000.0, 3000.0}) {
        const Array<FoliageFoundInstance> found = bench.Find(Vec3d(x, 0.0, 50.0), 500.0);
        CHECK(IsFull(found.Size()) && IsNear(found[0].position.z, 50.0));
    }
}

// 뒤집힌 변환의 위쪽도 위쪽이다. 거꾸로 돌린 바닥의 아래쪽에는 놓지 않는다.
TEST(FoliageTools_FillSeesTheFacingSide) {
    FillBench bench;
    const ObjectHandle mirrored =
        bench.AddFloor<StaticMeshComponent>(PlainFloor, At(Vec3d::Zero(), Vec3d(-1.0, 1.0, 1.0)));
    const ObjectHandle turned = bench.AddFloor<StaticMeshComponent>(
        PlainFloor, At(Vec3d(1000.0, 0.0, 0.0), Vec3d::One(), Quatd(1.0, 0.0, 0.0, 0.0)));
    REQUIRE(bench.surface.rig.Settle());
    CHECK(IsFull(bench.FillOnce(*bench.grass, mirrored)));
    CHECK(bench.FillOnce(*bench.grass, turned) == 0);
}

// 너무 크면 아무것도 놓지 않는다. 읽기 전용 레벨에도 놓지 않는다.
TEST(FoliageTools_FillRefusesWhatDoesNotFit) {
    FillBench bench;
    const ObjectHandle huge = bench.AddFloor<StaticMeshComponent>(
        PlainFloor, At(Vec3d::Zero(), Vec3d(100.0, 100.0, 1.0)));
    const ObjectHandle usual = bench.AddFloor<StaticMeshComponent>(PlainFloor);
    REQUIRE(bench.surface.rig.Settle());
    FoliageStroke stroke = bench.Begin();
    auto estimate = stroke.EstimateFill(*bench.grass, huge);
    CHECK(estimate && estimate.Value() > FoliageStroke::MaxFillInstances);
    CHECK(stroke.Fill(*bench.grass, huge).Error() == ErrorCode::CapacityExceeded);
    CHECK(bench.CountCells() == 0);
    bench.sink.canEdit = false;
    auto refused = stroke.Fill(*bench.grass, usual);
    CHECK(refused && refused.Value().added == 0 && IsFull(refused.Value().refusedByLevel));
    CHECK(bench.CountCells() == 0);
}

// 충돌이 없는 바닥에 채운 것은 메시의 삼각형으로 본다. 바닥을 옮기면 모두 틀린 것이다.
TEST(FoliageTools_FilledMeshesAreValidGround) {
    FillBench bench;
    const ObjectHandle actor = bench.AddFloor<StaticMeshComponent>(PlainFloor);
    REQUIRE(bench.surface.rig.Settle());
    const usize filled = bench.FillOnce(*bench.grass, actor);
    REQUIRE(IsFull(filled));
    const FoliagePaintType* const types[] = {&*bench.grass};
    const auto countInvalid = [&]() noexcept {
        auto search = FoliageInvalidSearch::Begin(bench.Current());
        CHECK(search);
        auto done = search.Value().Step(Span<const FoliagePaintType* const>(types), filled);
        CHECK(done && search.Value().Checked() == filled && search.Value().Undecided() == 0);
        return search.Value().Found().Size();
    };
    CHECK(countInvalid() == 0);
    REQUIRE(bench.Current().With<StaticMeshComponent>(
        bench.floor, [](StaticMeshComponent& floor) noexcept {
            return floor.SetRelativeLocation(Vec3d(0.0, 0.0, 20.0));
        }));
    CHECK(countInvalid() == filled);
}

// 고른 Actor를 바닥으로 삼은 것만 지운다.
TEST(FoliageTools_EraseOnActorLeavesTheRest) {
    FillBench bench;
    const ObjectHandle first = bench.AddFloor<StaticMeshComponent>(PlainFloor);
    const ObjectHandle second = bench.AddFloor<StaticMeshComponent>(PlainFloor);
    REQUIRE(bench.surface.rig.Settle());
    const usize onFirst = bench.FillOnce(*bench.grass, first);
    const usize onSecond = bench.FillOnce(*bench.grass, second);
    const Array<FoliageInstance> before = bench.CopyAll();
    bench.sink.canEdit = false;
    {
        FoliageStroke refused = bench.Begin();
        auto erased = refused.EraseOnActor(*bench.grass, first);
        CHECK(erased && erased.Value().removed == 0 && erased.Value().refusedByLevel == onFirst);
    }

    bench.sink.canEdit = true;
    FoliageStroke stroke = bench.Begin();
    auto nothing = stroke.EraseOnActor(*bench.grass, ObjectHandle{});
    CHECK(nothing && nothing.Value().removed == 0);
    auto erased = stroke.EraseOnActor(*bench.grass, first);
    CHECK(erased && erased.Value().removed == onFirst && bench.CountAll() == onSecond);
    erased = stroke.EraseOnActor(*bench.grass, first);
    CHECK(erased && erased.Value().removed == 0);
    stroke.Cancel();
    CHECK(IsSame(bench.CopyAll(), before));
}

} // namespace rocks::test::foliage_fill_tests_file
#endif
