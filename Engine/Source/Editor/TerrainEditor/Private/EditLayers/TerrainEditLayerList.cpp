// edit layer 목록의 값(Docs/Design/Terrain 8.11.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainEditLayerList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/EditorDisplayText.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/World/TerrainInfo.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainEditLayerList::Refresh(TerrainToolTargetType type) noexcept {
    entries_.Clear();
    Result<void> read = target_.HasOwner() ? Read(type) : Result<void>::Success();
    if (!read) {
        entries_.Clear();
        Log::Error(LogTerrainEditor,
                   "The edit layers of terrain {Terrain} could not be read: {Error}",
                   target_.TerrainGuid(), ErrorCodeName(read.Error()));
    }

    return read;
}

const TerrainEditLayerEntry* TerrainEditLayerList::Find(const Guid& layer) const noexcept {
    for (const TerrainEditLayerEntry& entry : entries_) {
        if (entry.layer == layer) {
            return &entry;
        }
    }

    return nullptr;
}

const TerrainEditLayerEntry* TerrainEditLayerList::Below(const Guid& layer) const noexcept {
    for (usize index = 1; index < entries_.Size(); ++index) {
        if (entries_[index - 1].layer == layer) {
            return &entries_[index];
        }
    }

    return nullptr;
}

Result<void> TerrainEditLayerList::Read(TerrainToolTargetType type) noexcept {
    // layer를 읽는 동안 주인을 빌리지 않도록 먼저 옮긴다.
    Array<ObjectHandle> layers(TerrainAllocator());
    auto listed = target_.GetWorld().With<Terrain>(
        target_.Info()->Owner(), [&](Terrain& owner) noexcept -> Result<void> {
            for (usize index = 0; index < owner.editLayers.Size(); ++index) {
                if (auto added = layers.TryPushBack(owner.editLayers[index]); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
    if (!listed) {
        return Result<void>::Failure(listed.Error());
    }

    for (usize index = layers.Size(); index > 0; --index) {
        if (auto read = ReadEntry(layers[index - 1], type); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainEditLayerList::ReadEntry(ObjectHandle layer,
                                             TerrainToolTargetType type) noexcept {
    World& world = target_.GetWorld();
    TerrainEditLayerEntry entry;
    entry.object = layer;
    auto read = world.With<TerrainEditLayer>(layer, [&](TerrainEditLayer& value) noexcept {
        entry.layer = value.guid;
        entry.name = value.name;
        entry.isVisible = value.visible;
        entry.isLocked = value.locked;
        entry.storesData = value.NeedsPersistentTextures();
        entry.acceptsBrushes = value.SupportsScriptBrushes();
        if (type != TerrainToolTargetType::Visibility) {
            entry.alpha = value.AlphaForTargetType(type);
        }
    });
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!entry.name.IsNone()) {
        NamePool* names = world.Objects().Names();
        auto name = names != nullptr ? names->Acquire(entry.name)
                                     : Result<NameLease>::Failure(ErrorCode::NotReady);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto copied = entry.nameText.TryAssign(name.Value().View()); !copied) {
            return copied;
        }
    }

    auto kind = world.Objects().AcquireType(world.Access(), layer);
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    entry.kind = kind.Value().Id();
    auto kindName = TypeDisplayName(kind.Value().Schema());
    if (!kindName) {
        return Result<void>::Failure(kindName.Error());
    }

    entry.kindName = Move(kindName.Value());
    return entries_.TryPushBack(Move(entry));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
