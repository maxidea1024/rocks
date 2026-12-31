// 액터의 표면 채우기와 지우기의 시험이다(Docs/Design/Foliage 9.8절, 9.11절 FL2d).
#include "FoliageStrokeTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageTools/Edit/FoliageInvalidSearch.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::test::foliage_fill_tests_file {

namespace {

using namespace rocks::test::foliage_stroke;
using namespace static_mesh_lod_test_support;

constexpr uint64 PaintedFloor = 0x7f11;
constexpr uint64 PlainFloor = 0x7f12;
constexpr float FloorHalf = 200.0f;
constexpr int32 FloorSquares = 20;
constexpr float SquareSide = FloorHalf * 2.0f / static_cast<float>(FloorSquares);
// 삼각형 하나의 기댓값이 1.4라, 조각마다 반올림하면 800개로 줄어든다.
constexpr float FloorDensity = 7000.0f;
constexpr double FloorCount = 1120.0;
constexpr double FloorTolerance = 70.0;

void FillDense(FoliageTypeStaticMesh& type) noexcept {
    type.density = FloorDensity;
}

bool IsFull(usize count) noexcept {
    return math::Abs(static_cast<double>(count) - FloorCount) < FloorTolerance;
}

// z = 0의 400 cm 정사각형을 잘게 나눈 바닥이다. 충돌이 없다. colored면 x가 0 이상인 정점이 빨갛다.
bool FillFloor(StaticMesh& mesh, MemoryBulkSource& bulk, bool colored) noexcept {
    Array<LodVertex> vertices(FoliageAllocator());
    Array<uint32> triangles(FoliageAllocator());
    constexpr uint32 Row = static_cast<uint32>(FloorSquares) + 1;
    for (int32 y = 0; y <= FloorSquares; ++y) {
        for (int32 x = 0; x <= FloorSquares; ++x) {
            LodVertex vertex;
            vertex.position = Vec3(static_cast<float>(x) * SquareSide - FloorHalf,
                                   static_cast<float>(y) * SquareSide - FloorHalf, 0.0f);
            vertex.color = Color(x * 2 >= FloorSquares ? 255 : 0, 0, 0, 255);
            if (!vertices.TryPushBack(vertex)) {
                return false;
            }

            if (x == FloorSquares || y == FloorSquares) {
                continue;
            }

            const uint32 first = static_cast<uint32>(y) * Row + static_cast<uint32>(x);
            const uint32 corners[] = {first, first + Row + 1, first + 1,
                                      first, first + Row,     first + Row + 1};
            if (!triangles.TryAppend(Span<const uint32>(corners))) {
                return false;
            }
        }
    }

    auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    Array<uint8> bytes(FoliageAllocator());
    LodLayout layout;
    layout.colors = colored;
    if (!lod || !WriteLod(*lod.Value(), bytes, vertices.View(), triangles.View(), layout)) {
        return false;
    }

    MeshRenderSection section;
    section.triangleCount = static_cast<uint32>(triangles.Size() / 3);
    section.maxVertex = static_cast<uint32>(vertices.Size() - 1);
    auto stored = bulk.Add(Move(bytes));
    if (!stored || !lod.Value()->sections.TryPushBack(section)) {
        return false;
    }

    lod.Value()->data = stored.Value();
    mesh.renderData.box =
        Box<double>(Vec3d(-FloorHalf, -FloorHalf, -1.0), Vec3d(FloorHalf, FloorHalf, 1.0));
    mesh.renderData.sphereRadius = 300.0;
    return true;
}

bool AddFloors(PlantAssets& plants, Span<MemoryBulkSource> bulks) noexcept {
    ObjectRegistry& registry = *plants.env.source;
    for (const uint64 id : {PaintedFloor, PlainFloor}) {
        const bool colored = id == PaintedFloor;
        MemoryBulkSource& bulk = bulks[colored ? 0 : 1];
        const ObjectHandle made = plants.AddMesh(
            id,
            [&](StaticMesh& mesh, ObjectHandle handle) noexcept {
                return registry.AddElement(registry.OwnerAccess(), handle, mesh.materialSlots) &&
                       FillFloor(mesh, bulk, colored);
            },
            &bulk);
        if (made.IsNull()) {
            return false;
        }
    }

    return true;
}

struct FillBench : StrokeBench {
    explicit FillBench(SurfaceBench::EditGrass edit = &FillDense) noexcept
        : StrokeBench(edit, &AddFloors) {
    }

    // 바닥 하나를 단 새 Actor다.
    template <class T>
    ObjectHandle AddFloor(uint64 mesh, const Transform& place = {}) noexcept {
        const ObjectHandle actor = surface.AddActor();
        auto added = Current().AddComponent<T>(actor);
        SoftObjectRef<StaticMesh> value(surface.allocator);
        CHECK(added && value.TryAssign(asset_test::FixedId(mesh), StringView()) &&
              Current().With<T>(added.Value(), [&](T& component) noexcept -> Result<void> {
                  auto set = component.SetStaticMesh(value);
                  return set ? component.SetRelativeTransform(place) : Move(set);
              }));
        floor = added ? added.Value() : ObjectHandle{};
        return actor;
    }

    // 새 획으로 채우고 끝낸다.
    usize FillOnce(const FoliagePaintType& paint, ObjectHandle actor) noexcept {
        FoliageStroke stroke = Begin();
        auto filled = stroke.Fill(paint, actor);
        CHECK(filled && stroke.Finish());
        return filled ? filled.Value().added : 0;
    }

    // 마지막에 더한 바닥의 컴포넌트다.
    ObjectHandle floor;
};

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
    const ObjectHandle painted = bench.AddFloor<StaticMeshComponent>(PaintedFloor);
    const ObjectHandle plain =
        bench.AddFloor<StaticMeshComponent>(PlainFloor, At(Vec3d(2000.0, 0.0, 0.0)));
    REQUIRE(bench.surface.rig.Settle());
    const auto masked = [&](bool invert) noexcept {
        return bench.Capture([invert](FoliageTypeStaticMesh& type) noexcept {
            FillDense(type);
            type.vertexColorMasks.red.enabled = true;
            type.vertexColorMasks.red.invert = invert;
        });
    };
    const auto red = masked(false);
    const auto dark = masked(true);
    REQUIRE(red && dark);
    const usize onRed = bench.FillOnce(*red, painted);
    CHECK(math::Abs(static_cast<double>(onRed) - FloorCount * 0.525) < FloorTolerance);
    for (const FoliageFoundInstance& found : bench.Find(Vec3d::Zero(), 1000.0)) {
        CHECK(found.position.x > -static_cast<double>(SquareSide));
    }

    CHECK(IsFull(bench.FillOnce(*red, plain)) && bench.FillOnce(*dark, plain) == 0);

    const auto steep = bench.Capture([](FoliageTypeStaticMesh& type) noexcept {
        FillDense(type);
        type.groundSlopeAngle = Interval<float>(10.0f, 90.0f);
    });
    const auto high = bench.Capture([](FoliageTypeStaticMesh& type) noexcept {
        FillDense(type);
        type.height = Interval<float>(1.0f, 100.0f);
    });
    REQUIRE(steep && high);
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
