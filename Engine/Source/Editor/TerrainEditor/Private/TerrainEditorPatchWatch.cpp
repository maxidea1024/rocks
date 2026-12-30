// 지형 패치의 변화에 맞춘 병합 예약(Docs/Design/Terrain 15.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/IntVector.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorPatchWatch.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <World/World.h>

namespace rocks {

bool TerrainEditorPatchWatch::Member::operator==(const Member& other) const noexcept {
    return terrainGuid == other.terrainGuid && serial == other.serial &&
           revision == other.revision && layersRevision == other.layersRevision &&
           owner == other.owner && hasFrame == other.hasFrame &&
           frame.translation == other.frame.translation && frame.rotation == other.frame.rotation &&
           frame.scale == other.frame.scale;
}

void TerrainEditorPatchWatch::Clear() noexcept {
    members_.Clear();
    levels_.Clear();
    unknownPatches_.Clear();
    waitingPatches_.Clear();
    patchSerial_ = 0;
    imageSerial_ = 0;
    hasChecked_ = false;
    hasFailed_ = false;
}

template <class Visit>
void TerrainEditorPatchWatch::ForEachLoadedLevel(Visit&& visit) const noexcept {
    world_.ForEachLevel([&](ObjectHandle object) noexcept {
        auto pending = world_.IsLevelPendingDestroy(object);
        if (pending && pending.Value()) {
            return;
        }

        Level level;
        level.object = object;
        if (auto asset = world_.GetLevelAsset(object)) {
            level.asset = asset.Value();
        }

        visit(level);
    });
}

TerrainEditorPatchWatch::Member
TerrainEditorPatchWatch::ReadMember(TerrainWorldSubsystem& subsystem,
                                    const TerrainInfo& info) noexcept {
    Member member;
    member.terrainGuid = info.TerrainGuid();
    member.serial = info.Serial();
    member.revision = info.ComponentsRevision();
    member.layersRevision = info.LayersRevision();
    member.owner = info.Owner();
    if (const Optional<Transform> frame = subsystem.TerrainToWorld(info.TerrainGuid());
        frame.HasValue()) {
        member.hasFrame = true;
        member.frame = *frame;
    }

    return member;
}

uint64 TerrainEditorPatchWatch::ImageSerial(const TerrainWorldSubsystem& subsystem) noexcept {
    const TerrainPatchImageSource* const images = subsystem.PatchImages();
    return images != nullptr ? images->Serial() : 0;
}

bool TerrainEditorPatchWatch::IsSettled(TerrainWorldSubsystem& subsystem) const noexcept {
    if (!hasChecked_ || patchSerial_ != subsystem.PatchSerial() ||
        imageSerial_ != ImageSerial(subsystem) || members_.Size() != subsystem.InfoCount()) {
        return false;
    }

    for (usize index = 0; index < members_.Size(); ++index) {
        if (!(members_[index] == ReadMember(subsystem, subsystem.InfoAt(index)))) {
            return false;
        }
    }

    usize count = 0;
    bool isSame = true;
    ForEachLoadedLevel([&](const Level& level) noexcept {
        isSame = isSame && count < levels_.Size() && levels_[count] == level;
        ++count;
    });
    return isSame && count == levels_.Size();
}

Result<void> TerrainEditorPatchWatch::Remember(TerrainWorldSubsystem& subsystem) noexcept {
    members_.Clear();
    levels_.Clear();
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        if (auto added = members_.TryPushBack(ReadMember(subsystem, subsystem.InfoAt(index)));
            !added) {
            return added;
        }
    }

    ErrorCode failure = ErrorCode::None;
    ForEachLoadedLevel([&](const Level& level) noexcept {
        if (auto added = levels_.TryPushBack(level); !added) {
            failure = added.Error();
        }
    });
    patchSerial_ = subsystem.PatchSerial();
    imageSerial_ = ImageSerial(subsystem);
    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

Result<void> TerrainEditorPatchWatch::NoteUnknown(const Guid& terrainGuid,
                                                  const TerrainPatchSet& patches, bool reports,
                                                  Unanswered& unanswered) const noexcept {
    for (usize index = 0; index < patches.PatchCount(); ++index) {
        const TerrainPatch& patch = patches.PatchAt(index);
        const ErrorCode failure =
            patch.heightFailure != ErrorCode::None ? patch.heightFailure : patch.weightFailure;
        if (failure == ErrorCode::None) {
            continue;
        }

        if (!unanswered.waiting.Contains(patch.component)) {
            if (auto added = unanswered.waiting.TryPushBack(patch.component); !added) {
                return added;
            }
        }

        // 읽는 중인 render target은 오면 다시 견준다. 여기서 적으면 그린 적이 없다고 알릴 때를
        // 놓친다.
        if (failure == ErrorCode::NotReady || unanswered.unknown.Contains(patch.component)) {
            continue;
        }

        if (auto added = unanswered.unknown.TryPushBack(patch.component); !added) {
            return added;
        }

        // 다른 패치를 끄는 동안 프레임마다 되풀이하지 않는다.
        if (!reports || unknownPatches_.Contains(patch.component)) {
            continue;
        }

        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} keeps the last result of terrain patch {Patch}: one of its "
                     "textures or its internal data could not be opened, or nothing has been drawn "
                     "to its render target yet: {Error}",
                     terrainGuid, patch.key, ErrorCodeName(failure));
    }

    return Result<void>::Success();
}

