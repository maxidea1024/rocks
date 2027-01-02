// 묶음의 인스턴스를 놓기(Docs/Design/Foliage 8.5절, 8.7절 — UE FFoliageStaticMesh).
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageVariation.h>
#include <Foliage/Display/FoliageDisplayActor.generated.h>
#include <Foliage/Display/FoliageDisplayActor.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.generated.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.h>
#include <World/Component.generated.h>
#include <World/EntityRef.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/BakedInstanceOrigin.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "../FoliageLog.h"
#include "FoliageWorldSubsystemState.h"

namespace rocks {

namespace {

// 컴포넌트 하나에 담는 인스턴스 수다. 장치의 장면 한도가 더 작으면 그것을 쓴다.
constexpr uint32 MaxInstancesPerPart = 65536;

} // namespace

void FoliageWorldSubsystem::State::Tick() noexcept {
    for (const ObjectHandle actor : retiredActors) {
        // Level과 함께 이미 사라졌으면 할 일이 없다.
        (void)world.DestroyActor(actor);
    }

    retiredActors.Clear();
    // 이 Tick이 끝내지 못한 일이 있는지다. 아래의 일은 스스로 hasPending을 세우지만 대부분은 이
    // Tick에 끝난다.
    bool isWaiting = false;
#if ROCKS_WITH_EDITOR_DATA
    isWaiting = !SyncLiveTypes();
#endif
    if (cells.IsEmpty()) {
        hasPending = isWaiting;
#if ROCKS_WITH_EDITOR_DATA
        actorLinks.Sync(world, cells.View());
#endif
        return;
    }

    ReadConsole();
    const usize budget = static_cast<usize>(math::Max(console.maxInstancesPerFrame, 1));
    usize placed = 0;
    for (const UniquePtr<FoliageDisplayCell>& owned : cells) {
        FoliageDisplayCell& cell = *owned;
        if (!SyncCell(cell)) {
            continue;
        }

        if (!cell.isDiscardKnown) {
            cell.isDiscardKnown = true;
            cell.discardsOnLoad = IsGameWorld() && console.discardOnLoad;
        }

        for (usize index = 0; index < cell.blocks.Size(); ++index) {
            FoliageDisplayBlock& block = cell.blocks[index];
            const bool isLeaving = block.state == FoliageDisplayState::Actors ||
                                   block.state == FoliageDisplayState::Failed;
            if (isLeaving && block.values) {
                // 보이던 타입이 Actor를 놓는 타입이 되었거나, 저장한 적 없는 타입을 닫았다.
                DestroyParts(block, 0);
                block.values = {};
                block.needsNewParts = false;
            }

            isWaiting = isWaiting || block.state == FoliageDisplayState::Loading;
            if (block.state != FoliageDisplayState::Ready) {
                continue;
            }

            const Placement at{cell, block, static_cast<uint32>(index)};
            if (!block.isStale) {
#if ROCKS_WITH_EDITOR_DATA
                if (block.needsOrigins) {
                    block.needsOrigins = false;
                    WriteOrigins(at);
                }
#endif
                continue;
            }

            // 캐릭터가 아직 없는 나무를 지나가지 않게 게임의 결과를 바꾸는 식생은 기다리지 않는다.
            const bool isImmediate = IsGameWorld() && block.AffectsPlay();
            if (!isImmediate && placed >= budget) {
                isWaiting = true;
                continue;
            }

            const usize count = PlaceBlock(at);
            placed += isImmediate ? 0 : count;
#if ROCKS_WITH_EDITOR_DATA
            isWaiting = isWaiting || block.needsOrigins;
#endif
        }
    }

    hasPending = isWaiting;
#if ROCKS_WITH_EDITOR_DATA
    if (world.Kind() == WorldKind::Editor) {
        actorLinks.Sync(world, cells.View());
    }
#endif
}

void FoliageWorldSubsystem::State::ReadConsole() noexcept {
    FoliageConsoleValues next = FoliageConsoleValues::Current();
    if (isDensityPaused) {
        next.densityScale = 1.0f;
    }

    if (isConsoleRead && next == console) {
        return;
    }

    const bool isDensityChanged = next.densityScale != console.densityScale;
    const bool isCullChanged = next.cullDistanceScale != console.cullDistanceScale;
    isConsoleRead = true;
    console = next;
    for (const UniquePtr<FoliageDisplayCell>& cell : cells) {
        for (FoliageDisplayBlock& block : cell->blocks) {
            block.isStale = block.isStale || (isDensityChanged && block.ScalesDensity());
            if (!isCullChanged || block.parts.IsEmpty() ||
                !block.values->enableCullDistanceScaling) {
                continue;
            }

            for (const FoliageDisplayPart& part : block.parts) {
                (void)world.With<FoliageInstancedStaticMeshComponent>(
                    part.component, [&](FoliageInstancedStaticMeshComponent& component) noexcept {
                        component.SetCullDistances(
                            block.values->ScaledStartCullDistance(console.cullDistanceScale),
                            block.values->ScaledEndCullDistance(console.cullDistanceScale));
                    });
            }
        }
    }
}

usize FoliageWorldSubsystem::State::PlaceBlock(const Placement& at) noexcept {
    // 실패해도 다시 하지 않는다. 같은 까닭으로 매 프레임 실패하지 않게 한다. 묶음이나 타입이나
    // 배율이 바뀌면 다시 한다.
    at.block.isStale = false;
    auto placed = TryPlaceBlock(at);
    if (placed) {
        return placed.Value();
    }

    // 일부만 바뀐 묶음을 남기지 않는다.
    DestroyParts(at.block, 0);
    Log::Error(foliage::LogFoliage,
               "Foliage type {Asset} of cell (slot {Slot}) is not shown: {Error}", at.block.type,
               at.cell.component.slot, ErrorCodeName(placed.Error()));
    return 0;
}

Result<usize> FoliageWorldSubsystem::State::TryPlaceBlock(const Placement& at) noexcept {
    if (auto selected = SelectInstances(at); !selected) {
        return Result<usize>::Failure(selected.Error());
    }

    if (at.block.needsNewParts) {
        DestroyParts(at.block, 0);
        at.block.needsNewParts = false;
    }

    // 장면의 한도를 넘는 컴포넌트는 통째로 그려지지 않는다.
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    const usize limit =
        math::Max(scene != nullptr ? math::Min(MaxInstancesPerPart, scene->MaxSceneInstances())
                                   : MaxInstancesPerPart,
                  1u);
    const Span<const uint32> kept = scratchKept.View();
    const Array<FoliageMeshPiece>& pieces = at.block.values->pieces;
    usize count = 0;
    usize placedCount = 0;
    for (usize piece = 0; piece < pieces.Size(); ++piece) {
        // 식생 하나의 인스턴스는 나누지 않는다.
        const usize perPlant = pieces[piece].transforms.Size();
        const usize plants = math::Max<usize>(limit / perPlant, 1);
        for (usize first = 0; first < kept.Size(); first += plants) {
            if (count < at.block.parts.Size() && at.block.parts[count].piece != piece) {
                // 앞 조각의 컴포넌트 수가 달라져 자리가 밀렸다.
                DestroyParts(at.block, count);
            }

            const usize size = math::Min(plants, kept.Size() - first);
            if (auto placed =
                    PlacePart(at, count, static_cast<uint32>(piece), kept.Slice(first, size));
                !placed) {
                return Result<usize>::Failure(placed.Error());
            }

            ++count;
            placedCount += size * perPlant;
        }
    }

    DestroyParts(at.block, count);
#if ROCKS_WITH_EDITOR_DATA
    FoliageDisplayBlock& block = at.block;
    const bool isEdited = world.Kind() == WorldKind::Editor && block.placedRevision != 0 &&
                          block.placedRevision != block.revision;
    block.placedRevision = block.revision;
    block.needsOrigins =
        isEdited && !block.parts.IsEmpty() && block.values->OccludesBakedLight(block.hasCollision);
#endif
    WriteOrigins(at);
    return Result<usize>::Success(placedCount);
}

void FoliageWorldSubsystem::State::WriteOrigins(const Placement& at) noexcept {
    uint32 duplicate = 0;
#if ROCKS_WITH_EDITOR_DATA
    const bool needsHash =
        !at.block.needsOrigins && at.block.values->OccludesBakedLight(at.block.hasCollision);
    ContentHash placements;
#endif
    (void)world.With<FoliageCellComponent>(
        at.cell.component, [&](const FoliageCellComponent& cell) noexcept {
            duplicate = cell.DuplicateNumber(at.blockIndex);
#if ROCKS_WITH_EDITOR_DATA
            placements = needsHash ? cell.PlacementHash(at.blockIndex) : placements;
#endif
        });
    for (const FoliageDisplayPart& part : at.block.parts) {
        const FoliageMeshPiece& piece = at.block.values->pieces[part.piece];
        BakedInstanceOrigin origin;
        origin.component = at.cell.component;
        origin.group = LightBakeInstanceGroup{at.block.type.value, piece.part, 0, duplicate};
#if ROCKS_WITH_EDITOR_DATA
        origin.placedHash = needsHash ? piece.HashPlaced(placements) : ContentHash{};
#endif
        (void)world.With<FoliageInstancedStaticMeshComponent>(
            part.component, [&](FoliageInstancedStaticMeshComponent& component) noexcept {
                component.SetBakedOrigin(origin);
            });
    }
}

Result<void> FoliageWorldSubsystem::State::SelectInstances(const Placement& at) noexcept {
    scratchKept.Clear();
    if (at.cell.discardsOnLoad && at.block.values->enableDiscardOnLoad) {
        return Result<void>::Success();
    }

    ObjectHandle owner;
    (void)world.With<FoliageCellComponent>(
        at.cell.component,
        [&](FoliageCellComponent& component) noexcept { owner = component.GetOwner(); });
    IntVec2 number{};
    // 칸 Actor가 아닌 곳에 둔 컴포넌트는 번호가 없다. 그래도 값은 정해진다.
    (void)world.With<FoliageCellActor>(
        owner, [&](FoliageCellActor& actor) noexcept { number = actor.cell; });
    const float density = at.block.ScalesDensity() ? console.densityScale : 1.0f;
    return world.With<FoliageCellComponent>(
        at.cell.component, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            if (auto read = component.CollectInstances(at.blockIndex, number, scratchPlaced);
                !read) {
                return read;
            }

            if (auto reserved = scratchKept.TryReserve(scratchPlaced.Size()); !reserved) {
                return reserved;
            }

            const Span<const uint32> removed = component.RemovedInstances(at.blockIndex);
            usize next = 0;
            for (usize index = 0; index < scratchPlaced.Size(); ++index) {
                const uint32 source = static_cast<uint32>(index);
                if (next < removed.Size() && removed[next] == source) {
                    ++next;
                    continue;
                }

                if (FoliageVariation::IsKept(scratchPlaced[index].variation, density)) {
                    (void)scratchKept.TryPushBack(source);
                }
            }

            return Result<void>::Success();
        });
}

