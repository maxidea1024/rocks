// 지형의 component 크기 바꾸기(Docs/Design/Terrain 8.9.8절 TN7g1).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainObjectFields.h"
#include "../Patch/TerrainUnloadedPatches.h"
#include "../ScriptBrush/TerrainPendingBrushes.h"
#include "../Spline/TerrainSplineCopy.h"
#include "../TerrainToolsLog.h"
#include "TerrainComponentPlacer.h"
#include "TerrainEditLayerOpsShared.h"
#include "TerrainNewComponent.h"
#include "TerrainOwnerSetup.h"
#include "TerrainResizeMap.h"
#include "TerrainResizeSampler.h"
#include "TerrainVertexSource.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 새 지형에 옮길 것이다. 옛 지형을 읽는 동안 모두 만들어 둔다.
struct ResizedTerrain {
    TerrainResizeMap map;
    Guid terrainGuid{};
    // 옛 layer 순서의 새 GUID다.
    Array<Guid> layerGuids{TerrainAllocator()};
    // 새 지형의 격자 크기다(0이면 region 없음).
    int32 gridSize = 0;
    // 새 component다(행 우선).
    Array<TerrainNewComponent> components{TerrainAllocator()};
};

// 새 주인을 등록 전에 채운다. 실패하면 step에 실패한 일이 있다.
class ResizePrepare final : public TerrainSpawnPrepare {
public:
    ResizePrepare(ObjectHandle oldOwner, const TerrainLayerOpsStack& stack,
                  ResizedTerrain& resized) noexcept
        : oldOwner_(oldOwner), stack_(&stack), resized_(&resized) {
    }

    Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
        step_ = StringView("copy the terrain properties");
        if (auto set = CopyOwner(world, actor); !set) {
            return set;
        }

        if (resized_->gridSize == 0) {
            step_ = StringView("add the terrain components");
            if (auto added = TerrainAddOwnerComponents(world, actor, resized_->map.next,
                                                       resized_->components.View());
                !added) {
                return added;
            }
        }

        step_ = StringView("copy the edit layers");
        for (usize index = 0; index < stack_->layers.Size(); ++index) {
            if (auto copied =
                    CopyLayer(world, actor, stack_->layers[index], resized_->layerGuids[index]);
                !copied) {
                return copied;
            }
        }

        step_ = StringView("finish spawning the terrain owner");
        return Result<void>::Success();
    }

    StringView Step() const noexcept {
        return step_;
    }

private:
    Result<void> CopyOwner(World& world, ObjectHandle actor) noexcept {
        return world.With<Terrain>(actor, [&](Terrain& target) noexcept -> Result<void> {
            return world.With<Terrain>(oldOwner_, [&](Terrain& source) noexcept -> Result<void> {
                if (auto assigned = AssignTerrainSharedProperties(world, source, target);
                    !assigned) {
                    return assigned;
                }

                const TerrainSizing& next = resized_->map.next;
                target.terrainGuid = resized_->terrainGuid;
                target.componentSizeQuads = next.ComponentSizeQuads();
                target.subsectionSizeQuads = next.subsectionSizeQuads;
                target.numSubsections = next.numSubsections;
                target.gridSizeInComponents = resized_->gridSize;
                target.newRegionsSpatiallyLoaded = source.newRegionsSpatiallyLoaded;
                if (auto set = target.SetRuntimeGrid(source.RuntimeGrid()); !set) {
                    return set;
                }

                if (auto set = target.SetWorldLayers(source.WorldLayers()); !set) {
                    return set;
                }

                if (auto set = target.SetIncludeInHlod(source.IncludesInHlod()); !set) {
                    return set;
                }

                if (auto set = target.SetHlodLayer(source.HlodLayer()); !set) {
                    return set;
                }

                return target.SetLabel(source.Label());
            });
        });
    }

    Result<void> CopyLayer(World& world, ObjectHandle actor, ObjectHandle source,
                           const Guid& guid) noexcept {
        auto type = world.Objects().AcquireType(world.Access(), source);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        auto made = TerrainAddOwnerLayer(world, actor, type.Value().Id());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto copied = TerrainCopyObjectFields(world, source, made.Value()); !copied) {
            return copied;
        }

        return world.With<TerrainEditLayer>(
            made.Value(), [&](TerrainEditLayer& layer) noexcept { layer.guid = guid; });
    }

    ObjectHandle oldOwner_{};
    const TerrainLayerOpsStack* stack_ = nullptr;
    ResizedTerrain* resized_ = nullptr;
    StringView step_{"spawn the terrain owner"};
};

