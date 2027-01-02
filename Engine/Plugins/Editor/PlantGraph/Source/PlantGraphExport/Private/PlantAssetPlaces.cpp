// 만들 에셋의 자리에 무엇이 있는지 본다(Docs/Design/Foliage 19.4절).
#include "PlantAssetPlaces.h"

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>

namespace rocks::plant {

Result<void> PlantAssetPlaces::Stop(PlantExportIssue issue,
                                    const PlantExportTarget& target) noexcept {
    problem_.issue = issue;
    return problem_.path.TryAssign(target.path.View());
}

Result<void> PlantAssetPlaces::Place(StringView path, PlantExportTarget& target) noexcept {
    if (auto assigned = target.path.TryAssign(path); !assigned) {
        return assigned;
    }

    auto parsed = packages_.Layout().ParsePath(path);
    if (parsed) {
        return target.path.TryAssign(parsed.Value().Text());
    }

    return parsed.Error() == ErrorCode::InvalidArgument
               ? Stop(PlantExportIssue::InvalidPath, target)
               : Result<void>::Failure(parsed.Error());
}

Result<void> PlantAssetPlaces::Look(const PlantExportTarget& target, const AssetIndexEntry*& entry,
                                    PlantExportIssue& issue) noexcept {
    entry = nullptr;
    issue = PlantExportIssue::None;
    auto path = packages_.Layout().ParsePath(target.path.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto owner = packages_.FindPathOwner(path.Value(), AssetId{});
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    if (!owner.Value().IsNull()) {
        issue = PlantExportIssue::UnsavedEdits;
        return Result<void>::Success();
    }

    auto found = service_.Index().FindByPath(path.Value());
    if (found) {
        entry = found.Value();
        return Result<void>::Success();
    }

    if (found.Error() == ErrorCode::AlreadyExists) {
        issue = PlantExportIssue::PathTaken;
        return Result<void>::Success();
    }

    if (found.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(found.Error());
    }

    const AssetMount mount = packages_.Layout().MountOf(path.Value());
    if (packages_.ProtectsMount(mount)) {
        issue = PlantExportIssue::NotWritable;
        return Result<void>::Success();
    }

    auto aliases = service_.Aliases(mount, &problem_.diagnostic);
    if (!aliases) {
        return Result<void>::Failure(aliases.Error());
    }

    if (aliases.Value()->Find(path.Value().Key()) != AssetAliasNone) {
        issue = PlantExportIssue::PathTaken;
    }

    return Result<void>::Success();
}

Result<void> PlantAssetPlaces::FindExisting(PlantExportTarget& target, TypeId type,
                                            const AssetIndexEntry*& entry) noexcept {
    PlantExportIssue issue = PlantExportIssue::None;
    if (auto looked = Look(target, entry, issue); !looked) {
        return looked;
    }

    if (issue != PlantExportIssue::None) {
        return Stop(issue, target);
    }

    if (entry == nullptr) {
        return Result<void>::Success();
    }

    if (entry->type != type) {
        return Stop(PlantExportIssue::WrongType, target);
    }

    target.existing = entry->id;
    return entry->importRecord.present || entry->importRecord.unreadable
               ? Stop(PlantExportIssue::Imported, target)
               : Result<void>::Success();
}

Result<void> PlantAssetPlaces::CheckWritable(AssetId asset, const PlantExportTarget& target,
                                             Span<const EditorApprovedDrop> approved) noexcept {
    auto step = Result<void>::Success();
    if (auto opened = packages_.Open(asset, nullptr, &problem_.diagnostic); !opened) {
        step = Result<void>::Failure(opened.Error());
    } else if (packages_.Find(asset)->HasUnsavedContent()) {
        return Stop(PlantExportIssue::UnsavedEdits, target);
    } else {
        step = packages_.CheckWritable(asset, &problem_.diagnostic, approved);
    }

    return step || step.Error() == ErrorCode::OutOfMemory
               ? Move(step)
               : Stop(PlantExportIssue::NotWritable, target);
}

} // namespace rocks::plant