Result<void> FoliageWorldSubsystem::State::PlacePart(const Placement& at, usize index, uint32 piece,
                                                     Span<const uint32> plants) noexcept {
    const FoliageMeshPiece& shape = at.block.values->pieces[piece];
    const usize perPlant = shape.transforms.Size();
    const usize count = plants.Size() * perPlant;
    Array<InstancedStaticMeshInstanceData> placed(FoliageAllocator());
    Array<float> randoms(FoliageAllocator());
    Array<uint32> sources(FoliageAllocator());
    if (!placed.TryResize(count) || !randoms.TryResize(count) || !sources.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize slot = 0;
    for (const uint32 source : plants) {
        const FoliagePlacedInstance& plant = scratchPlaced[source];
        auto pose = plant.ToTransform();
        if (!pose) {
            return Result<void>::Failure(pose.Error());
        }

        const float random = FoliageVariation::Random(plant.variation);
        for (usize offset = 0; offset < perPlant; ++offset) {
            placed[slot].transform = shape.Place(pose.Value(), offset);
            randoms[slot] = random;
            sources[slot] = source;
            ++slot;
        }
    }

    InstancedStaticMeshInstances instances(FoliageAllocator());
    if (auto assigned = instances.Assign(Move(placed), Array<float>(FoliageAllocator()), 0);
        !assigned) {
        return assigned;
    }

    if (auto assigned = instances.SetRandoms(Move(randoms)); !assigned) {
        return assigned;
    }

#if ROCKS_WITH_EDITOR_DATA
    Array<uint32> ids(FoliageAllocator());
    if (auto copied = CopyIds(at, sources.View(), ids); !copied) {
        return copied;
    }
#endif

    Array<FoliageDisplayPart>& parts = at.block.parts;
    if (index < parts.Size()) {
        Result<void> set = world.With<FoliageInstancedStaticMeshComponent>(
            parts[index].component,
            [&](FoliageInstancedStaticMeshComponent& component) noexcept -> Result<void> {
                return component.SetInstances(Move(instances));
            });
        if (set) {
            parts[index].sources = Move(sources);
#if ROCKS_WITH_EDITOR_DATA
            parts[index].ids = Move(ids);
#endif
        }

        return set;
    }

    if (auto reserved = parts.TryReserve(index + 1); !reserved) {
        return reserved;
    }

    auto added = AddPart(at, Move(instances), static_cast<uint32>(index), piece);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    (void)parts.TryEmplaceBack();
    parts[index].component = added.Value();
    parts[index].piece = piece;
    parts[index].sources = Move(sources);
#if ROCKS_WITH_EDITOR_DATA
    parts[index].ids = Move(ids);
#endif
    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
void FoliageWorldSubsystem::State::SetPickable(bool pickable) noexcept {
    if (isPickable == pickable) {
        return;
    }

    isPickable = pickable;
    for (const UniquePtr<FoliageDisplayCell>& cell : cells) {
        for (const FoliageDisplayBlock& block : cell->blocks) {
            for (const FoliageDisplayPart& part : block.parts) {
                (void)world.With<FoliageInstancedStaticMeshComponent>(
                    part.component, [&](FoliageInstancedStaticMeshComponent& component) noexcept {
                        component.SetSelectable(pickable);
                    });
            }
        }
    }
}

Result<void> FoliageWorldSubsystem::State::CopyIds(const Placement& at, Span<const uint32> sources,
                                                   Array<uint32>& out) noexcept {
    return world.With<FoliageCellComponent>(
        at.cell.component, [&](const FoliageCellComponent& cell) noexcept -> Result<void> {
            if (at.blockIndex >= cell.Blocks().Size()) {
                return Result<void>::Success();
            }

            const Array<FoliageInstance>& instances = cell.Blocks()[at.blockIndex].instances;
            if (auto reserved = out.TryReserve(sources.Size()); !reserved) {
                return reserved;
            }

            for (const uint32 source : sources) {
                if (source >= instances.Size()) {
                    // 쿠킹한 데이터에서 놓은 칸이다.
                    out.Clear();
                    break;
                }

                (void)out.TryPushBack(instances[source].id);
            }

            return Result<void>::Success();
        });
}

Optional<FoliageDisplayedInstance>
FoliageWorldSubsystem::State::FindDisplayed(ObjectHandle cell, uint32 block,
                                            uint32 id) const noexcept {
    const FoliageDisplayCell* found = IsGameWorld() ? nullptr : Find(cell);
    if (found == nullptr || block >= found->blocks.Size()) {
        return {};
    }

    for (const FoliageDisplayPart& part : found->blocks[block].parts) {
        // 편집 World에서는 놓은 차례가 식생 번호 순이다.
        usize first = 0;
        usize last = part.ids.Size();
        while (first < last) {
            const usize middle = first + (last - first) / 2;
            if (part.ids[middle] < id) {
                first = middle + 1;
            } else {
                last = middle;
            }
        }

        if (first < part.ids.Size() && part.ids[first] == id) {
            FoliageDisplayedInstance shown;
            shown.component = part.component;
            shown.index = static_cast<int32>(first);
            return Optional<FoliageDisplayedInstance>(shown);
        }
    }

    return {};
}
#endif

Result<ObjectHandle> FoliageWorldSubsystem::State::AddPart(const Placement& at,
                                                           InstancedStaticMeshInstances&& instances,
                                                           uint32 part, uint32 piece) noexcept {
    auto actor = EnsureActor(at.cell);
    if (!actor) {
        return actor;
    }

    ObjectHandle root;
    (void)world.With<FoliageDisplayActor>(actor.Value(), [&](FoliageDisplayActor& value) noexcept {
        root = value.SceneRootHandle();
    });
    auto added = world.AddComponentDeferred<FoliageInstancedStaticMeshComponent>(actor.Value());
    if (!added) {
        return added;
    }

    const ObjectHandle component = added.Value();
    Result<void> ready = world.With<FoliageInstancedStaticMeshComponent>(
        component, [&](FoliageInstancedStaticMeshComponent& value) noexcept -> Result<void> {
            if (auto set = at.block.values->Apply(value, piece, at.block.hasCollision,
                                                  console.cullDistanceScale);
                !set) {
                return set;
            }

            if (auto set = value.SetInstances(Move(instances)); !set) {
                return set;
            }

            value.SetVisibility(at.cell.isVisible);
#if ROCKS_WITH_EDITOR_DATA
            value.SetSelectable(isPickable);
#endif
            return value.AttachTo(root);
        });
    if (ready) {
        auto indexed =
            partsByComponent.Insert(component, PartPlace{at.cell.component, at.blockIndex, part});
        ready = indexed ? world.FinishAddingComponent(component)
                        : Result<void>::Failure(indexed.Error());
    }

    if (!ready) {
        (void)partsByComponent.Erase(component);
        (void)world.DestroyComponent(component);
        return Result<ObjectHandle>::Failure(ready.Error());
    }

    return added;
}

Result<ObjectHandle> FoliageWorldSubsystem::State::EnsureActor(FoliageDisplayCell& cell) noexcept {
    if (!cell.actor.IsNull()) {
        return Result<ObjectHandle>::Success(cell.actor);
    }

    ObjectHandle owner;
    (void)world.With<FoliageCellComponent>(
        cell.component,
        [&](FoliageCellComponent& component) noexcept { owner = component.GetOwner(); });
    auto level = world.GetActorLevel(owner);
    if (!level) {
        return level;
    }

    SpawnParams params = SpawnParams::At(cell.placed, level.Value());
    params.replacesRootTransform = true;
    params.transient = true;
    auto spawned = world.SpawnActor<FoliageDisplayActor>(params);
    if (!spawned) {
        return spawned;
    }

    (void)world.With<FoliageDisplayActor>(spawned.Value(),
                                          [&](FoliageDisplayActor& actor) noexcept {
                                              if (cell.isHiddenInGame) {
                                                  (void)actor.SetActorHiddenInGame(true);
                                              }

#if ROCKS_WITH_EDITOR_DATA
                                              if (cell.isHiddenInEditor) {
                                                  actor.SetTemporarilyHiddenInEditor(true);
                                              }
#endif
                                          });
    cell.actor = spawned.Value();
    return spawned;
}

void FoliageWorldSubsystem::State::DestroyParts(FoliageDisplayBlock& block, usize first) noexcept {
    while (block.parts.Size() > first) {
        const ObjectHandle component = block.parts[block.parts.Size() - 1].component;
        (void)partsByComponent.Erase(component);
        (void)world.DestroyComponent(component);
        (void)block.parts.TryPopBack();
    }
}

FoliageDisplayPart* FoliageWorldSubsystem::State::FindPart(const PartPlace& place) const noexcept {
    FoliageDisplayCell* cell = Find(place.cell);
    if (cell == nullptr || place.block >= cell->blocks.Size() ||
        place.part >= cell->blocks[place.block].parts.Size()) {
        return nullptr;
    }

    return &cell->blocks[place.block].parts[place.part];
}

Optional<FoliageInstancePlace> FoliageWorldSubsystem::State::FindInstance(ObjectHandle component,
                                                                          int32 index) noexcept {
    const PartPlace* place = partsByComponent.Find(component);
#if ROCKS_WITH_EDITOR_DATA
    if (place == nullptr) {
        auto owner = world.With<Component>(
            component, [](const Component& value) noexcept { return value.GetOwner(); });
        return owner ? FindActorInstance(owner.Value()) : Optional<FoliageInstancePlace>();
    }
#endif

    const FoliageDisplayPart* part = place != nullptr ? FindPart(*place) : nullptr;
    if (part == nullptr || index < 0 || static_cast<usize>(index) >= part->sources.Size()) {
        return {};
    }

    FoliageInstancePlace found;
    found.cell = place->cell;
    found.block = place->block;
    found.index = part->sources[static_cast<usize>(index)];
#if ROCKS_WITH_EDITOR_DATA
    if (static_cast<usize>(index) < part->ids.Size()) {
        // 편집 데이터가 바뀌고 아직 다시 놓지 않았으면 자리가 밀렸거나 지워졌을 수 있다.
        found.id = part->ids[static_cast<usize>(index)];
        if (!RefreshPlace(found)) {
            return {};
        }
    }
#endif

    return found;
}

#if ROCKS_WITH_EDITOR_DATA
bool FoliageWorldSubsystem::State::RefreshPlace(FoliageInstancePlace& place) const noexcept {
    auto exists = world.With<FoliageCellComponent>(
        place.cell, [&](const FoliageCellComponent& cell) noexcept {
            if (place.block >= cell.Blocks().Size()) {
                return false;
            }

            const FoliageEditBlock& block = cell.Blocks()[place.block];
            const usize at = block.Find(place.id);
            place.index = static_cast<uint32>(at);
            return at < block.instances.Size();
        });
    return exists && exists.Value();
}

Optional<FoliageInstancePlace>
FoliageWorldSubsystem::State::FindActorInstance(ObjectHandle actor) const noexcept {
    const FoliageActorLinks::Place* link = actorLinks.Find(actor);
    if (link == nullptr) {
        return {};
    }

    FoliageInstancePlace found;
    found.cell = link->cell;
    found.block = link->block;
    found.id = link->id;
    return RefreshPlace(found) ? Optional<FoliageInstancePlace>(found)
                               : Optional<FoliageInstancePlace>();
}

ObjectHandle FoliageWorldSubsystem::State::FindActor(ObjectHandle cell, uint32 block,
                                                     uint32 id) const noexcept {
    EntityRef ref(FoliageAllocator());
    auto owner =
        world.With<FoliageCellComponent>(cell, [&](const FoliageCellComponent& component) noexcept {
            ref.entity = component.FindActor(block, id);
            return component.GetOwner();
        });
    if (!owner || ref.entity == Guid{}) {
        return {};
    }

    auto level = world.GetActorLevel(owner.Value());
    return level ? world.Resolve(ref, level.Value()) : ObjectHandle{};
}
#endif

Result<void> FoliageWorldSubsystem::State::RemoveInstance(ObjectHandle component,
                                                          int32 index) noexcept {
    if (!IsGameWorld()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const PartPlace* place = partsByComponent.Find(component);
    FoliageDisplayPart* part = place != nullptr ? FindPart(*place) : nullptr;
    if (part == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (index < 0 || static_cast<usize>(index) >= part->sources.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PartPlace at = *place;
    if (Result<void> reserved = world.With<FoliageCellComponent>(
            at.cell,
            [&](FoliageCellComponent& cell) noexcept -> Result<void> {
                return cell.ReserveRemovedInstance(at.block);
            });
        !reserved) {
        return reserved;
    }

    const uint32 source = part->sources[static_cast<usize>(index)];
    if (auto removed = RemovePartInstance(*part, static_cast<usize>(index)); !removed) {
        return removed;
    }

    FoliageDisplayBlock& block = Find(at.cell)->blocks[at.block];
    if (!block.values->ShowsOneInstance()) {
        // 같은 식생의 다른 조각도 없앤다. 뒤에서부터 보면 자리를 옮긴 것은 이미 본 것이다.
        for (FoliageDisplayPart& other : block.parts) {
            for (usize next = other.sources.Size(); next > 0; --next) {
                if (other.sources[next - 1] == source && !RemovePartInstance(other, next - 1)) {
                    // 식생의 일부만 남기지 않게 다음 Tick에 다시 놓는다.
                    block.isStale = true;
                    hasPending = true;
                }
            }
        }
    }

    (void)world.With<FoliageCellComponent>(at.cell, [&](FoliageCellComponent& cell) noexcept {
        cell.AddRemovedInstance(at.block, source);
    });
    return Result<void>::Success();
}

Result<void> FoliageWorldSubsystem::State::RemovePartInstance(FoliageDisplayPart& part,
                                                              usize index) noexcept {
    if (Result<void> removed = world.With<FoliageInstancedStaticMeshComponent>(
            part.component,
            [index](FoliageInstancedStaticMeshComponent& value) noexcept -> Result<void> {
                return value.RemoveInstance(static_cast<int32>(index));
            });
        !removed) {
        return removed;
    }

    // 컴포넌트가 끝의 인스턴스를 빈 자리로 옮긴다(SetSupportRemoveAtSwap).
    (void)part.sources.TryRemoveAtSwap(index);
#if ROCKS_WITH_EDITOR_DATA
    if (index < part.ids.Size()) {
        (void)part.ids.TryRemoveAtSwap(index);
    }
#endif
    return Result<void>::Success();
}

} // namespace rocks