StringView ResizeReason(TerrainResizeRefusal refusal) noexcept {
    switch (refusal) {
    case TerrainResizeRefusal::None:
        break;
    case TerrainResizeRefusal::Empty:
        return "it has no components";
    case TerrainResizeRefusal::InvalidGrid:
        return "the region grid size must be 0 to 256 components";
    case TerrainResizeRefusal::InvalidSize:
        return "the section size must be 7, 15, 31, 63, 127 or 255 quads with 1 or 2 sections";
    case TerrainResizeRefusal::SameSize:
        return "it already has this component size";
    case TerrainResizeRefusal::TooLarge:
        return "it would have too many components per side";
    case TerrainResizeRefusal::NothingLeft:
        return "no component would be left";
    case TerrainResizeRefusal::BrushesUpdating:
        return "its script brushes have not finished updating; wait for them, or hide or detach "
               "the ones that fail";
    }

    return "";
}

// 원인 Error를 남기고 그 오류를 돌려준다.
ErrorCode ResizeFailed(const Guid& terrainGuid, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain {Terrain} could not be resized: failed to {What}: {Error}",
               terrainGuid, what, ErrorCodeName(error));
    return error;
}

// 지형의 모든 칸이다(행 우선).
Result<TerrainVertexSource> ResizeSource(const TerrainInfo& info) noexcept {
    using SourceResult = Result<TerrainVertexSource>;
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return SourceResult::Failure(listed.Error());
    }

    Array<IntVec2> keys(TerrainAllocator());
    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info.ComponentKey(component);
        if (!key) {
            return SourceResult::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = keys.TryPushBack(*key); !added) {
            return SourceResult::Failure(added.Error());
        }
    }

    return TerrainVertexSource::Create(info.ComponentSizeQuads(), keys.View());
}

// 옛 지형을 읽어 새 지형의 편집 소스를 만든다. 실패는 원인을 적은 Error와 그 오류다.
Result<void> ResizeCollect(const TerrainWorldEdit& edit, const TerrainVertexSource& source,
                           const TerrainLayerOpsStack& stack, ResizedTerrain& out) noexcept {
    const auto fail = [&](StringView what, ErrorCode error) noexcept {
        return Result<void>::Failure(ResizeFailed(stack.terrainGuid, what, error));
    };
    Array<IntVec2> cells(TerrainAllocator());
    if (auto listed = out.map.Cells(source, cells); !listed) {
        return fail("list the new components", listed.Error());
    }

    if (auto reserved = out.components.TryReserve(cells.Size()); !reserved) {
        return fail("reserve the component data", reserved.Error());
    }

    TerrainResizeSampler sampler;
    for (const IntVec2& cell : cells) {
        auto made = TerrainComponentEditData::TryCreate(out.map.next.ComponentSizeQuads());
        if (!made) {
            return fail("make the component data", made.Error());
        }

        if (auto built = sampler.Build(out.map, source, cell, edit.ComponentCount()); !built) {
            return fail("find the old vertices", built.Error());
        }

        for (usize layer = 0; layer < stack.guids.Size(); ++layer) {
            // 데이터를 저장하지 않는 layer는 새 크기로 다시 계산한다.
            if (!edit.LayerAt(layer).state.storesData) {
                continue;
            }

            if (auto copied = sampler.CopyLayer(edit, stack.guids[layer], out.layerGuids[layer],
                                                made.Value());
                !copied) {
                return fail("copy the edit layer data", copied.Error());
            }
        }

        (void)out.components.TryPushBack(
            TerrainNewComponent{.key = cell, .editData = Move(made.Value())});
    }

    return Result<void>::Success();
}

} // namespace