Result<void> TerrainEditorPatchWatch::CollectChanged(const TerrainInfo& info,
                                                     const TerrainPatchSet& patches,
                                                     Array<Changed>& out) const noexcept {
    out.Clear();
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info.ComponentKey(component);
        if (!key.HasValue()) {
            continue;
        }

        Changed changed;
        changed.component = component;
        changed.key = *key;
        changed.proxy = info.ComponentProxy(*key);
        auto level = world_.GetActorLevel(changed.proxy);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        auto compared =
            world_.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                if (const TerrainComponentEditData* const data = value.EditData()) {
                    changed.kinds =
                        patches.CompareRows(*key, level.Value(), data->merged.patches.View());
                }
            });
        if (!compared) {
            return Result<void>::Failure(compared.Error());
        }

        if (changed.kinds == TerrainMergeKind::None) {
            continue;
        }

        if (auto added = out.TryPushBack(changed); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainEditorPatchWatch::LoadChanged(TerrainPatchSet& patches,
                                                  Span<const Changed> changed) noexcept {
    Array<Guid> layers(TerrainAllocator());
    Array<IntVec2> keys(TerrainAllocator());
    for (const TerrainMergeKind kind : {TerrainMergeKind::Heightmap, TerrainMergeKind::Weightmap}) {
        if (auto listed = patches.MergedLayers(kind, layers); !listed) {
            return listed;
        }

        keys.Clear();
        for (const Changed& entry : changed) {
            if (!HasTerrainMergeKind(entry.kinds, kind)) {
                continue;
            }

            if (auto added = keys.TryPushBack(entry.key); !added) {
                return added;
            }
        }

        if (auto loaded = patches.LoadImages(layers.View(), keys.View(), kind); !loaded) {
            return loaded;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainEditorPatchWatch::CheckTerrain(TerrainWorldSubsystem& subsystem,
                                                   const Guid& terrainGuid, Unanswered& unanswered,
                                                   bool& requested) noexcept {
    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    auto collected = TerrainPatchSet::Collect(world_, *info);
    if (!collected) {
        return Result<void>::Failure(collected.Error());
    }

    TerrainPatchSet& patches = collected.Value();
    if (auto noted = NoteUnknown(terrainGuid, patches, true, unanswered); !noted) {
        return noted;
    }

    Array<Changed> changed(TerrainAllocator());
    if (auto compared = CollectChanged(*info, patches, changed); !compared) {
        return compared;
    }

    if (changed.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto loaded = LoadChanged(patches, changed.View()); !loaded) {
        return loaded;
    }

    // 풀지 못한 패치가 나오면 그 상태를 모르므로 다시 견준다. 까닭은 푸는 쪽이 알렸다.
    const usize known = unanswered.unknown.Size();
    if (auto noted = NoteUnknown(terrainGuid, patches, false, unanswered); !noted) {
        return noted;
    }

    if (unanswered.unknown.Size() != known) {
        if (auto compared = CollectChanged(*info, patches, changed); !compared) {
            return compared;
        }
    }

    for (const Changed& entry : changed) {
        if (auto asked = subsystem.RequestMerge(terrainGuid, entry.component, entry.kinds);
            !asked) {
            return asked;
        }

        requested = true;
        if (auto noted = subsystem.NoteProxyModified(terrainGuid, entry.proxy); !noted) {
            return noted;
        }
    }

    return Result<void>::Success();
}

bool TerrainEditorPatchWatch::HasAnswered(const Unanswered& now) const noexcept {
    for (const ObjectHandle patch : waitingPatches_) {
        if (!now.waiting.Contains(patch)) {
            return true;
        }
    }

    return false;
}

bool TerrainEditorPatchWatch::HasRequests(const TerrainWorldSubsystem& subsystem) noexcept {
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        if (subsystem.HasMergeRequests(subsystem.InfoAt(index).TerrainGuid())) {
            return true;
        }
    }

    return false;
}

bool TerrainEditorPatchWatch::Check(bool retryFailed) noexcept {
    auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Clear();
        return false;
    }

    if (IsSettled(*subsystem) && !(retryFailed && hasFailed_)) {
        return false;
    }

    hasFailed_ = false;
    hasChecked_ = Remember(*subsystem).IsOk();
    bool requested = false;
    Unanswered unanswered;
    TerrainPatchImageSource* const images = subsystem->PatchImages();
    if (images != nullptr) {
        images->BeginReview();
    }

    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        if (info.Owner().IsNull()) {
            continue;
        }

        if (auto checked = CheckTerrain(*subsystem, info.TerrainGuid(), unanswered, requested);
            !checked) {
            hasFailed_ = true;
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} could not be compared with its terrain patches; it "
                         "may stay old until a patch or the terrain changes or the level is "
                         "saved: {Error}",
                         info.TerrainGuid(), ErrorCodeName(checked.Error()));
        }
    }

    if (images != nullptr && !hasFailed_) {
        images->EndReview();
    }

    // 다시 읽힌 텍스처가 또 없어지면 다시 알린다.
    hasFailed_ = hasFailed_ || !unanswered.unknown.IsEmpty();
    // 읽지 못해 막혔던 병합은 다시 읽히면 할 수 있다. 내용이 저장된 것과 같으면 새 예약은 없다.
    requested = requested || (HasAnswered(unanswered) && HasRequests(*subsystem));
    unknownPatches_ = Move(unanswered.unknown);
    waitingPatches_ = Move(unanswered.waiting);
    return requested;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
