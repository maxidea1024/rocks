// 다시 적용의 시험이다(Docs/Design/Foliage 9.8절, 9.11절 FL2d).
#include "FoliageStrokeTestSupport.h"
#include "FoliageTerrainTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageTools/Stroke/FoliageBlockChange.h>

namespace rocks::test::foliage_reapply_tests_file {

namespace {

using namespace rocks::test::foliage_stroke;
using namespace rocks::test::foliage_terrain;

constexpr float Slope = 0.2f;

// 법선에 맞추지 않은 풀이다. 종류의 기본은 맞추는 것이다.
void FillUpright(FoliageTypeStaticMesh& type) noexcept {
    FillGrass(type);
    type.alignToNormal = false;
}

Vector3<float> UpOf(const FoliageInstance& instance) noexcept {
    return instance.rotation.RotateVector(Vector3<float>(0.0f, 0.0f, 1.0f));
}

// 판 위에 풀을 칠해 두고, 값을 고친 종류로 다시 적용한다.
struct ReapplyBench {
    explicit ReapplyBench(SurfaceBench::EditGrass edit = &FillUpright, float slope = 0.0f) noexcept
        : bench(edit) {
        plate = bench.surface.AddPlate(0.0, 0.0, 200.0, {}, slope);
        REQUIRE(bench.PaintOnce(0.0, 0.0) > 0);
        painted = bench.CopyAll();
    }

    // 붓 한 번을 새 획으로 다시 적용하고 끝낸다.
    template <class Edit>
    FoliageStrokeOutcome Apply(Edit&& edit, uint64 seed = 31) noexcept {
        const Optional<FoliagePaintType> type = bench.Capture(edit);
        FoliageStroke stroke = bench.Begin({}, seed);
        // 비탈에 칠한 것은 칠한 붓의 구를 조금 벗어날 수 있다.
        FoliageBrush brush = StrokeBench::BrushAt(0.0, 0.0);
        brush.radius = BrushRadius * 1.5;
        auto applied = type ? stroke.Reapply(*type, brush)
                            : Result<FoliageStrokeOutcome>::Failure(ErrorCode::InvalidArgument);
        CHECK(applied && stroke.Finish());
        return applied ? applied.Value() : FoliageStrokeOutcome{};
    }