TerrainSizing CurrentTerrainSizing(const TerrainInfo& info) noexcept {
    TerrainSizing sizing;
    sizing.subsectionSizeQuads = info.SubsectionSizeQuads();
    sizing.numSubsections = info.NumSubsections();
    IntVec2 low;
    IntVec2 high;
    const bool hasComponents = info.ComponentBounds(low, high);
    sizing.componentCountX = hasComponents ? high.x - low.x + 1 : 0;
    sizing.componentCountY = hasComponents ? high.y - low.y + 1 : 0;
    return sizing;
}

Result<TerrainResizeRefusal> CheckTerrainResize(World& world, const Guid& terrainGuid,
                                                const TerrainResize& resize) noexcept {
    using CheckResult = Result<TerrainResizeRefusal>;
    const TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return CheckResult::Failure(ErrorCode::NotFound);
    }

    const TerrainSizing current = CurrentTerrainSizing(*info);
    if (current.componentCountX == 0) {
        return CheckResult::Success(TerrainResizeRefusal::Empty);
    }

    if (!TerrainSizing::IsValidSubsectionSizeQuads(resize.subsectionSizeQuads) ||
        !TerrainSizing::IsValidNumSubsections(resize.numSubsections)) {
        return CheckResult::Success(TerrainResizeRefusal::InvalidSize);
    }

    if (resize.gridSizeInComponents != TerrainResize::KeepGridSize &&
        !TerrainRegionGrid::IsValidSize(resize.gridSizeInComponents)) {
        return CheckResult::Success(TerrainResizeRefusal::InvalidGrid);
    }

    if (resize.subsectionSizeQuads == current.subsectionSizeQuads &&
        resize.numSubsections == current.numSubsections) {
        return CheckResult::Success(TerrainResizeRefusal::SameSize);
    }

    const TerrainSizing next = resize.Apply(current);
    const int32 limit = TerrainSizing::MaxComponentCount(next.ComponentSizeQuads());
    if (next.componentCountX > limit || next.componentCountY > limit) {
        return CheckResult::Success(TerrainResizeRefusal::TooLarge);
    }

    auto isPending = HasPendingTerrainBrushes(world, *info);
    if (!isPending) {
        return CheckResult::Failure(isPending.Error());
    }

    if (isPending.Value()) {
        return CheckResult::Success(TerrainResizeRefusal::BrushesUpdating);
    }

    // 넓히거나 다시 샘플하면 옛 component가 모두 새 칸에 든다.
    if (resize.mode != TerrainResizeMode::Clip) {
        return CheckResult::Success(TerrainResizeRefusal::None);
    }

    IntVec2 low;
    IntVec2 high;
    (void)info->ComponentBounds(low, high);
    auto source = ResizeSource(*info);
    if (!source) {
        return CheckResult::Failure(source.Error());
    }

    Array<IntVec2> cells(TerrainAllocator());
    const TerrainResizeMap map = TerrainResizeMap::Of(current, low, resize);
    if (auto listed = map.Cells(source.Value(), cells); !listed) {
        return CheckResult::Failure(listed.Error());
    }

    return CheckResult::Success(cells.IsEmpty() ? TerrainResizeRefusal::NothingLeft
                                                : TerrainResizeRefusal::None);
}

