// 새 지형 패치의 처음 설정(Docs/Design/Terrain 15.7절 — UE LandscapePatchComponent.cpp와
// LandscapeCircleHeightPatch.cpp의 OnComponentCreated).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainWorldNames.h"
#include "TerrainPatchChange.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchPlacement.h>
#include <World/Actor.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 우선순위의 걸음이다(UE와 같은 값).
constexpr double PatchHighestStep = 1.0;
constexpr double PatchSmallStep = 0.01;

// 새로 생긴 패치다.
struct CreatedPatch {
    ObjectHandle patch{};
    // 만든 순서다.
    usize order = 0;
    double priority = 0.0;
    bool isCopy = false;
};

// 새 패치를 먼저 만든 순서로, 그다음 복사본을 원래 우선순위 순서로 둔다.
bool CreatedPatchLess(const CreatedPatch& left, const CreatedPatch& right) noexcept {
    if (left.isCopy != right.isCopy) {
        return !left.isCopy;
    }

    if (left.isCopy && left.priority != right.priority) {
        return left.priority < right.priority;
    }

    return left.order < right.order;
}

Result<void> PatchCollectCreated(World& world, const TerrainWorldSubsystem& subsystem,
                                 Span<const ObjectHandle> created,
                                 Array<CreatedPatch>& out) noexcept {
    // 등록된 패치만 살아 있고 저장되는 패치다.
    const Span<const ObjectHandle> registered = subsystem.Patches();
    for (usize index = 0; index < created.Size(); ++index) {
        bool isPatch = false;
        for (const ObjectHandle patch : registered) {
            isPatch = isPatch || patch == created[index];
        }

        if (!isPatch) {
            continue;
        }

        CreatedPatch entry;
        entry.patch = created[index];
        entry.order = index;
        if (auto read =
                world.With<TerrainPatchComponent>(created[index],
                                                  [&](TerrainPatchComponent& patch) noexcept {
                                                      entry.priority = patch.Priority();
                                                      entry.isCopy = patch.IsPlaced();
                                                  });
            !read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto added = out.TryPushBack(entry); !added) {
            return added;
        }
    }

    out.Sort(&CreatedPatchLess);
    return Result<void>::Success();
}

// layer에 붙은 patch 밖의 패치 가운데 가장 높은 우선순위다. 기본값보다 낮지 않다(UE
// GetHighestPatchPriority).
Result<double> PatchHighestPriority(World& world, const TerrainWorldSubsystem& subsystem,
                                    const Guid& layer, ObjectHandle patch) noexcept {
    double highest = TerrainPatchComponent::DefaultPriority;
    for (const ObjectHandle other : subsystem.Patches()) {
        if (other == patch) {
            continue;
        }

        if (auto read = world.With<TerrainPatchComponent>(
                other,
                [&](TerrainPatchComponent& component) noexcept {
                    if (component.EditLayer() == layer && component.Priority() > highest) {
                        highest = component.Priority();
                    }
                });
            !read) {
            return Result<double>::Failure(read.Error());
        }
    }

    return Result<double>::Success(highest);
}

Result<void> PatchInitializePriority(World& world, const TerrainWorldSubsystem& subsystem,
                                     ObjectHandle patch, TerrainPatchChange& change) noexcept {
    double own = 0.0;
    Guid layer;
    TerrainPatchPriorityInitialization initialization =
        TerrainPatchPriorityInitialization::KeepOriginal;
    if (auto read =
            world.With<TerrainPatchComponent>(patch,
                                              [&](TerrainPatchComponent& component) noexcept {
                                                  own = component.Priority();
                                                  layer = component.EditLayer();
                                                  initialization =
                                                      component.PriorityInitialization();
                                              });
        !read) {
        return read;
    }

    if (initialization == TerrainPatchPriorityInitialization::SmallIncrement) {
        change.priority = own + PatchSmallStep;
    }

    // 붙지 못했으면 견줄 패치가 없어 값을 그대로 둔다.
    if (initialization == TerrainPatchPriorityInitialization::AcquireHighest && layer != Guid{}) {
        auto highest = PatchHighestPriority(world, subsystem, layer, patch);
        if (!highest) {
            return Result<void>::Failure(highest.Error());
        }

        change.priority = highest.Value() + PatchHighestStep;
    }

    return Result<void>::Success();
}

