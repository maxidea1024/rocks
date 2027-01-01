// 내보낼 에셋의 자리를 정한다(Docs/Design/Foliage 19.2, 19.4절).
#include "PlantExportTargets.h"

#include <Animation/Skeleton.generated.h>
#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>

namespace rocks::plant {

namespace {

// Append가 붙여 보는 번호의 끝이다.
constexpr uint32 MaxNameNumber = 9999;

class TargetFinder {
public:
    TargetFinder(AssetService& service, const PlantTargetRequest& request,
                 PlantExportTargets& out) noexcept
        : service_(service), packages_(service.Packages()), request_(request), out_(out),
          allocator_(out.issuePath.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        if (auto named = Name(0); !named || HasIssue()) {
            return named;
        }

        const PlantExportPolicy policy = request_.settings.existingAsset;
        if (policy == PlantExportPolicy::Append) {
            return FindFreeName();
        }

        if (auto found = FindMesh(); !found || HasIssue()) {
            return found;
        }

        if (policy == PlantExportPolicy::Skip && !out_.mesh.existing.IsNull()) {
            out_.isSkipped = true;
            return Result<void>::Success();
        }

        if (HasSkeleton()) {
            if (auto found = FindCompanion(out_.skeleton, GeneratedType<Skeleton>::Id());
                !found || HasIssue()) {
                return found;
            }
        }

        if (request_.needsPhysics) {
            if (auto found = FindCompanion(out_.physics, GeneratedType<PhysicsAsset>::Id());
                !found || HasIssue()) {
                return found;
            }
        }

        return CheckWritable();
    }

    Result<void> NameOnly() noexcept {
        return Name(0);
    }

private:
    bool HasIssue() const noexcept {
        return out_.issue != PlantExportIssue::None;
    }

    bool HasSkeleton() const noexcept {
        return request_.settings.meshType == PlantExportMeshType::Skeletal;
    }

    Result<void> Stop(PlantExportIssue issue, const PlantExportTarget& target) noexcept {
        out_.issue = issue;
        return out_.issuePath.TryAssign(target.path.View());
    }

    // number가 0이면 번호를 붙이지 않는다.
    Result<void> Name(uint32 number) noexcept {
        const PlantExportSettings& settings = request_.settings;
        auto graph = packages_.Layout().ParsePath(request_.graph);
        if (!graph) {
            return Result<void>::Failure(graph.Error());
        }

        StringBuilder path(allocator_);
        auto step = path.TryAppendFormat(
            "{}/", settings.folder.IsEmpty() ? graph.Value().Directory() : settings.folder.View());
        if (step) {
            step = settings.assetName.IsEmpty()
                       ? path.TryAppendFormat("{}_Mesh", graph.Value().Name())
                       : path.TryAppendFormat("{}", settings.assetName.View());
        }

        if (step && number > 0) {
            step = path.TryAppendFormat("_{}", number);
        }

        if (step) {
            step = Place(path.View(), "", out_.mesh);
        }

        if (step && !HasIssue()) {
            step = Place(path.View(), "_Skeleton", out_.skeleton);
        }

        return step && !HasIssue() ? Place(path.View(), "_Physics", out_.physics) : Move(step);
    }

    Result<void> Place(StringView base, StringView suffix, PlantExportTarget& target) noexcept {
        StringBuilder text(allocator_);
        if (auto joined = text.TryAppendFormat("{}{}", base, suffix); !joined) {
            return joined;
        }

        if (auto assigned = target.path.TryAssign(text.View()); !assigned) {
            return assigned;
        }

        auto parsed = packages_.Layout().ParsePath(text.View());
        if (parsed) {
            return target.path.TryAssign(parsed.Value().Text());
        }

        return parsed.Error() == ErrorCode::InvalidArgument
                   ? Stop(PlantExportIssue::InvalidPath, target)
                   : Result<void>::Failure(parsed.Error());
    }

    // 그 경로를 이미 쓰는 것이다. 없으면 entry가 null이고 issue가 None이다.
    Result<void> Look(const PlantExportTarget& target, const AssetIndexEntry*& entry,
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

        auto aliases = service_.Aliases(mount, &out_.diagnostic);
        if (!aliases) {
            return Result<void>::Failure(aliases.Error());
        }

        if (aliases.Value()->Find(path.Value().Key()) != AssetAliasNone) {
            issue = PlantExportIssue::PathTaken;
        }

        return Result<void>::Success();
    }

