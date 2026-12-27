#include "AssignAtlasGroups.h"

#include "../IgnisAllocator.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Ignis/BakeExtractResult.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <World/World.h>

namespace rocks::bake_session {

namespace AssignAtlasGroups_cpp {

namespace {

// 레벨 인스턴스의 결과도 주 Level에 게시하므로 주 Level만 본다.
bool PublishesMainLevel(const BakeExtractResult& extracted) noexcept {
    for (const AssetId& level : extracted.publishLevels) {
        if (!level.IsNull() && level == extracted.mainLevel) {
            return true;
        }
    }

    return false;
}

Result<void> AddCellsUnavailable(ErrorCode error, BakeExtractResult& extracted) noexcept {
    BakeDiagnostic diagnostic(detail::IgnisAllocator());
    diagnostic.code = IgnisDiagnosticCode::StreamingCellsUnavailable;
    diagnostic.severity = IgnisDiagnosticSeverity::Warning;
    diagnostic.detail = static_cast<uint64>(error);
    diagnostic.asset = extracted.mainLevel;
    return extracted.diagnostics.TryPushBack(Move(diagnostic));
}

} // namespace

} // namespace AssignAtlasGroups_cpp

Result<void> AssignAtlasGroups(World& world, EditorPackageSet& packages,
                               LevelStreamingRowSource source,
                               BakeExtractResult& extracted) noexcept {
    using namespace AssignAtlasGroups_cpp;
    extracted.allocationGroups.Clear();
    const Array<BakeAllocation>& allocations = extracted.scene.allocations;
    if (allocations.IsEmpty() || !PublishesMainLevel(extracted)) {
        return Result<void>::Success();
    }

    Allocator& allocator = detail::IgnisAllocator();
    LevelStreamingOwners owners(allocator);
    if (auto listed =
            ListLevelStreamingOwners(allocator, world, world.MainLevel(), packages, source, owners);
        !listed) {
        return listed.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : AddCellsUnavailable(listed.Error(), extracted);
    }

    if (owners.actors.Count() == 0 && owners.placements.Count() == 0) {
        return Result<void>::Success();
    }

    if (auto reserved = extracted.allocationGroups.TryReserve(allocations.Size()); !reserved) {
        return reserved;
    }

    for (const BakeAllocation& allocation : allocations) {
        const BakeInstanceOwner& owner = extracted.instanceOwners[allocation.instance];
        const uint32* cell =
            owner.isPlacement ? owners.placements.Find(owner.id) : owners.actors.Find(owner.id);
        (void)extracted.allocationGroups.TryPushBack(cell != nullptr ? *cell + 1 : 0u);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_session
