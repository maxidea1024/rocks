// World 편집 묶음(Docs/Design/Terrain 2.7절 TN2d1 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainWorldNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// edit layer 하나를 묶음 값으로 바꾼다(null 빼기 항목은 InvalidArgument).
Result<void> TerrainWorldEditReadLayer(const TerrainEditLayer& layer,
                                       TerrainWorldEditLayer& out) noexcept {
    if (auto state = MakeTerrainEditLayerState(layer, out.state); !state) {
        return state;
    }

    out.weightAlpha = layer.AlphaForTargetType(TerrainToolTargetType::Weightmap);
    if (auto reserved = out.subtractiveLayers.TryReserve(layer.subtractiveLayers.Size());
        !reserved) {
        return reserved;
    }

    for (const SoftObjectRef<TerrainLayerInfo>& subtractive : layer.subtractiveLayers) {
        if (subtractive.asset.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)out.subtractiveLayers.TryPushBack(subtractive.asset);
    }

    return Result<void>::Success();
}

// 주인 editLayers를 순서대로 읽는다. 실패는 Error 로그(지형 GUID·layer 번호)와 그 오류다.
Result<void> TerrainWorldEditReadLayers(World& world, const TerrainInfo& info,
                                        Array<TerrainWorldEditLayer>& out) noexcept {
    bool layerFailed = false;
    auto read = world.With<Terrain>(info.Owner(), [&](Terrain& owner) noexcept -> Result<void> {
        if (auto reserved = out.TryReserve(owner.editLayers.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < owner.editLayers.Size(); ++index) {
            const ObjectHandle handle = owner.editLayers[index];
            Result<void> read = Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!handle.IsNull()) {
                read = world.With<TerrainEditLayer>(
                    handle, [&](TerrainEditLayer& layer) noexcept -> Result<void> {
                        TerrainWorldEditLayer entry;
                        if (auto made = TerrainWorldEditReadLayer(layer, entry); !made) {
                            return made;
                        }

                        return out.TryPushBack(Move(entry));
                    });
            }

            if (!read) {
                Log::Error(LogTerrainTools,
                           "Terrain {Terrain} edit layer {Index} could not be read for editing: "
                           "{Error}",
                           info.TerrainGuid(), index, ErrorCodeName(read.Error()));
                layerFailed = true;
                return read;
            }
        }

        return Result<void>::Success();
    });
    if (!read && !layerFailed) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} owner actor could not be read for editing: {Error}",
                   info.TerrainGuid(), ErrorCodeName(read.Error()));
    }

    return read;
}

} // namespace

TerrainWorldEdit::TerrainWorldEdit(TerrainEditData&& data) noexcept : data_(Move(data)) {
}

