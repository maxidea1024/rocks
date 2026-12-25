// World 편집 묶음(Docs/Design/Terrain 2.7절 TN2d1 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainEditDataInternal.h"
#include "../TerrainToolsLog.h"
#include "TerrainWorldNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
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

int32 TerrainWorldEditKeyOf(int64 vertex, int32 quads) noexcept {
    return static_cast<int32>(TerrainEditFloorDiv(vertex, quads));
}

// 걸친 칸과, 그 안의 빈 칸을 둘러싼 칸의 component를 행 우선으로 담는다.
Result<void> TerrainWorldEditCollect(const TerrainInfo& info, const TerrainVertexRect& vertices,
                                     Array<ObjectHandle>& out) noexcept {
    IntVec2 minimum;
    IntVec2 maximum;
    if (!info.ComponentBounds(minimum, maximum)) {
        return Result<void>::Success();
    }

    // 지형에서 두 칸 넘게 떨어진 빈 칸은 이웃이 없다.
    IntVec2 first = TerrainWorldEdit::FirstKey(vertices, info.ComponentSizeQuads());
    IntVec2 last = TerrainWorldEdit::LastKey(vertices, info.ComponentSizeQuads());
    first.x = math::Max(first.x, minimum.x - 1);
    first.y = math::Max(first.y, minimum.y - 1);
    last.x = math::Min(last.x, maximum.x + 1);
    last.y = math::Min(last.y, maximum.y + 1);
    const auto isMissing = [&](int32 x, int32 y) noexcept {
        return x >= first.x && x <= last.x && y >= first.y && y <= last.y &&
               info.FindComponent(IntVec2(x, y)).IsNull();
    };
    const auto touchesMissing = [&](int32 x, int32 y) noexcept {
        for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
            if (isMissing(x + offset.x, y + offset.y)) {
                return true;
            }
        }

        return false;
    };
    for (int32 y = first.y - 1; y <= last.y + 1; ++y) {
        for (int32 x = first.x - 1; x <= last.x + 1; ++x) {
            const ObjectHandle component = info.FindComponent(IntVec2(x, y));
            if (component.IsNull()) {
                continue;
            }

            const bool isInside = x >= first.x && x <= last.x && y >= first.y && y <= last.y;
            if (!isInside && !touchesMissing(x, y)) {
                continue;
            }

            if (auto added = out.TryPushBack(component); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

TerrainWorldEdit::TerrainWorldEdit(TerrainEditData&& data) noexcept : data_(Move(data)) {
}

IntVec2 TerrainWorldEdit::FirstKey(const TerrainVertexRect& vertices,
                                   int32 componentSizeQuads) noexcept {
    return IntVec2(
        TerrainWorldEditKeyOf(static_cast<int64>(vertices.min.x) - 1, componentSizeQuads),
        TerrainWorldEditKeyOf(static_cast<int64>(vertices.min.y) - 1, componentSizeQuads));
}

IntVec2 TerrainWorldEdit::LastKey(const TerrainVertexRect& vertices,
                                  int32 componentSizeQuads) noexcept {
    return IntVec2(TerrainWorldEditKeyOf(vertices.max.x, componentSizeQuads),
                   TerrainWorldEditKeyOf(vertices.max.y, componentSizeQuads));
}

bool TerrainWorldEdit::HasComponent(IntVec2 key) const noexcept {
    // keys_는 행 우선 순서다.
    usize low = 0;
    usize high = keys_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (TerrainComponentKeys::Less(keys_[middle], key)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < keys_.Size() && keys_[low] == key;
}

Result<TerrainWorldEdit> TerrainWorldEdit::Open(World& world, const Guid& terrainGuid,
                                                TerrainChangeSink& sink) noexcept {
    return OpenPart(world, terrainGuid, nullptr, sink);
}

Result<TerrainWorldEdit> TerrainWorldEdit::Open(World& world, const Guid& terrainGuid,
                                                const TerrainVertexRect& vertices,
                                                TerrainChangeSink& sink) noexcept {
    if (vertices.min.x > vertices.max.x || vertices.min.y > vertices.max.y) {
        return Result<TerrainWorldEdit>::Failure(ErrorCode::InvalidArgument);
    }

    return OpenPart(world, terrainGuid, &vertices, sink);
}

Result<const TerrainPatchSet*> TerrainWorldEdit::PatchesBelow(usize layerCount) const noexcept {
    bool isNeeded = false;
    for (usize index = 0; index < layerCount && index < layers_.Size(); ++index) {
        const TerrainEditLayerState& state = layers_[index].state;
        isNeeded = isNeeded || (!state.storesData && state.visible);
    }

    return isNeeded ? CollectPatches() : Result<const TerrainPatchSet*>::Success(nullptr);
}

Result<void> TerrainWorldEdit::LoadPatchImages(usize layerCount, Span<const IntVec2> components,
                                               TerrainMergeKind kind) const noexcept {
    auto patches = PatchesBelow(layerCount);
    if (!patches || patches.Value() == nullptr) {
        return patches ? Result<void>::Success() : Result<void>::Failure(patches.Error());
    }

    Array<Guid> layers(TerrainAllocator());
    for (usize index = 0; index < layerCount && index < layers_.Size(); ++index) {
        const TerrainEditLayerState& state = layers_[index].state;
        const float alpha =
            kind == TerrainMergeKind::Heightmap ? state.heightAlpha : layers_[index].weightAlpha;
        if (state.storesData || !state.visible || alpha == 0.0f) {
            continue;
        }

        if (auto added = layers.TryPushBack(state.layerGuid); !added) {
            return added;
        }
    }

    return patches_->LoadImages(layers.View(), components, kind);
}

Result<const TerrainPatchSet*> TerrainWorldEdit::AppliedPatches() const noexcept {
    bool isNeeded = false;
    for (const TerrainWorldEditLayer& layer : layers_) {
        isNeeded = isNeeded || !layer.state.storesData;
    }

    for (const TerrainComponentEditData* data : editData_) {
        isNeeded = isNeeded || !data->merged.patches.IsEmpty();
    }

    return isNeeded ? CollectPatches() : Result<const TerrainPatchSet*>::Success(nullptr);
}

Result<const TerrainPatchSet*> TerrainWorldEdit::CollectPatches() const noexcept {
    using PatchResult = Result<const TerrainPatchSet*>;
    if (!patches_) {
        auto* const subsystem = world_->GetSubsystem<TerrainWorldSubsystem>();
        const TerrainInfo* const info =
            subsystem != nullptr ? subsystem->FindInfo(terrainGuid_) : nullptr;
        if (info == nullptr) {
            return PatchResult::Failure(ErrorCode::NotFound);
        }

        auto collected = TerrainPatchSet::Collect(*world_, *info);
        if (!collected) {
            return PatchResult::Failure(collected.Error());
        }

        patches_.Emplace(Move(collected.Value()));
    }

    return PatchResult::Success(&*patches_);
}

Result<TerrainEditAccess> TerrainWorldEdit::ReadCombinedHeights(const Guid& layerGuid,
                                                                const TerrainVertexRect& rect,
                                                                Span<uint16> out) const noexcept {
    usize layerCount = 0;
    for (usize index = 0; index < layers_.Size(); ++index) {
        if (layers_[index].state.layerGuid == layerGuid) {
            layerCount = index + 1;
        }
    }

    auto patches = PatchesBelow(layerCount);
    if (!patches) {
        return Result<TerrainEditAccess>::Failure(patches.Error());
    }

    if (patches.Value() != nullptr) {
        const IntVec2 first = FirstKey(rect, componentSizeQuads_);
        const IntVec2 last = LastKey(rect, componentSizeQuads_);
        Array<IntVec2> touched(TerrainAllocator());
        for (const IntVec2& key : keys_) {
            if (key.x < first.x || key.y < first.y || key.x > last.x || key.y > last.y) {
                continue;
            }

            if (auto added = touched.TryPushBack(key); !added) {
                return Result<TerrainEditAccess>::Failure(added.Error());
            }
        }

        if (auto loaded = LoadPatchImages(layerCount, touched.View(), TerrainMergeKind::Heightmap);
            !loaded) {
            return Result<TerrainEditAccess>::Failure(loaded.Error());
        }
    }

    return data_.ReadCombinedHeights(layerGuid, rect, out, patches.Value());
}

Result<TerrainWorldEdit> TerrainWorldEdit::OpenPart(World& world, const Guid& terrainGuid,
                                                    const TerrainVertexRect* vertices,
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
    auto collected = vertices != nullptr ? TerrainWorldEditCollect(*info, *vertices, components)
                                         : info->ComponentsInRowMajorOrder(components);
    if (!collected) {
        return OpenResult::Failure(collected.Error());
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
            // 칸 테이블이 넣은 handle이라 역테이블에 늘 있다(색인 계약 위반).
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

        // 에디터에서는 만들기·열기가 늘 편집 소스를 넣는다(없으면 편집할 소스가 없다).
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
    edit.componentSizeQuads_ = componentSizeQuads;
    edit.world_ = &world;
    edit.terrainGuid_ = terrainGuid;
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
