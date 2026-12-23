// 대상 지형의 Target Layers 목록(Docs/Design/Terrain 8.10.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainToolTarget.h"
#include "TerrainLayerList.h"
#include "TerrainLayerOrdering.h"
#include "TerrainMaterialLayers.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainInfoLayer.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainLayerList::Refresh(bool showsUnused) noexcept {
    entries_.Clear();
    order_.Clear();
    hasUnlisted_ = false;
    const TerrainInfo* info = target_.Info();
    if (info == nullptr || info->Owner().IsNull()) {
        ordering_ = TerrainTargetLayerOrdering{};
        return Result<void>::Success();
    }

    // 에셋을 열면 색인이 바뀔 수 있으므로 info를 더 쓰지 않는다.
    const ObjectHandle owner = info->Owner();
    if (auto read = ReadTerrainTargetLayerOrdering(target_.GetWorld(), owner, ordering_); !read) {
        return read;
    }

    Array<TerrainLayerEntry> entries(TerrainAllocator());
    if (auto read = Read(entries); !read) {
        return read;
    }

    auto materialNames = materialLayers_.Names();
    if (!materialNames) {
        return Result<void>::Failure(materialNames.Error());
    }

    Array<AssetId> painted(TerrainAllocator());
    if (!showsUnused) {
        if (auto collected = CollectPainted(painted); !collected) {
            return collected;
        }
    }

    usize listed = 0;
    for (TerrainLayerEntry& entry : entries) {
        for (const Name name : materialNames.Value()) {
            entry.isInMaterial = entry.isInMaterial || name == entry.layer;
        }

        listed += entry.isInMaterial ? 1 : 0;
        const bool isUsed =
            showsUnused || (entry.hasLayerInfo && painted.Contains(entry.layerInfo));
        entry.isShown = isUsed && TerrainLayerOrdering::Matches(entry.name.View(), filter_.View());
    }

    Array<usize> sorted(TerrainAllocator());
    if (auto done = TerrainLayerOrdering::Sort(entries.View(), ordering_, sorted); !done) {
        return done;
    }

    Result<void> kept = entries_.TryReserve(entries.Size());
    if (kept) {
        kept = order_.TryReserve(entries.Size());
    }

    if (!kept) {
        return kept;
    }

    for (const usize index : sorted) {
        // 자리를 확보했다.
        (void)order_.TryPushBack(entries[index].layer);
        (void)entries_.TryPushBack(Move(entries[index]));
    }

    // 목록의 이름은 겹치지 않으므로 수로 안다.
    hasUnlisted_ = listed < materialNames.Value().Size();
    return Result<void>::Success();
}

Result<void> TerrainLayerList::Read(Array<TerrainLayerEntry>& out) noexcept {
    const TerrainInfo& info = *target_.Info();
    NamePool* names = target_.GetWorld().Objects().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto reserved = out.TryReserve(info.LayerCount()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < info.LayerCount(); ++index) {
        const TerrainInfoLayer& layer = info.LayerAt(index);
        if (layer.layerInfo == EngineTerrainHoleLayerId) {
            continue;
        }

        TerrainLayerEntry entry;
        entry.layer = layer.layerName;
        entry.layerInfo = layer.layerInfo;
        auto lease = names->Acquire(layer.layerName);
        Result<void> named = lease ? entry.name.TryAssign(lease.Value().View())
                                   : Result<void>::Failure(lease.Error());
        if (!named) {
            return named;
        }

        (void)out.TryPushBack(Move(entry)); // 자리를 확보했다
    }

    for (TerrainLayerEntry& entry : out) {
        if (auto read = ReadBlend(entry); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainLayerList::ReadInfo(World& world, TerrainEditorWorldService& service,
                                        TerrainLayerEntry& entry) noexcept {
    TerrainPaintLayerBlend blend;
    if (entry.layerInfo.IsNull() || !service.PaintLayers().Find(entry.layerInfo, blend)) {
        return Result<void>::Success();
    }

    entry.hasLayerInfo = true;
    entry.blendMethod = blend.blendMethod;
    if (blend.IsPremultipliedAlphaBlended() && !blend.blendGroup.IsNone()) {
        // 편집기는 World와 에셋 패키지가 이름 pool 하나를 쓴다.
        auto lease = world.Objects().Names()->Acquire(blend.blendGroup);
        Result<void> named = lease ? entry.blendGroup.TryAssign(lease.Value().View())
                                   : Result<void>::Failure(lease.Error());
        if (!named) {
            return named;
        }
    }

    if (auto color = service.LayerColors().Find(entry.layerInfo)) {
        entry.usageColor = color.Value();
    }

    return Result<void>::Success();
}

Result<void> TerrainLayerList::ReadBlend(TerrainLayerEntry& entry) noexcept {
    if (auto read = ReadInfo(target_.GetWorld(), service_, entry); !read || !entry.hasLayerInfo) {
        return read;
    }

    // edit layer가 없으면 빼기도 없다.
    (void)target_.GetWorld().With<TerrainEditLayer>(
        target_.EditLayerObject(), [&](TerrainEditLayer& layer) noexcept {
            for (const SoftObjectRef<TerrainLayerInfo>& subtracted : layer.subtractiveLayers) {
                entry.isSubtractive = entry.isSubtractive || subtracted.asset == entry.layerInfo;
            }
        });
    return Result<void>::Success();
}

Result<void> TerrainLayerList::CollectPainted(Array<AssetId>& out) const noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = target_.Info()->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    Result<void> added = Result<void>::Success();
    for (const ObjectHandle component : components) {
        (void)target_.GetWorld().With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept {
                for (const TerrainWeightmapAllocation& slot : value.weightmapLayerAllocations) {
                    if (added && !out.Contains(slot.layerInfo.asset)) {
                        added = out.TryPushBack(slot.layerInfo.asset);
                    }
                }
            });
    }

    return added;
}

const TerrainLayerEntry* TerrainLayerList::Find(Name layer) const noexcept {
    for (const TerrainLayerEntry& entry : entries_) {
        if (entry.layer == layer) {
            return &entry;
        }
    }

    return nullptr;
}

usize TerrainLayerList::ShownCount() const noexcept {
    usize count = 0;
    for (const TerrainLayerEntry& entry : entries_) {
        count += entry.isShown ? 1 : 0;
    }

    return count;
}

bool TerrainLayerList::HasMissingInfo() const noexcept {
    for (const TerrainLayerEntry& entry : entries_) {
        if (!entry.hasLayerInfo) {
            return true;
        }
    }

    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