    Result<void> FindFreeName() noexcept {
        for (uint32 number = 0; number <= MaxNameNumber; number += number == 0 ? 2 : 1) {
            if (auto named = Name(number); !named || HasIssue()) {
                return named;
            }

            bool isFree = true;
            for (const PlantExportTarget* const target :
                 {&out_.mesh, &out_.skeleton, &out_.physics}) {
                const AssetIndexEntry* entry = nullptr;
                PlantExportIssue issue = PlantExportIssue::None;
                if (auto looked = Look(*target, entry, issue); !looked) {
                    return looked;
                }

                // 쓸 수 없는 폴더는 번호를 바꿔도 같다.
                if (issue == PlantExportIssue::NotWritable) {
                    return Stop(issue, *target);
                }

                isFree = isFree && entry == nullptr && issue == PlantExportIssue::None;
            }

            if (isFree) {
                return Result<void>::Success();
            }
        }

        return Stop(PlantExportIssue::NoFreeName, out_.mesh);
    }

    Result<void> FindExisting(PlantExportTarget& target, TypeId type,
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

    Result<void> FindMesh() noexcept {
        const AssetIndexEntry* entry = nullptr;
        return FindExisting(out_.mesh,
                            HasSkeleton() ? GeneratedType<SkeletalMesh>::Id()
                                          : GeneratedType<StaticMesh>::Id(),
                            entry);
    }

    Result<void> FindCompanion(PlantExportTarget& target, TypeId type) noexcept {
        const AssetIndexEntry* entry = nullptr;
        if (auto found = FindExisting(target, type, entry); !found || HasIssue()) {
            return found;
        }

        return entry == nullptr || IsOurs(entry->id) ? Result<void>::Success()
                                                     : Stop(PlantExportIssue::NotOurs, target);
    }

    // 그래프의 기록에 있거나 고칠 메시가 가리키면 우리 것이다.
    bool IsOurs(AssetId companion) const noexcept {
        const PlantExportRecord* const record = request_.record;
        const AssetId mesh = out_.mesh.existing;
        if (record != nullptr && (mesh.IsNull() || record->mesh.asset == mesh) &&
            (record->skeleton.asset == companion || record->physics.asset == companion)) {
            return true;
        }

        if (mesh.IsNull()) {
            return false;
        }

        auto entry = service_.Index().FindById(mesh);
        if (!entry) {
            return false;
        }

        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            if (dependency.asset == companion) {
                return true;
            }
        }

        return false;
    }

    Result<void> CheckWritable() noexcept {
        for (const PlantExportTarget* const target : {&out_.mesh, &out_.skeleton, &out_.physics}) {
            if (target->existing.IsNull()) {
                continue;
            }

            auto step = Result<void>::Success();
            if (auto opened = packages_.Open(target->existing, nullptr, &out_.diagnostic);
                !opened) {
                step = Result<void>::Failure(opened.Error());
            } else if (packages_.Find(target->existing)->HasUnsavedContent()) {
                return Stop(PlantExportIssue::UnsavedEdits, *target);
            } else {
                step = packages_.CheckWritable(target->existing, &out_.diagnostic);
            }

            if (!step) {
                return step.Error() == ErrorCode::OutOfMemory
                           ? Move(step)
                           : Stop(PlantExportIssue::NotWritable, *target);
            }
        }

        return Result<void>::Success();
    }

    AssetService& service_;
    EditorPackageSet& packages_;
    const PlantTargetRequest& request_;
    PlantExportTargets& out_;
    Allocator& allocator_;
};

} // namespace

Result<void> NamePlantExport(AssetService& service, const PlantTargetRequest& request,
                             PlantExportTargets& out) noexcept {
    return TargetFinder(service, request, out).NameOnly();
}

Result<void> FindPlantExportTargets(AssetService& service, const PlantTargetRequest& request,
                                    PlantExportTargets& out) noexcept {
    return TargetFinder(service, request, out).Run();
}

} // namespace rocks::plant