    StrokeBench bench;
    ObjectHandle plate;
    // 다시 적용하기 전의 풀이다.
    Array<FoliageInstance> painted{FoliageAllocator()};
};

// after에서 restore가 되돌리는 값 말고는 before와 모두 같은지다.
template <class Restore>
bool DiffersOnlyBy(const Array<FoliageInstance>& before, const Array<FoliageInstance>& after,
                   Restore restore) noexcept {
    if (before.Size() != after.Size()) {
        return false;
    }

    for (usize index = 0; index < before.Size(); ++index) {
        FoliageInstance value = after[index];
        restore(value, before[index]);
        if (value != before[index]) {
            return false;
        }
    }

    return true;
}

void KeepRotation(FoliageInstance& value, const FoliageInstance& before) noexcept {
    value.rotation = before.rotation;
    value.preAlignRotation = before.preAlignRotation;
    value.flags = before.flags;
}

} // namespace

// 같은 설정으로 다시 칠해도 yaw는 그대로다. 설정이 바뀐 것만 바뀐다.
TEST(FoliageTools_ReapplyYawOnlyWhenTheRuleChanged) {
    ReapplyBench rig;
    const auto turn = [&](bool randomYaw) noexcept {
        return rig.Apply([randomYaw](FoliageTypeStaticMesh& type) noexcept {
            type.reapplyRandomYaw = true;
            type.randomYaw = randomYaw;
        });
    };
    CHECK(turn(true).changed == 0 && IsSame(rig.bench.CopyAll(), rig.painted));
    CHECK(turn(false).changed == BrushCount);
    const Array<FoliageInstance> straight = rig.bench.CopyAll();
    CHECK(DiffersOnlyBy(rig.painted, straight, &KeepRotation));
    for (const FoliageInstance& instance : straight) {
        CHECK(instance.flags == FoliageInstance::NoRandomYaw);
        const Vector3<float> front = instance.rotation.RotateVector(Vector3<float>(1, 0, 0));
        CHECK(math::Abs(front.x - 1.0f) < 1.0e-4f);
    }

    CHECK(turn(false).changed == 0);
    CHECK(turn(true).changed == BrushCount);
    const Array<FoliageInstance> turned = rig.bench.CopyAll();
    CHECK(turned[0].flags == 0 && turned[0].rotation != turned[1].rotation);
    CHECK(turn(true).changed == 0 && IsSame(rig.bench.CopyAll(), turned));
}

// pitch는 늘 새로 뽑되 yaw와 깃발은 그대로다. 한 획에서는 한 번만 고친다.
TEST(FoliageTools_ReapplyPitchOncePerStroke) {
    ReapplyBench rig;
    const Optional<FoliagePaintType> tilted =
        rig.bench.Capture([](FoliageTypeStaticMesh& type) noexcept {
            type.reapplyRandomPitchAngle = true;
            type.randomPitchAngle = 30.0f;
        });
    REQUIRE(tilted);
    FoliageStroke stroke = rig.bench.Begin();
    const FoliageBrush brush = StrokeBench::BrushAt(0.0, 0.0);
    auto first = stroke.Reapply(*tilted, brush);
    CHECK(first && first.Value().changed == BrushCount);
    const Array<FoliageInstance> once = rig.bench.CopyAll();
    auto second = stroke.Reapply(*tilted, brush);
    CHECK(second && second.Value().changed == 0 && IsSame(rig.bench.CopyAll(), once));
    CHECK(DiffersOnlyBy(rig.painted, once,
                        [](FoliageInstance& value, const FoliageInstance& before) noexcept {
                            value.rotation = before.rotation;
                            value.preAlignRotation = before.preAlignRotation;
                        }));
    for (usize index = 0; index < once.Size(); ++index) {
        const Vector3<float> was =
            rig.painted[index].rotation.RotateVector(Vector3<float>(1.0f, 0.0f, 0.0f));
        const Vector3<float> now = once[index].rotation.RotateVector(Vector3<float>(1, 0, 0));
        // 위에서 본 앞쪽이 같다.
        CHECK(math::Abs(was.x * now.y - was.y * now.x) < 1.0e-3f);
        CHECK(was.x * now.x + was.y * now.y > 0.0f);
    }

    // 되돌리고 다시 하면 처음과 끝이 bit까지 같다.
    REQUIRE(stroke.Finish());
    for (const bool toBefore : {true, false}) {
        for (const FoliageBlockChange& change : rig.bench.sink.changes) {
            CHECK(ApplyFoliageChange(rig.bench.Current(), change, toBefore));
        }

        CHECK(IsSame(rig.bench.CopyAll(), toBefore ? rig.painted : once));
    }

    FoliageStroke cancelled = rig.bench.Begin({}, 77);
    CHECK(cancelled.Reapply(*tilted, brush));
    CHECK(!IsSame(rig.bench.CopyAll(), once));
    cancelled.Cancel();
    CHECK(IsSame(rig.bench.CopyAll(), once));
}

// 묶인 축은 함께 바뀌고, zOffset이 있는 것이 내려앉지 않는다.
TEST(FoliageTools_ReapplyScaleKeepsTheZOffset) {
    ReapplyBench rig([](FoliageTypeStaticMesh& type) noexcept {
        FillUpright(type);
        type.zOffset = Interval<float>(40.0f, 40.0f);
    });
    const auto resize = [](FoliageTypeStaticMesh& type) noexcept {
        type.scaling = FoliageScaling::LockXY;
        type.scaleX = Interval<float>(2.0f, 3.0f);
        type.scaleY = Interval<float>(2.0f, 3.0f);
        type.scaleZ = Interval<float>(8.0f, 9.0f);
        type.reapplyScaling = true;
        type.reapplyScaleX = true;
    };
    CHECK(rig.Apply(resize).changed == BrushCount);
    const Array<FoliageInstance> after = rig.bench.CopyAll();
    CHECK(DiffersOnlyBy(
        rig.painted, after, [](FoliageInstance& value, const FoliageInstance& before) noexcept {
            CHECK(value.scale.x >= 2.0f && value.scale.x <= 3.0f && value.scale.x == value.scale.y);
            CHECK(value.scale.z == 1.0f && math::Abs(value.position.z - 40.0f) < 1.0e-3f);
            value.scale = before.scale;
            // 자리는 계산을 거쳐 마지막 자리가 다를 수 있다.
            CHECK((value.position - before.position).Length() < 1.0e-2f);
            value.position = before.position;
        }));

    // zOffset을 다시 뽑으면 땅에서 잰다.
    CHECK(rig.Apply([](FoliageTypeStaticMesh& type) noexcept {
                 type.reapplyZOffset = true;
                 type.zOffset = Interval<float>(5.0f, 6.0f);
             })
              .changed == BrushCount);
    for (const FoliageInstance& instance : rig.bench.CopyAll()) {
        CHECK(instance.zOffset >= 5.0f && instance.zOffset <= 6.0f);
        CHECK(math::Abs(instance.position.z - instance.zOffset) < 1.0e-2f);
    }

    // 아무 값도 바뀌지 않으면 기록하지 않는다.
    const int32 recorded = rig.bench.sink.recorded;
    CHECK(rig.Apply([](FoliageTypeStaticMesh& type) noexcept { type.reapplyHeight = true; })
              .changed == 0);
    CHECK(rig.bench.sink.recorded == recorded);
}

// 비탈에서 맞췄다가 끄면 처음 회전으로 돌아온다. 맞춘 채 yaw를 바꾸면 다시 맞춘다.
TEST(FoliageTools_ReapplyAlignsToTheSurface) {
    ReapplyBench rig(&FillUpright, Slope);
    const auto align = [&](bool aligned) noexcept {
        return rig.Apply([aligned](FoliageTypeStaticMesh& type) noexcept {
            type.reapplyAlignToNormal = true;
            type.alignToNormal = aligned;
            type.alignMaxAngle = 0.0f;
        });
    };
    CHECK(align(false).changed == 0);
    CHECK(align(true).changed == rig.painted.Size());
    const float length = math::Sqrt(1.0f + Slope * Slope);
    const auto checkAligned = [&]() noexcept {
        for (const FoliageInstance& instance : rig.bench.CopyAll()) {
            const Vector3<float> up = UpOf(instance);
            CHECK((instance.flags & FoliageInstance::AlignToNormal) != 0);
            CHECK(math::Abs(up.x + Slope / length) < 1.0e-3f && math::Abs(up.y) < 1.0e-3f);
        }
    };
    checkAligned();
    CHECK(align(true).changed == 0);
    CHECK(rig.Apply([](FoliageTypeStaticMesh& type) noexcept {
                 type.reapplyRandomPitchAngle = true;
                 type.randomPitchAngle = 0.0f;
                 type.reapplyRandomYaw = true;
                 type.randomYaw = false;
             })
              .changed == rig.painted.Size());
    checkAligned();

    ReapplyBench again(&FillUpright, Slope);
    const auto toggle = [&](bool aligned) noexcept {
        return again.Apply([aligned](FoliageTypeStaticMesh& type) noexcept {
            type.reapplyAlignToNormal = true;
            type.alignToNormal = aligned;
        });
    };
    CHECK(toggle(true).changed == again.painted.Size() && toggle(false).changed != 0);
    CHECK(IsSame(again.bench.CopyAll(), again.painted));
}

// 칠할 때처럼 둘레의 법선을 섞는다. 평평한 판과 비탈이 만나는 곳이다.
TEST(FoliageTools_ReapplyUsesTheAverageNormal) {
    StrokeBench bench(&FillUpright);
    (void)bench.surface.AddPlate(0.0, -200.0, 200.0);
    (void)bench.surface.AddPlate(200.0 * static_cast<double>(Slope), 200.0, 200.0, {}, Slope);
    FoliageStroke placing = bench.Begin();
    auto placed = placing.PlaceOne(*bench.grass, StrokeBench::BrushAt(-3.0, 0.0));
    REQUIRE(placed && placed.Value().added == 1 && placing.Finish());
    const Optional<FoliagePaintType> type =
        bench.Capture([](FoliageTypeStaticMesh& value) noexcept {
            value.reapplyAlignToNormal = true;
            value.alignToNormal = true;
            value.averageNormal = true;
            value.averageNormalSingleComponent = false;
            value.averageNormalSampleCount = 32;
        });
    REQUIRE(type);
    FoliageStroke stroke = bench.Begin();
    auto applied = stroke.Reapply(*type, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(applied && applied.Value().changed == 1);
    const Array<FoliageInstance> all = bench.CopyAll();
    REQUIRE(all.Size() == 1);
    const float up = UpOf(all[0]).x;
    CHECK(up < -0.01f && up > -Slope * 0.95f);
}

// 규칙에 맞지 않게 된 것을 지운다. 켜지 않은 항목은 지우지 않는다.
TEST(FoliageTools_ReapplyRemovesWhatTheRulesRefuse) {
    ReapplyBench rig(&FillUpright, Slope);
    const usize all = rig.painted.Size();
    const auto apply = [&](bool slope, bool height) noexcept {
        return rig.Apply([slope, height](FoliageTypeStaticMesh& type) noexcept {
            type.groundSlopeAngle = Interval<float>(0.0f, 5.0f);
            type.height = Interval<float>(0.0f, 1000.0f);
            type.reapplyGroundSlope = slope;
            type.reapplyHeight = height;
            // 켠 항목이 하나는 있게 한다.
            type.reapplyRandomYaw = true;
        });
    };
    CHECK(apply(false, false).removed == 0 && rig.bench.CountAll() == all);
    // 비탈의 낮은 쪽이다.
    const usize low = apply(false, true).removed;
    CHECK(low > 0 && low < all && rig.bench.CountAll() == all - low);
    for (const FoliageFoundInstance& found : rig.bench.Find(Vec3d::Zero(), 1000.0)) {
        CHECK(found.position.z >= -Tolerance);
    }

    CHECK(apply(true, false).removed == all - low && rig.bench.CountAll() == 0);
}

// 겹친 둘이 함께 사라지지 않고, 칸의 경계 너머도 본다. 원점은 칸 넷이 만나는 곳이다.
TEST(FoliageTools_ReapplyRadiusThinsAcrossCells) {
    ReapplyBench rig(
        [](FoliageTypeStaticMesh& type) noexcept { type.density = GrassDensity * 5.0f; });
    constexpr double Spacing = 30.0;
    const auto thin = [](FoliageTypeStaticMesh& type) noexcept {
        type.radius = static_cast<float>(Spacing);
        type.reapplyRadius = true;
    };
    const FoliageStrokeOutcome outcome = rig.Apply(thin);
    const Array<FoliageFoundInstance> kept = rig.bench.Find(Vec3d::Zero(), 1000.0);
    CHECK(outcome.changed == 0 && outcome.removed + kept.Size() == rig.painted.Size());
    for (usize left = 0; left < kept.Size(); ++left) {
        for (usize right = left + 1; right < kept.Size(); ++right) {
            CHECK((kept[left].position - kept[right].position).Length() > Spacing);
        }
    }

    CHECK(kept.Size() >= 5);
    CHECK(rig.Apply(thin).removed == 0);
}

// 배율은 획을 시작할 때의 수에 한 번만 곱한다.
TEST(FoliageTools_ReapplyDensityCountsFromTheStart) {
    ReapplyBench rig;
    const FoliageBrush brush = StrokeBench::BrushAt(0.0, 0.0);
    const auto scaled = [&](float factor) noexcept {
        return rig.bench.Capture([factor](FoliageTypeStaticMesh& type) noexcept {
            type.reapplyDensity = true;
            type.densityAdjustmentFactor = factor;
        });
    };
    const auto twice = scaled(2.0f);
    const auto half = scaled(0.5f);
    const auto same = scaled(1.0f);
    REQUIRE(twice && half && same);
    {
        FoliageStroke stroke = rig.bench.Begin();
        auto applied = stroke.Reapply(*same, brush);
        CHECK(applied && applied.Value().added == 0 && applied.Value().removed == 0);
        for (const usize expected : {BrushCount, usize{0}}) {
            applied = stroke.Reapply(*twice, brush);
            CHECK(applied && applied.Value().added == expected);
        }

        // 처음 수는 그대로 31이다.
        applied = stroke.Reapply(*half, brush);
        CHECK(applied && applied.Value().removed == BrushCount * 2 - 16);
        CHECK(rig.bench.CountAll() == 16);
        for (int32 index = 0; index < 2; ++index) {
            applied = stroke.Reapply(*half, brush);
            CHECK(applied && applied.Value().removed == 0);
        }
    }

    CHECK(IsSame(rig.bench.CopyAll(), rig.painted));
}

// 충돌은 땅에 닿는 자리에서 보므로 높이 띄운 풀도 남고, 물체에 겹친 것만 지워진다.
TEST(FoliageTools_ReapplyCollisionRemovesOverlaps) {
    ReapplyBench rig([](FoliageTypeStaticMesh& type) noexcept {
        FillUpright(type);
        type.zOffset = Interval<float>(50.0f, 50.0f);
    });
    const auto check = [&](bool collides) noexcept {
        return rig.Apply([collides](FoliageTypeStaticMesh& type) noexcept {
            type.collisionWithWorld = collides;
            type.reapplyCollisionWithWorld = true;
        });
    };
    CHECK(check(true).removed == 0 && check(true).changed == 0);
    // 띄운 풀은 z ∈ [50, 70]에 있다.
    (void)rig.bench.surface.AddBox(Vec3d(0.0, 0.0, 60.0), Vec3d(30.0, 30.0, 5.0));
    CHECK(check(false).removed == 0);
    CHECK(check(true).removed > 0);
    for (const FoliageFoundInstance& found : rig.bench.Find(Vec3d::Zero(), 1000.0)) {
        CHECK(math::Abs(found.position.x) > 30.0 || math::Abs(found.position.y) > 30.0);
    }
}

// 충돌이 있는 식생은 자기 자신에 맞거나 겹치지 않는다.
TEST(FoliageTools_ReapplyIgnoresItself) {
    ReapplyBench rig([](FoliageTypeStaticMesh& type) noexcept {
        CHECK(type.collisionProfileName.TryAssign(TreeProfile));
        FillUpright(type);
        type.radius = 60.0f;
    });
    REQUIRE(rig.bench.surface.rig.Settle() && rig.bench.surface.rig.Tick());
    const FoliageStrokeOutcome outcome = rig.Apply([](FoliageTypeStaticMesh& type) noexcept {
        type.radius = 60.0f;
        type.collisionWithWorld = true;
        type.reapplyCollisionWithWorld = true;
        type.reapplyRadius = true;
        type.alignToNormal = true;
        type.reapplyAlignToNormal = true;
    });
    CHECK(outcome.removed == 0 && outcome.changed == rig.painted.Size());
    for (const FoliageInstance& instance : rig.bench.CopyAll()) {
        CHECK(math::Abs(UpOf(instance).z - 1.0f) < 1.0e-4f);
    }
}

// 땅이 사라지면 회전은 그대로 두고, 충돌 항목만 지운다.
TEST(FoliageTools_ReapplyWithoutGround) {
    ReapplyBench rig;
    REQUIRE(rig.bench.Current().With<ProceduralMeshComponent>(
        rig.plate, [](ProceduralMeshComponent& plate) noexcept {
            return plate.SetRelativeLocation(Vec3d(0.0, 0.0, -500.0));
        }));
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(rig.Apply([](FoliageTypeStaticMesh& type) noexcept {
                 type.alignToNormal = true;
                 type.reapplyAlignToNormal = true;
                 type.randomPitchAngle = 40.0f;
                 type.reapplyRandomPitchAngle = true;
                 type.groundSlopeAngle = Interval<float>(80.0f, 90.0f);
                 type.reapplyGroundSlope = true;
             })
              .removed == 0);
    CHECK(IsSame(rig.bench.CopyAll(), rig.painted));
    CHECK(rig.Apply([](FoliageTypeStaticMesh& type) noexcept {
                 type.collisionWithWorld = true;
                 type.reapplyCollisionWithWorld = true;
             })
              .removed == BrushCount);
}

// 놓을 수 없는 layer도 본다.
TEST(FoliageTools_ReapplyChecksExcludedLayers) {
    StrokeBench bench;
    REQUIRE(!SpawnTerrain(bench.Current(), true, 255).IsNull());
    REQUIRE(bench.PaintOnce(350.0, 350.0) == BrushCount);
    const auto check = [&](const AssetId& excluded) noexcept {
        const Optional<FoliagePaintType> type =
            bench.Capture([&excluded](FoliageTypeStaticMesh& value) noexcept {
                auto& layers = value.exclusionTerrainLayers;
                CHECK(layers.TryEmplaceBack(layers.GetAllocator()) &&
                      layers[0].TryAssign(excluded, StringView()));
                value.reapplyTerrainLayers = true;
            });
        FoliageStroke stroke = bench.Begin();
        auto applied = type ? stroke.Reapply(*type, StrokeBench::BrushAt(350.0, 350.0))
                            : Result<FoliageStrokeOutcome>::Failure(ErrorCode::InvalidArgument);
        CHECK(applied && stroke.Finish());
        return applied ? applied.Value().removed : usize{0};
    };
    CHECK(check(RockLayer) == 0);
    CHECK(check(GrassLayer) == BrushCount);
}

// 돌려 놓은 칸의 식생도 월드의 땅에 맞춘다. 읽기 전용 레벨의 것은 고치지 않는다.
TEST(FoliageTools_ReapplyInATurnedCell) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 200.0, {}, Slope);
    // +x를 +y로 돌린 칸이라 풀이 비탈의 높이가 0인 y축을 따라 있다.
    const double half = math::Sqrt(0.5);
    const ObjectHandle cell =
        bench.surface.rig.AddCell(IntVec2(0, 0), Vec3d::Zero(), Quatd(0.0, 0.0, half, half));
    (void)bench.surface.rig.AddPlants(cell, GrassType, 5);
    const Optional<FoliagePaintType> type =
        bench.Capture([](FoliageTypeStaticMesh& value) noexcept {
            value.alignToNormal = true;
            value.alignMaxAngle = 0.0f;
            value.reapplyAlignToNormal = true;
        });
    REQUIRE(type);
    bench.sink.canEdit = false;
    FoliageStroke refused = bench.Begin();
    auto applied = refused.Reapply(*type, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(applied && applied.Value().changed == 0 && applied.Value().refusedByLevel == 5);
    bench.sink.canEdit = true;
    // 고치지 않은 것은 같은 획에서 다시 볼 수 있다.
    applied = refused.Reapply(*type, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(applied && applied.Value().changed == 5);
    const Quatd turn(0.0, 0.0, half, half);
    for (const FoliageInstance& instance : bench.CopyAll()) {
        const Vec3d up = turn.RotateVector(Vec3d(UpOf(instance)));
        CHECK(math::Abs(up.x + static_cast<double>(Slope) / math::Sqrt(1.04)) < 1.0e-3);
        CHECK(math::Abs(up.y) < 1.0e-3);
    }
}

} // namespace rocks::test::foliage_reapply_tests_file
#endif
