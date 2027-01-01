// 심을 볼륨의 값(Docs/Design/Foliage 13.7절).
#include <FoliageTools/Spawn/FoliageSpawnVolume.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/Volumes/FoliageBlockingVolume.generated.h>
#include <Foliage/Volumes/FoliageBlockingVolume.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Foliage/Volumes/FoliageVolumeBox.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliageSpawn("FoliageSpawn");

Result<FoliageSpawnBox> ReadFoliageSpawnBox(World& world, ObjectHandle box) noexcept {
    return world.With<FoliageVolumeBox>(
        box, [](const FoliageVolumeBox& value) noexcept { return FoliageSpawnBox::Of(value); });
}

// blocker가 volume을 막으면 그 값을 out에 더한다.
Result<void> AddFoliageBlocker(World& world, ObjectHandle blocker, ObjectHandle volume,
                               Array<FoliageSpawnBlocker>& out) noexcept {
    FoliageSpawnBlocker made;
    ObjectHandle box;
    EntityRef target(FoliageAllocator());
    bool hasTarget = false;
    auto copied = world.With<FoliageBlockingVolume>(
        blocker, [&](const FoliageBlockingVolume& value) noexcept -> Result<void> {
            box = value.BoxHandle();
            made.useFalloffCurve = value.useFalloffCurve;
            hasTarget = !value.targetVolume.IsNull();
            auto ref = value.targetVolume.ToRef(FoliageAllocator());
            if (!ref) {
                return Result<void>::Failure(ref.Error());
            }

            target = Move(ref.Value());
            return made.falloffCurve.TryCopyFrom(value.falloffCurve);
        });
    if (!copied) {
        return copied;
    }

    if (hasTarget) {
        auto level = world.GetActorLevel(blocker);
        const ObjectHandle blocked = world.Resolve(target, level ? level.Value() : ObjectHandle{});
        if (blocked.IsNull()) {
            Log::Warning(LogFoliageSpawn,
                         "A procedural foliage blocking volume has a target volume that does not "
                         "exist, so it blocks nothing");
        }

        if (blocked != volume) {
            return Result<void>::Success();
        }
    }

    auto read = ReadFoliageSpawnBox(world, box);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    made.box = read.Value();
    made.entity = world.GetEntityId(blocker);
    return out.TryPushBack(Move(made));
}

} // namespace

Result<FoliageSpawnVolume> FoliageSpawnVolume::Read(World& world, ObjectHandle actor) noexcept {
    using Out = Result<FoliageSpawnVolume>;
    FoliageSpawnVolume out;
    ObjectHandle box;
    auto copied = world.With<FoliageVolume>(actor, [&](const FoliageVolume& value) noexcept {
        box = value.BoxHandle();
        out.filter.terrain = value.allowTerrain;
        out.filter.staticMeshes = value.allowStaticMesh;
        out.filter.translucent = value.allowTranslucent;
        out.filter.foliage = value.allowFoliage;
    });
    if (!copied) {
        return Out::Failure(copied.Error());
    }

    auto read = ReadFoliageSpawnBox(world, box);
    if (!read) {
        return Out::Failure(read.Error());
    }

    out.actor = actor;
    out.entity = world.GetEntityId(actor);
    out.box = read.Value();
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Out::Success(Move(out));
    }

    for (const ObjectHandle blocker : foliage->BlockingVolumes()) {
        if (world.IsPendingDestroy(blocker)) {
            continue;
        }

        if (auto added = AddFoliageBlocker(world, blocker, actor, out.blockers); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(Move(out));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