// 소유 Actor의 경계 상자다.
struct PatchActorBox {
    Vec3d low{};
    Vec3d high{};
    bool hasAny = false;

    void Add(const ComponentBounds& bounds) noexcept {
        const Vec3d boxLow = bounds.origin - bounds.boxExtent;
        const Vec3d boxHigh = bounds.origin + bounds.boxExtent;
        low = hasAny ? Vec3d(math::Min(low.x, boxLow.x), math::Min(low.y, boxLow.y),
                             math::Min(low.z, boxLow.z))
                     : boxLow;
        high = hasAny ? Vec3d(math::Max(high.x, boxHigh.x), math::Max(high.y, boxHigh.y),
                              math::Max(high.z, boxHigh.z))
                      : boxHigh;
        hasAny = true;
    }
};

// 원 패치면 소유 Actor의 바닥에 맞춘 자리와 크기를 change에 넣는다.
Result<void> PatchFitToActor(World& world, ObjectHandle patch,
                             TerrainPatchChange& change) noexcept {
    bool isCircle = false;
    if (auto read =
            world.With<TerrainPatchComponent>(patch,
                                              [&](TerrainPatchComponent& component) noexcept {
                                                  isCircle = component.AsCircle() != nullptr;
                                              });
        !read || !isCircle) {
        return read;
    }

    PatchActorBox box;
    if (auto read =
            world.With<Actor>(world.GetOwningActor(patch),
                              [&](Actor& actor) noexcept -> Result<void> {
                                  for (const ObjectHandle handle : actor.Components()) {
                                      auto added = world.With<PrimitiveComponent>(
                                          handle, [&](PrimitiveComponent& primitive) noexcept {
                                              if (primitive.IsRegistered()) {
                                                  box.Add(primitive.Bounds());
                                              }
                                          });
                                      // 다른 종류의 component는 경계가 없다.
                                      if (!added && added.Error() != ErrorCode::TypeMismatch) {
                                          return added;
                                      }
                                  }

                                  return Result<void>::Success();
                              });
        !read) {
        return read;
    }

    const Vec3d extent = (box.high - box.low) * 0.5;
    const double radius = math::Sqrt(extent.x * extent.x + extent.y * extent.y);
    if (!box.hasAny || !math::IsFinite(radius) || radius <= 0.0) {
        return Result<void>::Success();
    }

    const Vec3d bottom((box.low.x + box.high.x) * 0.5, (box.low.y + box.high.y) * 0.5, box.low.z);
    auto placed =
        world.With<TerrainPatchComponent>(patch, [&](TerrainPatchComponent& component) noexcept {
            return component.TryRelativeTransformForWorld(bottom, component.WorldQuaternion());
        });
    // 부모의 scale이 0이면 자리를 옮길 수 없다. 놓은 것은 놓은 것이라 값은 그대로 둔다.
    if (!placed && placed.Error() == ErrorCode::InvalidArgument) {
        Log::Warning(LogTerrainTools,
                     "The new terrain patch of actor '{Actor}' keeps its location and size: its "
                     "parent has a zero scale",
                     TerrainWorldObjectName(world, world.GetOwningActor(patch)).View());
        return Result<void>::Success();
    }

    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    change.relativeTransform = placed.Value();
    change.radius = static_cast<float>(radius);
    change.falloff = static_cast<float>(radius * 0.5);
    return Result<void>::Success();
}

