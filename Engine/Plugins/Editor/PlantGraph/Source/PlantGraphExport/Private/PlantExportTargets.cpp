// 내보낼 에셋의 자리를 정한다(Docs/Design/Foliage 19.2, 19.4절).
#include "PlantExportTargets.h"

#include "PlantMeshOwners.h"

#include <Animation/Skeleton.generated.h>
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
          places_(service, out.problem), allocator_(out.problem.path.GetAllocator()) {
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

        if (auto checked = CheckOwner(); !checked || HasIssue()) {
            return checked;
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
        return places_.HasIssue();
    }

    bool HasSkeleton() const noexcept {
        return request_.settings.meshType == PlantExportMeshType::Skeletal;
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
        auto joined = text.TryAppendFormat("{}{}", base, suffix);
        return joined ? places_.Place(text.View(), target) : Move(joined);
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
                if (auto looked = places_.Look(*target, entry, issue); !looked) {
                    return looked;
                }

                // 쓸 수 없는 폴더는 번호를 바꿔도 같다.
                if (issue == PlantExportIssue::NotWritable) {
                    return places_.Stop(issue, *target);
                }

                isFree = isFree && entry == nullptr && issue == PlantExportIssue::None;
            }

            if (isFree) {
                return Result<void>::Success();
            }
        }

        return places_.Stop(PlantExportIssue::NoFreeName, out_.mesh);
    }

    Result<void> FindMesh() noexcept {
        const AssetIndexEntry* entry = nullptr;
        return places_.FindExisting(out_.mesh,
                                    HasSkeleton() ? GeneratedType<SkeletalMesh>::Id()
                                                  : GeneratedType<StaticMesh>::Id(),
                                    entry);
    }

    // 다른 그래프가 내보낸 메시를 덮지 않는다.
    Result<void> CheckOwner() noexcept {
        const AssetId mesh = out_.mesh.existing;
        if (mesh.IsNull() || (request_.record != nullptr && request_.record->mesh.asset == mesh)) {
            return Result<void>::Success();
        }

        String other(allocator_);
        auto found = FindOtherPlantOwner(service_, mesh, request_.owner, other);
        return !found || other.IsEmpty() ? Move(found)
                                         : places_.Stop(PlantExportIssue::UsedByAnother, out_.mesh);
    }

    Result<void> FindCompanion(PlantExportTarget& target, TypeId type) noexcept {
        const AssetIndexEntry* entry = nullptr;
        if (auto found = places_.FindExisting(target, type, entry); !found || HasIssue()) {
            return found;
        }

        return entry == nullptr || IsOurs(entry->id)
                   ? Result<void>::Success()
                   : places_.Stop(PlantExportIssue::NotOurs, target);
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

            Array<EditorApprovedDrop> approved(allocator_);
            for (const AssetId asset : request_.coming) {
                if (auto added =
                        approved.TryPushBack({.package = target->existing, .target = asset});
                    !added) {
                    return added;
                }
            }

            if (auto checked = places_.CheckWritable(target->existing, *target, approved.View());
                !checked || HasIssue()) {
                return checked;
            }
        }

        return Result<void>::Success();
    }

    AssetService& service_;
    EditorPackageSet& packages_;
    const PlantTargetRequest& request_;
    PlantExportTargets& out_;
    PlantAssetPlaces places_;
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