Result<ObjectHandle> ResizeTerrain(World& world, const Guid& terrainGuid,
                                   const TerrainResize& resize, TerrainChangeSink& sink) noexcept {
    using ResizeResult = Result<ObjectHandle>;
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem != nullptr) {
        (void)subsystem->PruneGone(terrainGuid);
    }

    auto refusal = CheckTerrainResize(world, terrainGuid, resize);
    if (!refusal) {
        return ResizeResult::Failure(
            ResizeFailed(terrainGuid, "check the new size", refusal.Error()));
    }

    if (refusal.Value() != TerrainResizeRefusal::None) {
        Log::Warning(LogTerrainTools, "Terrain {Terrain} cannot be resized: {Reason}", terrainGuid,
                     ResizeReason(refusal.Value()));
        return ResizeResult::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainInfo& info = *subsystem->FindInfo(terrainGuid);
    // 부르는 쪽이 지형의 값을 그대로 넘겼으면 지형을 지울 때 함께 사라진다.
    const Guid oldTerrain = terrainGuid;
    const ObjectHandle oldOwner = info.Owner();
    const Optional<Transform> frame = subsystem->TerrainToWorld(terrainGuid);
    if (oldOwner.IsNull() || !frame) {
        return ResizeResult::Failure(
            ResizeFailed(terrainGuid, "find its owner", ErrorCode::NotFound));
    }

    auto level = world.GetActorLevel(oldOwner);
    if (!level) {
        return ResizeResult::Failure(ResizeFailed(terrainGuid, "find its level", level.Error()));
    }

    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, oldOwner, stack); !read) {
        return ResizeResult::Failure(read.Error());
    }

    IntVec2 low;
    IntVec2 high;
    (void)info.ComponentBounds(low, high);
    ResizedTerrain resized;
    resized.map = TerrainResizeMap::Of(CurrentTerrainSizing(info), low, resize);
    auto guid = TryNewGuid();
    if (!guid) {
        return ResizeResult::Failure(
            ResizeFailed(terrainGuid, "make the terrain GUID", guid.Error()));
    }

    resized.terrainGuid = guid.Value();
    resized.gridSize = resize.gridSizeInComponents;
    if (resized.gridSize == TerrainResize::KeepGridSize) {
        auto grid = TerrainReadGridSize(world, info);
        if (!grid) {
            return ResizeResult::Failure(
                ResizeFailed(terrainGuid, "read its region grid", grid.Error()));
        }

        resized.gridSize = grid.Value();
    }

    for (usize index = 0; index < stack.guids.Size(); ++index) {
        auto layerGuid = TryNewGuid();
        auto added = layerGuid ? resized.layerGuids.TryPushBack(layerGuid.Value())
                               : Result<void>::Failure(layerGuid.Error());
        if (!added) {
            return ResizeResult::Failure(
                ResizeFailed(terrainGuid, "make the edit layer GUIDs", added.Error()));
        }
    }

    // 이 레벨들의 패치는 새 지형으로 옮길 수 없다.
    Array<AssetId> unloadedLevels(TerrainAllocator());
    {
        // component를 빌린 동안에는 World를 바꿀 수 없어, 읽기를 끝내고 놓는다.
        auto edit = TerrainWorldEdit::Open(world, terrainGuid, sink);
        if (!edit) {
            return ResizeResult::Failure(
                ResizeFailed(terrainGuid, "open its edit data", edit.Error()));
        }

        // 묶음의 component 순서도 행 우선이라 번호가 같다.
        auto source = ResizeSource(info);
        if (!source) {
            return ResizeResult::Failure(
                ResizeFailed(terrainGuid, "read its components", source.Error()));
        }

        if (auto collected = ResizeCollect(edit.Value(), source.Value(), stack, resized);
            !collected) {
            return ResizeResult::Failure(collected.Error());
        }

        if (auto listed = ListUnloadedPatchLevels(edit.Value(), unloadedLevels); !listed) {
            return ResizeResult::Failure(
                ResizeFailed(terrainGuid, "read its terrain patches", listed.Error()));
        }
    }

    const usize ownedCount = resized.gridSize == 0 ? resized.components.Size() : 0;
    const IntVec2 origin = resized.map.OldVertex(IntVec2());
    Vec3d scale = frame->scale;
    if (resized.map.resamples) {
        const double ratio = static_cast<double>(resized.map.oldQuads) /
                             static_cast<double>(resized.map.next.ComponentSizeQuads());
        scale.x *= ratio;
        scale.y *= ratio;
    }

    const Vec3d location = frame->TransformPoint(
        Vec3d(static_cast<double>(origin.x), static_cast<double>(origin.y), 0.0));
    const SpawnParams spawn =
        SpawnParams::At(Transform(frame->rotation, location, scale), level.Value());
    ResizePrepare prepare(oldOwner, stack, resized);
    auto spawned = sink.SpawnActor(world, ObjectTypeIdOf<Terrain>(), spawn, prepare);
    if (!spawned) {
        return ResizeResult::Failure(ResizeFailed(terrainGuid, prepare.Step(), spawned.Error()));
    }

    if (auto registered = TerrainCheckOwnerRegistered(world, *subsystem, resized.terrainGuid,
                                                      spawned.Value(), ownedCount, sink);
        !registered) {
        return ResizeResult::Failure(registered.Error());
    }

    const auto undo = [&](StringView what, ErrorCode cause) noexcept {
        const ErrorCode error = ResizeFailed(terrainGuid, what, cause);
        // 이미 옮긴 패치를 돌려놓는다. 새 지형이 있는 동안에만 참조가 풀린다.
        if (auto rebound = TerrainPatchBinding::Rebind(
                world, spawned.Value(), resized.layerGuids.View(), oldOwner, stack.guids.View());
            !rebound) {
            (void)ResizeFailed(terrainGuid, "move its patches back", rebound.Error());
        }

        if (auto rebound = TerrainScriptBrushBinding::Rebind(
                world, spawned.Value(), resized.layerGuids.View(), oldOwner, stack.guids.View());
            !rebound) {
            (void)ResizeFailed(terrainGuid, "move its script brushes back", rebound.Error());
        }

        const TerrainInfo* made = subsystem->FindInfo(resized.terrainGuid);
        auto undone =
            made != nullptr ? TerrainDestroyActors(world, *made, sink) : Result<void>::Success();
        if (!undone) {
            (void)ResizeFailed(terrainGuid, "delete the new terrain", undone.Error());
        }

        return ResizeResult::Failure(error);
    };
    if (resized.gridSize > 0) {
        TerrainComponentPlacer placer(world, *subsystem, resized.terrainGuid, sink);
        if (auto placed = placer.Place(resized.gridSize, resized.components.View()); !placed) {
            return undo(placer.Step(), placed.Error());
        }
    }

    // 옛 spline은 옛 지형이 있는 동안에만 읽을 수 있다.
    if (auto copied = CopyTerrainSplines(world, oldOwner, spawned.Value(), sink); !copied) {
        return undo("copy its splines", copied.Error());
    }

    // 패치와 스크립트 brush의 지형 참조도 옛 지형이 있는 동안에만 풀린다.
    if (auto rebound = TerrainPatchBinding::Rebind(world, oldOwner, stack.guids.View(),
                                                   spawned.Value(), resized.layerGuids.View());
        !rebound) {
        return undo("move its patches", rebound.Error());
    }

    if (auto rebound = TerrainScriptBrushBinding::Rebind(
            world, oldOwner, stack.guids.View(), spawned.Value(), resized.layerGuids.View());
        !rebound) {
        return undo("move its script brushes", rebound.Error());
    }

    if (auto destroyed = TerrainDestroyActors(world, info, sink); !destroyed) {
        return undo("delete the old terrain", destroyed.Error());
    }

    if (auto requested = subsystem->RequestFullMerge(
            resized.terrainGuid, TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
        !requested) {
        return ResizeResult::Failure(
            ResizeFailed(resized.terrainGuid, "request its merge", requested.Error()));
    }

    WarnUnloadedPatchLevels(resized.terrainGuid, "resized", unloadedLevels.View());
    subsystem->OnTerrainReplaced().Broadcast(TerrainReplacement{oldTerrain, resized.terrainGuid});
    return spawned;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
