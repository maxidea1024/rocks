#include <HlodBuild/PublishHlodData.h>

#include "HlodBuildLog.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/OpenedPackages.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <HlodBuild/HlodDataValues.h>
#include <HlodBuild/HlodPublishRecord.h>
#include <HlodBuild/HlodPublishTarget.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelHlodData.generated.h>
#include <LevelAssets/LevelHlodData.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

Result<void> CopyAssets(const Array<SoftObjectRef<Object>>& source,
                        Array<SoftObjectRef<Object>>& out) noexcept {
    for (const SoftObjectRef<Object>& asset : source) {
        SoftObjectRef<Object> copy(out.GetAllocator());
        if (auto assigned = copy.TryAssign(asset); !assigned) {
            return assigned;
        }

        if (auto added = out.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CopyCell(const HlodCellRecord& source, Array<HlodCellRecord>& out) noexcept {
    HlodCellRecord copy(out.GetAllocator());
    copy.cell = source.cell;
    copy.stage = source.stage;
    copy.rows = source.rows;
    auto named = copy.name.TryAssign(source.name.View());
    return named ? out.TryPushBack(Move(copy)) : Move(named);
}

Result<void> CopyActor(const HlodActorRecord& source, Array<HlodActorRecord>& out) noexcept {
    HlodActorRecord copy(out.GetAllocator());
    copy.entity = source.entity;
    copy.sourceCell = source.sourceCell;
    copy.stage = source.stage;
    copy.grid = source.grid;
    copy.boundsMin = source.boundsMin;
    copy.boundsMax = source.boundsMax;
    copy.key = source.key;
    copy.content = source.content;
    auto copied = copy.layer.TryAssign(source.layer);
    copied = copied ? CopyAssets(source.worldLayers, copy.worldLayers) : Move(copied);
    copied = copied ? CopyAssets(source.assets, copy.assets) : Move(copied);
    return copied ? out.TryPushBack(Move(copy)) : Move(copied);
}

// 저장된 자료와 굽기의 값 사이에서 표를 옮겨 적는다. out의 배열은 out의 allocator로 채운다.
template <class Source, class Out>
Result<void> CopyRows(const Source& source, Out& out) noexcept {
    out.grids.Clear();
    out.cells.Clear();
    out.actors.Clear();
    for (const HlodGridRecord& grid : source.grids) {
        if (auto added = out.grids.TryPushBack(grid); !added) {
            return added;
        }
    }

    for (const HlodCellRecord& cell : source.cells) {
        if (auto added = CopyCell(cell, out.cells); !added) {
            return added;
        }
    }

    for (const HlodActorRecord& actor : source.actors) {
        if (auto added = CopyActor(actor, out.actors); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> FillData(const HlodDataValues& values, LevelHlodData& out) noexcept {
    out.publishId = values.publishId;
    out.formatVersion = LevelHlodDataFormatVersion;
    if (auto assigned = out.hlodLevel.TryAssign(values.hlodLevel, StringView()); !assigned) {
        return assigned;
    }

    if (auto copied = CopyRows(values, out); !copied) {
        return copied;
    }

    return out.Validate();
}

Result<void> WriteValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle asset, void* user) noexcept {
    auto borrowed = registry.ResolveForWrite<LevelHlodData>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? FillData(**static_cast<const HlodDataValues**>(user), *value.Value())
                 : Result<void>::Failure(value.Error());
}

Result<void> ReadData(const LevelHlodData& data, HlodDataValues& out) noexcept {
    out.publishId = data.publishId;
    // 검사는 지금 형식의 규칙이라 먼저 가른다. 형식이 다르면 이어 쓸 수 있는 것이 없다. publishId는
    // 하던 일을 가리는 데 쓰므로 남긴다.
    if (data.formatVersion != LevelHlodDataFormatVersion) {
        return Result<void>::Success();
    }

    if (auto valid = data.Validate(); !valid) {
        return valid;
    }

    out.hlodLevel = data.hlodLevel.asset;
    return CopyRows(data, out);
}

// user의 id와 레벨이 가리키는 자료의 id를 맞바꾼다. 다시 부르면 되돌아간다.
Result<void> SwapLink(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle asset, void* user) noexcept {
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    AssetId& data = *static_cast<AssetId*>(user);
    const AssetId old = value.Value()->hlodData.asset;
    auto assigned = value.Value()->hlodData.TryAssign(data, StringView());
    if (assigned) {
        data = old;
    }

    return assigned;
}

Result<void> AddOutput(const AssetIndex& index, AssetId asset,
                       Array<HlodPublishedAsset>& out) noexcept {
    auto entry = index.FindById(asset);
    return entry ? out.TryPushBack({asset, entry.Value()->type})
                 : Result<void>::Failure(entry.Error());
}

Result<void> ListOutputs(const AssetIndex& index, const HlodDataValues& values,
                         Array<HlodPublishedAsset>& out) noexcept {
    if (!values.hlodLevel.IsNull()) {
        if (auto added = AddOutput(index, values.hlodLevel, out); !added) {
            return added;
        }
    }

    for (const HlodActorRecord& actor : values.actors) {
        for (const SoftObjectRef<Object>& asset : actor.assets) {
            if (auto added = AddOutput(index, asset.asset, out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> OpenData(Allocator& allocator, EditorPackageSet& packages,
                      const HlodPublishTarget& target) noexcept {
    if (!target.isNewData) {
        auto opened = packages.Open(target.data);
        return opened ? Result<void>::Success() : Result<void>::Failure(opened.Error());
    }

    auto path = ParseLogicalPath(allocator, target.dataPath.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto made = packages.Create(path.Value(), GeneratedType<LevelHlodData>::Id(), target.data);
    return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
}

Result<void> SaveData(Allocator& allocator, EditorPackageSet& packages,
                      const AssetDatabaseLock& lock, const HlodPublishTarget& target,
                      const HlodDataValues& values) noexcept {
    // 열려 있던 자료를 고치다 실패하면 메모리의 값이 파일과 달라진다.
    if (packages.Find(target.data) != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const AssetIndex* index = packages.Index();
    if (index == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<HlodPublishedAsset> outputs(allocator);
    if (auto listed = ListOutputs(*index, values, outputs); !listed) {
        return listed;
    }

    auto record = WriteHlodDataRecord(allocator, target.data, outputs.View());
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    OpenedPackages temporary(allocator, packages);
    if (auto begun = temporary.Begin(); !begun) {
        return begun;
    }

    if (auto opened = OpenData(allocator, packages, target); !opened) {
        return opened;
    }

    const EditorPackageInfo& info = *packages.Find(target.data);
    if (info.readOnly || info.writeProtected) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const HlodDataValues* source = &values;
    if (auto written = packages.WriteSaveFields(target.data, &WriteValues, &source); !written) {
        return written;
    }

    if (auto set = packages.SetImportRecord(target.data, record.Value().View(), AssetId{}); !set) {
        return set;
    }

    return packages.Save(target.data, lock, EditorSaveOptions{});
}

Result<void> SaveLink(Allocator& allocator, EditorPackageSet& packages,
                      const AssetDatabaseLock& lock, const HlodPublishTarget& target) noexcept {
    // 사용자의 저장하지 않은 편집을 함께 저장하면 안 된다.
    const EditorPackageInfo* before = packages.Find(target.level);
    const bool wasOpen = before != nullptr;
    if (wasOpen && before->dirty) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    OpenedPackages temporary(allocator, packages);
    if (auto begun = temporary.Begin(); !begun) {
        return begun;
    }

    if (auto opened = packages.Open(target.level); !opened) {
        return Result<void>::Failure(opened.Error());
    }

    const EditorPackageInfo& info = *packages.Find(target.level);
    if (info.readOnly || info.writeProtected) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    AssetId data = target.data;
    if (auto written = packages.WriteSaveFields(target.level, &SwapLink, &data); !written) {
        return written;
    }

    auto saved = packages.Save(target.level, lock, EditorSaveOptions{});
    if (!saved && wasOpen) {
        // 열려 있던 레벨은 닫히지 않으므로 고친 칸을 되돌린다.
        auto restored = packages.WriteSaveFields(target.level, &SwapLink, &data);
        restored = restored ? packages.SetDirty(target.level, false) : Move(restored);
        if (!restored) {
            Log::Warning(LogHlodBuild,
                         "Open level {Path} could not be restored after its link to the HLOD data "
                         "failed to save: {Error}; the file is unchanged",
                         target.levelPath.View(), ErrorCodeName(restored.Error()));
        }
    }

    return saved;
}

} // namespace

Result<void> LinkHlodData(Allocator& allocator, EditorPackageSet& packages,
                          const AssetDatabaseLock& lock, HlodPublishTarget& target) noexcept {
    if (target.isNewData) {
        if (auto saved = SaveData(allocator, packages, lock, target, HlodDataValues(allocator));
            !saved) {
            Log::Error(LogHlodBuild, "The empty HLOD data {Path} could not be saved: {Error}",
                       target.dataPath.View(), ErrorCodeName(saved.Error()));
            return saved;
        }

        target.isNewData = false;
    }

    if (target.isLinked) {
        return Result<void>::Success();
    }

    if (auto saved = SaveLink(allocator, packages, lock, target); !saved) {
        Log::Error(LogHlodBuild, "Level {Path} could not be linked to its HLOD data: {Error}",
                   target.levelPath.View(), ErrorCodeName(saved.Error()));
        return saved;
    }

    target.isLinked = true;
    return Result<void>::Success();
}

Result<void> CommitHlodData(Allocator& allocator, EditorPackageSet& packages,
                            const AssetDatabaseLock& lock, const HlodPublishTarget& target,
                            const HlodDataValues& values) noexcept {
    auto saved = SaveData(allocator, packages, lock, target, values);
    if (!saved) {
        Log::Error(LogHlodBuild, "The HLOD data {Path} could not be saved: {Error}",
                   target.dataPath.View(), ErrorCodeName(saved.Error()));
    }

    return saved;
}

Result<void> ReadHlodData(Allocator& allocator, EditorPackageSet& packages,
                          const HlodPublishTarget& target, HlodDataValues& out) noexcept {
    if (target.isNewData) {
        return Result<void>::Success();
    }

    OpenedPackages temporary(allocator, packages);
    if (auto begun = temporary.Begin(); !begun) {
        return begun;
    }

    auto package = packages.Open(target.data);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto object = registry.FindChild(access, package.Value(), "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto borrowed = registry.Resolve<LevelHlodData>(access, object.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? ReadData(*value.Value(), out) : Result<void>::Failure(value.Error());
}

} // namespace rocks
