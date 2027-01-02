#pragma once

// 획 시험의 공용 틀이다(Docs/Design/Foliage 9.7절): 풀 한 종류를 칠하는 편집 World와 기록을 모으는
// sink.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageSurfaceTestSupport.h"

#include <Core/Optional.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Stroke/FoliageDirectSink.h>
#include <FoliageTools/Stroke/FoliageStroke.h>

namespace rocks::test::foliage_stroke {

using namespace rocks::test::foliage_surface;

inline constexpr uint64 EditedGrassType = 0x7f40;
inline constexpr double BrushRadius = 100.0;
// 붓 하나에 31개다(π × 100² × 1000 ÷ 1,000,000 = 31.4).
inline constexpr float GrassDensity = 1000.0f;
inline constexpr usize BrushCount = 31;

inline void FillGrass(FoliageTypeStaticMesh& type) noexcept {
    type.density = GrassDensity;
}

// actor의 월드 자리다. 뿌리가 없으면 원점이다.
inline Vec3d PlaceOfActor(World& world, ObjectHandle actor) noexcept {
    ObjectHandle root;
    Vec3d place{};
    CHECK(world.With<Actor>(
        actor, [&root](const Actor& value) noexcept { root = value.RootComponent(); }));
    (void)world.With<SceneComponent>(root, [&place](const SceneComponent& value) noexcept {
        place = value.WorldTransformOrComponents().translation;
    });
    return place;
}

// 기록을 모으고, 시험이 정한 곳에서 실패한다.
class RecordingSink final : public FoliageDirectSink {
public:
    Result<void> CheckRecording() noexcept override {
        return isOpen ? Result<void>::Success() : Result<void>::Failure(ErrorCode::Cancelled);
    }

    bool CanEdit(World&, ObjectHandle) noexcept override {
        return canEdit;
    }

