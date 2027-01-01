#include <FoliageTools/Edit/FoliageTypeEdits.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Actors/FoliageActorPlace.h"
#include "../Cells/FoliageCellAccess.h"
#include "../Stroke/FoliageStrokeEdits.h"

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks {

namespace {

// 한 칸에서 고칠 묶음이다.
struct FoliageTypeBlock {
    // FoliageCellComponent다.
    ObjectHandle cell;
    uint32 block = 0;
    Array<uint32> ids{FoliageAllocator()};
    Array<FoliageInstance> instances{FoliageAllocator()};
};

// cell에서 type의 묶음을 복사한다. 없거나 빈 묶음이면 ids가 비어 있다.
Result<void> ReadFoliageTypeBlock(World& world, const SoftObjectRef<FoliageType>& type,
                                  FoliageTypeBlock& out) noexcept {
    out.ids.Clear();
    out.instances.Clear();
    return world.With<FoliageCellComponent>(
        out.cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            for (usize index = 0; index < component.Blocks().Size(); ++index) {
                if (component.Types()[index] != type) {
                    continue;
                }

                out.block = static_cast<uint32>(index);
                const Array<FoliageInstance>& placed = component.Blocks()[index].instances;
                if (auto reserved = out.ids.TryReserve(placed.Size()); !reserved) {
                    return reserved;
                }

                for (const FoliageInstance& instance : placed) {
                    (void)out.ids.TryPushBack(instance.id);
                }

                return out.instances.TryAppend(placed.View());
            }

            return Result<void>::Success();
        });
}

// 묶음의 Actor가 모두 actorClass인지다. Actor가 없는 식생은 보지 않는다.
bool HasOnlyFoliageActorsOf(World& world, const FoliageTypeBlock& block,
                            TypeId actorClass) noexcept {
    for (const uint32 id : block.ids) {
        auto entity = world.With<FoliageCellComponent>(
            block.cell, [&](const FoliageCellComponent& component) noexcept {
                return component.FindActor(block.block, id);
            });
        const ObjectHandle actor =
            entity ? ResolveFoliageActor(world, block.cell, entity.Value()) : ObjectHandle{};
        if (actor.IsNull()) {
            continue;
        }

        auto type = world.Objects().AcquireType(world.Access(), actor);
        if (!type || !(type.Value().Id() == actorClass)) {
            return false;
        }
    }

    return true;
}

// type의 묶음마다 edit(edits, 묶음)을 부르고 한 번에 기록한다. 실패하면 모두 되돌린다.
template <class Edit>
Result<FoliageTypeEditOutcome> EditFoliageOfType(World& world,
                                                 const SoftObjectRef<FoliageType>& type,
                                                 FoliageChangeSink& sink, Edit edit) noexcept {
    using Out = Result<FoliageTypeEditOutcome>;
    if (type.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (auto recording = sink.CheckRecording(); !recording) {
        return Out::Failure(recording.Error());
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return Out::Failure(collected.Error());
    }

    FoliageInstanceSearch search(world);
    FoliageStrokeEdits edits(world, search);
    FoliageTypeEditOutcome outcome;
    FoliageTypeBlock block;
    auto edited = Result<void>::Success();
    for (const ObjectHandle cell : cells) {
        block.cell = cell;
        edited = ReadFoliageTypeBlock(world, type, block);
        if (!edited) {
            break;
        }

        if (block.ids.IsEmpty()) {
            continue;
        }

        if (EditableFoliageLevel(world, sink, cell).IsNull()) {
            outcome.refusedByLevel += block.ids.Size();
            continue;
        }

        edited = edit(edits, block);
        if (!edited) {
            break;
        }

        outcome.changed += block.ids.Size();
    }

    auto committed = edited ? edits.Commit(sink) : Result<bool>::Failure(edited.Error());
    if (!committed) {
        edits.Revert();
        return Out::Failure(committed.Error());
    }

    return Out::Success(outcome);
}

} // namespace

Result<FoliageTypeEditOutcome> ReplaceFoliageType(World& world,
                                                  const SoftObjectRef<FoliageType>& from,
                                                  const FoliagePaintType& to,
                                                  FoliageChangeSink& sink) noexcept {
    if (from == to.Type()) {
        return Result<FoliageTypeEditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    return EditFoliageOfType(
        world, from, sink,
        [&](FoliageStrokeEdits& edits, FoliageTypeBlock& block) noexcept -> Result<void> {
            auto newBlock = world.With<FoliageCellComponent>(
                block.cell, [&to](FoliageCellComponent& component) noexcept {
                    return component.FindOrAddType(to.Type());
                });
            if (!newBlock) {
                return Result<void>::Failure(newBlock.Error());
            }

            if (!to.KeepsBase()) {
                for (FoliageInstance& instance : block.instances) {
                    instance.base = FoliageInstance::NoBase;
                }
            }

            const TypeId actorClass = to.ActorClass();
            const bool keepsActors =
                !(actorClass == TypeId{}) && HasOnlyFoliageActorsOf(world, block, actorClass);
            return edits.MoveTo(block.cell, block.block, block.ids.View(), block.cell,
                                newBlock.Value(), block.instances.View(), actorClass,
                                keepsActors ? FoliageStrokeEdits::MovedActors::Keep
                                            : FoliageStrokeEdits::MovedActors::Replace);
        });
}

Result<FoliageTypeEditOutcome> RemoveFoliageType(World& world,
                                                 const SoftObjectRef<FoliageType>& type,
                                                 FoliageChangeSink& sink) noexcept {
    return EditFoliageOfType(world, type, sink,
                             [](FoliageStrokeEdits& edits, const FoliageTypeBlock& block) noexcept {
                                 return edits.Remove(block.cell, block.block, block.ids.View());
                             });
}

Result<usize> CountFoliageOfType(World& world, const SoftObjectRef<FoliageType>& type) noexcept {
    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return Result<usize>::Failure(collected.Error());
    }

    usize count = 0;
    for (const ObjectHandle cell : cells) {
        (void)world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept {
                for (usize index = 0; index < component.Types().Size(); ++index) {
                    count += component.Types()[index] == type
                                 ? component.InstanceCount(static_cast<uint32>(index))
                                 : 0;
                }
            });
    }

    return Result<usize>::Success(count);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