// 새 패치 하나를 지형에 붙인다. 붙일 곳이 없는 것은 실패가 아니다.
Result<void> PatchBindCreated(World& world, ObjectHandle patch, const TerrainSettings& settings,
                              TerrainChangeSink& sink) noexcept {
    auto bound = TerrainPatchBinding::Bind(world, patch, settings, sink);
    if (bound ||
        (bound.Error() != ErrorCode::NotFound && bound.Error() != ErrorCode::CapacityExceeded)) {
        return bound;
    }

    const String actor = TerrainWorldObjectName(world, world.GetOwningActor(patch));
    if (bound.Error() == ErrorCode::NotFound) {
        Log::Warning(LogTerrainTools,
                     "The new terrain patch of actor '{Actor}' does nothing: the level has no "
                     "terrain. Assign one to the patch after creating it",
                     actor.View());
    } else {
        Log::Warning(LogTerrainTools,
                     "The new terrain patch of actor '{Actor}' does nothing: the terrain has no "
                     "patch edit layer and already has the maximum of {Count} edit layers",
                     actor.View(), settings.maxNumberOfLayers);
    }

    return Result<void>::Success();
}

// patch가 붙은 지형도 objects에 있는지다.
Result<bool> PatchCameWithTerrain(World& world, ObjectHandle patch,
                                  Span<const ObjectHandle> objects) noexcept {
    auto terrain = TerrainPatchBinding::FindTerrain(world, patch);
    if (!terrain) {
        return Result<bool>::Failure(terrain.Error());
    }

    for (const ObjectHandle object : objects) {
        if (!terrain.Value().IsNull() && object == terrain.Value()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> PatchPlaceOne(World& world, const TerrainWorldSubsystem& subsystem,
                           const CreatedPatch& created, Span<const ObjectHandle> objects,
                           const TerrainSettings& settings, TerrainChangeSink& sink) noexcept {
    // 복사본도 붙인다(UE와 같다): 원본의 지형이 없는 레벨에 붙여 넣었을 수 있다. 이미 붙었으면
    // 아무것도 쓰지 않는다.
    if (auto bound = PatchBindCreated(world, created.patch, settings, sink); !bound) {
        return bound;
    }

    if (created.isCopy) {
        auto together = PatchCameWithTerrain(world, created.patch, objects);
        if (!together) {
            return Result<void>::Failure(together.Error());
        }

        if (together.Value()) {
            return Result<void>::Success();
        }
    }

    TerrainPatchChange change;
    if (!created.isCopy) {
        if (auto fitted = PatchFitToActor(world, created.patch, change); !fitted) {
            return fitted;
        }

        change.marksPlaced = true;
    }

    if (auto initialized = PatchInitializePriority(world, subsystem, created.patch, change);
        !initialized) {
        return initialized;
    }

    return WriteTerrainPatch(world, created.patch, change);
}

} // namespace

Result<usize> TerrainPatchPlacement::PlaceCreated(World& world, Span<const ObjectHandle> created,
                                                  const TerrainSettings& settings,
                                                  TerrainChangeSink& sink) noexcept {
    using PlaceResult = Result<usize>;
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Patches().IsEmpty() || created.IsEmpty()) {
        return PlaceResult::Success(0);
    }

    Array<CreatedPatch> patches(TerrainAllocator());
    if (auto collected = PatchCollectCreated(world, *subsystem, created, patches); !collected) {
        Log::Error(LogTerrainTools, "The new terrain patches could not be listed: {Error}",
                   ErrorCodeName(collected.Error()));
        return PlaceResult::Failure(collected.Error());
    }

    usize count = 0;
    ErrorCode first = ErrorCode::None;
    for (const CreatedPatch& patch : patches) {
        auto placed = PatchPlaceOne(world, *subsystem, patch, created, settings, sink);
        if (placed) {
            ++count;
            continue;
        }

        Log::Error(LogTerrainTools,
                   "The new terrain patch of actor '{Actor}' could not be set up: {Error}",
                   TerrainWorldObjectName(world, world.GetOwningActor(patch.patch)).View(),
                   ErrorCodeName(placed.Error()));
        first = first == ErrorCode::None ? placed.Error() : first;
    }

    return first == ErrorCode::None ? PlaceResult::Success(count) : PlaceResult::Failure(first);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
