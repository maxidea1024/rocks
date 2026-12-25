// 지형 패치의 변화에 맞춘 병합 예약(Docs/Design/Terrain 15.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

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
           revision == other.revision && owner == other.owner && hasFrame == other.hasFrame &&
           frame.translation == other.frame.translation && frame.rotation == other.frame.rotation &&
           frame.scale == other.frame.scale;
}

void TerrainEditorPatchWatch::Clear() noexcept {
    members_.Clear();
    levels_.Clear();
    unknownPatches_.Clear();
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

Result<void> TerrainEditorPatchWatch::ReportUnknown(const Guid& terrainGuid,
                                                    const TerrainPatchSet& patches,
                                                    Array<Guid>& unknown) const noexcept {
    for (usize index = 0; index < patches.PatchCount(); ++index) {
        const TerrainPatch& patch = patches.PatchAt(index);
        const ErrorCode failure =
            patch.heightFailure != ErrorCode::None ? patch.heightFailure : patch.weightFailure;
        if (failure == ErrorCode::None) {
            continue;
        }

        if (auto added = unknown.TryPushBack(patch.key); !added) {
            return added;
        }

        // 다른 패치를 끄는 동안 프레임마다 되풀이하지 않는다.
        if (unknownPatches_.Contains(patch.key)) {
            continue;
        }

        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} keeps the last result of terrain patch {Patch}: one of its "
                     "textures could not be opened: {Error}",
                     terrainGuid, patch.key, ErrorCodeName(failure));
    }

    return Result<void>::Success();
}

Result<void> TerrainEditorPatchWatch::CheckTerrain(TerrainWorldSubsystem& subsystem,
                                                   const Guid& terrainGuid, Array<Guid>& unknown,
                                                   bool& requested) noexcept {
    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    auto patches = TerrainPatchSet::Collect(world_, *info);
    if (!patches) {
        return Result<void>::Failure(patches.Error());
    }

    if (auto reported = ReportUnknown(terrainGuid, patches.Value(), unknown); !reported) {
        return reported;
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (!key.HasValue()) {
            continue;
        }

        const ObjectHandle proxy = info->ComponentProxy(*key);
        auto level = world_.GetActorLevel(proxy);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        TerrainMergeKind kinds = TerrainMergeKind::None;
        auto compared =
            world_.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                if (const TerrainComponentEditData* const data = value.EditData()) {
                    kinds = patches.Value().CompareRows(*key, level.Value(),
                                                        data->merged.patches.View());
                }
            });
        if (!compared) {
            return Result<void>::Failure(compared.Error());
        }

        if (kinds == TerrainMergeKind::None) {
            continue;
        }

        if (auto asked = subsystem.RequestMerge(terrainGuid, component, kinds); !asked) {
            return asked;
        }

        requested = true;
        if (auto noted = subsystem.NoteProxyModified(terrainGuid, proxy); !noted) {
            return noted;
        }
    }

    return Result<void>::Success();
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
    Array<Guid> unknown(TerrainAllocator());
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        if (info.Owner().IsNull()) {
            continue;
        }

        if (auto checked = CheckTerrain(*subsystem, info.TerrainGuid(), unknown, requested);
            !checked) {
            hasFailed_ = true;
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} could not be compared with its terrain patches; it "
                         "may stay old until a patch or the terrain changes or the level is "
                         "saved: {Error}",
                         info.TerrainGuid(), ErrorCodeName(checked.Error()));
        }
    }

    // 다시 읽힌 텍스처가 또 없어지면 다시 알린다.
    hasFailed_ = hasFailed_ || !unknown.IsEmpty();
    unknownPatches_ = Move(unknown);
    return requested;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