Result<TerrainWorldEdit> TerrainWorldEdit::Open(World& world, const Guid& terrainGuid,
                                                TerrainChangeSink& sink) noexcept {
    using OpenResult = Result<TerrainWorldEdit>;
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return OpenResult::Failure(ErrorCode::NotFound);
    }

    (void)subsystem->PruneGone(terrainGuid);
    const TerrainInfo* info = subsystem->FindInfo(terrainGuid);
    if (info == nullptr) {
        return OpenResult::Failure(ErrorCode::NotFound);
    }

    // edit layer 목록은 주인에 있다(UE도 ALandscape 없이 edit layer를 고치지 않는다).
    if (info->Owner().IsNull()) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} cannot be edited: its owner Terrain actor is not loaded",
                     terrainGuid);
        return OpenResult::Failure(ErrorCode::NotFound);
    }

    Array<TerrainWorldEditLayer> layers(TerrainAllocator());
    if (auto read = TerrainWorldEditReadLayers(world, *info, layers); !read) {
        return OpenResult::Failure(read.Error());
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto ordered = info->ComponentsInRowMajorOrder(components); !ordered) {
        return OpenResult::Failure(ordered.Error());
    }

    const int32 componentSizeQuads = info->ComponentSizeQuads();
    Array<IntVec2> keys(TerrainAllocator());
    Array<Borrow<TerrainComponent>> borrows(TerrainAllocator());
    Array<TerrainComponentEditData*> editData(TerrainAllocator());
    Array<TerrainEditComponent> inputs(TerrainAllocator());
    Array<TerrainEditLayerState> states(TerrainAllocator());
    if (auto reserved = keys.TryReserve(components.Size()); !reserved) {
        return OpenResult::Failure(reserved.Error());
    }

    if (auto reserved = borrows.TryReserve(components.Size()); !reserved) {
        return OpenResult::Failure(reserved.Error());
    }

    if (auto reserved = editData.TryReserve(components.Size()); !reserved) {
        return OpenResult::Failure(reserved.Error());
    }

    if (auto reserved = inputs.TryReserve(components.Size()); !reserved) {
        return OpenResult::Failure(reserved.Error());
    }

    if (auto reserved = states.TryReserve(layers.Size()); !reserved) {
        return OpenResult::Failure(reserved.Error());
    }

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (!key.HasValue()) {
            // 칸 표가 넣은 handle이라 역표에 늘 있다(색인 계약 위반).
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} component (slot {Slot}) has no grid key in the terrain "
                       "index",
                       terrainGuid, component.slot);
            return OpenResult::Failure(ErrorCode::InvalidArgument);
        }

        auto borrowed = world.Resolve<TerrainComponent>(component);
        TerrainComponent* resolved = nullptr;
        ErrorCode failure = ErrorCode::None;
        if (!borrowed) {
            failure = borrowed.Error();
        } else if (auto pointer = borrowed.Value().Get(); !pointer) {
            failure = pointer.Error();
        } else {
            resolved = pointer.Value();
        }

        if (resolved == nullptr) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} component '{Component}' at grid key ({X}, {Y}) could "
                       "not be borrowed for editing: {Error}",
                       terrainGuid, TerrainWorldObjectName(world, component).View(), key->x, key->y,
                       ErrorCodeName(failure));
            return OpenResult::Failure(failure);
        }

        // 에디터에서는 만들기·열기가 늘 편집 원천을 넣는다(없으면 편집할 원천이 없다).
        TerrainComponentEditData* data = resolved->EditData();
        if (data == nullptr) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} component '{Component}' at grid key ({X}, {Y}) has no "
                       "edit data",
                       terrainGuid, TerrainWorldObjectName(world, component).View(), key->x,
                       key->y);
            return OpenResult::Failure(ErrorCode::InvalidArgument);
        }

        const IntVec2 sectionBase{key->x * componentSizeQuads, key->y * componentSizeQuads};
        (void)keys.TryPushBack(*key);
        (void)borrows.TryPushBack(Move(borrowed.Value()));
        (void)editData.TryPushBack(data);
        (void)inputs.TryPushBack(TerrainEditComponent{sectionBase, data, component});
    }

    for (const TerrainWorldEditLayer& layer : layers) {
        (void)states.TryPushBack(layer.state);
    }

    auto created = TerrainEditData::Create(componentSizeQuads, inputs.View(), states.View(), sink);
    if (!created) {
        return OpenResult::Failure(created.Error());
    }

    TerrainWorldEdit edit(Move(created.Value()));
    edit.components_ = Move(components);
    edit.keys_ = Move(keys);
    edit.borrows_ = Move(borrows);
    edit.editData_ = Move(editData);
    edit.layers_ = Move(layers);
    edit.frame_ = subsystem->TerrainToWorld(terrainGuid);
    return OpenResult::Success(Move(edit));
}

Result<Transform> TerrainWorldEdit::Frame() const noexcept {
    if (!frame_.HasValue()) {
        return Result<Transform>::Failure(ErrorCode::NotFound);
    }

    return Result<Transform>::Success(*frame_);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