    Result<ObjectHandle> SpawnCell(World& world, const FoliageCellKey& key) noexcept override {
        ++spawned;
        return canSpawnCells ? FoliageDirectSink::SpawnCell(world, key)
                             : Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> Prepare(World&, Array<FoliageBlockChange>&& made,
                         FoliageRowChanges&& madeRows) noexcept override {
        if (!canPrepare) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        changes = Move(made);
        rows = Move(madeRows);
        return Result<void>::Success();
    }

    Result<void> SpawnActors(World& world, Span<const FoliageActorSpawn> spawns) noexcept override {
        ++actorSpawns;
        return canSpawnActors ? FoliageDirectSink::SpawnActors(world, spawns)
                              : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept override {
        ++actorDestroys;
        destroyedAt.Clear();
        for (const ObjectHandle actor : actors) {
            CHECK(destroyedAt.TryPushBack(PlaceOfActor(world, actor)));
        }

        return canDestroyActors ? FoliageDirectSink::DestroyActors(world, actors)
                                : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    void Record(World&) noexcept override {
        ++recorded;
    }

    bool isOpen = true;
    bool canEdit = true;
    bool canPrepare = true;
    bool canSpawnCells = true;
    bool canSpawnActors = true;
    bool canDestroyActors = true;
    int32 spawned = 0;
    int32 recorded = 0;
    int32 actorSpawns = 0;
    int32 actorDestroys = 0;
    // 마지막 DestroyActors가 받은 Actor의 자리다.
    Array<Vec3d> destroyedAt{FoliageAllocator()};
    Array<FoliageBlockChange> changes{FoliageAllocator()};
    FoliageRowChanges rows;
};

struct StrokeBench {
    explicit StrokeBench(SurfaceBench::EditGrass edit = &FillGrass) noexcept
        : StrokeBench(edit, [](PlantAssets&, Span<MemoryBulkSource>) noexcept { return true; }) {
    }

    StrokeBench(SurfaceBench::EditGrass edit, SurfaceBench::AddMeshes meshes) noexcept
        : surface(edit, meshes), search(surface.Current()), type(FoliageAllocator()) {
        REQUIRE(type.TryAssign(asset_test::FixedId(GrassType), StringView()));
        AssetRequest request;
        request.id = type.asset;
        auto held = surface.plants.cooked.manager->RequestAsset(request);
        REQUIRE(held && surface.rig.Settle());
        heldType.Emplace(Move(held.Value()));
        grass = Capture(edit);
        REQUIRE(grass);
    }

    // 같은 종류를 다른 값으로 놓는다. 쿠킹한 판에는 놓는 값이 없으므로 편집하는 판을 따로 만든다.
    template <class Edit>
    Optional<FoliagePaintType> Capture(Edit&& edit) noexcept {
        ObjectRegistry& registry = *surface.plants.env.source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(),
                       asset_test::FixedId(EditedGrassType + captured++), PackageKind::Editor);
        CHECK(package);
        if (!package) {
            return {};
        }

        Optional<FoliagePaintType> made;
        const ObjectHandle edited = asset_test::Make<FoliageTypeStaticMesh>(
            registry, GeneratedType<FoliageTypeStaticMesh>::Id(), package.Value().Handle(), "");
        CHECK(asset_test::WithBorrow<FoliageTypeStaticMesh>(
            registry, edited, [&](FoliageTypeStaticMesh& source) noexcept {
                edit(source);
                auto paint = FoliagePaintType::Capture(surface.Current(), type, source);
                if (paint) {
                    made.Emplace(Move(paint.Value()));
                }

                return paint.IsOk();
            }));
        return made;
    }

    World& Current() noexcept {
        return surface.Current();
    }

    static FoliageBrush BrushAt(double x, double y, float pressure = 1.0f) noexcept {
        FoliageBrush brush;
        brush.center = Vec3d(x, y, 0.0);
        brush.radius = BrushRadius;
        brush.pressure = pressure;
        return brush;
    }

    FoliageStroke Begin(FoliagePaintSettings settings = {}, uint64 seed = 7) noexcept {
        auto stroke = FoliageStroke::Begin(Current(), sink, search, Move(settings), seed);
        if (!stroke) {
            platform::Fatal("The foliage stroke did not start");
        }

        return Move(stroke.Value());
    }

    // 한 번 칠하고 끝낸다. 놓은 수를 돌려준다.
    usize PaintOnce(double x, double y, uint64 seed = 7) noexcept {
        FoliageStroke stroke = Begin({}, seed);
        auto painted = stroke.Paint(*grass, BrushAt(x, y));
        CHECK(painted && stroke.Finish());
        return painted ? painted.Value().added : 0;
    }

    // 구 안의 풀이다.
    Array<FoliageFoundInstance> Find(const Vec3d& center, double radius) noexcept {
        Array<FoliageFoundInstance> found(FoliageAllocator());
        CHECK(search.Focus(type, center, radius) && search.Collect(center, radius, found));
        return found;
    }

    usize CountAll() noexcept {
        return Find(Vec3d::Zero(), 100000.0).Size();
    }

    // 모든 칸의 풀을 칸과 번호의 차례로 복사한다.
    Array<FoliageInstance> CopyAll() noexcept {
        Array<FoliageInstance> all(FoliageAllocator());
        for (const FoliageFoundInstance& found : Find(Vec3d::Zero(), 100000.0)) {
            CHECK(Current().With<FoliageCellComponent>(
                found.key.cell, [&](const FoliageCellComponent& cell) noexcept {
                    const FoliageEditBlock& block = cell.Blocks()[found.key.block];
                    return all.TryPushBack(block.instances[block.Find(found.key.id)]);
                }));
        }

        return all;
    }

    // 등록된 칸의 수다.
    usize CountCells() noexcept {
        Array<ObjectHandle> cells(FoliageAllocator());
        CHECK(surface.rig.Tick() && surface.rig.Foliage().AppendCells(cells));
        return cells.Size();
    }

    SurfaceBench surface;
    FoliageInstanceSearch search;
    SoftObjectRef<FoliageType> type;
    // 놓은 것이 없는 동안에도 에셋을 메모리에 붙든다.
    Optional<LoadTicket> heldType;
    RecordingSink sink;
    Optional<FoliagePaintType> grass;
    // 만든 편집하는 판의 수다.
    uint64 captured = 0;
};

inline bool IsSame(const Array<FoliageInstance>& left,
                   const Array<FoliageInstance>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::test::foliage_stroke
#endif
