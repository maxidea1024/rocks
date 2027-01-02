#include <HlodBuild/DeleteHlodStaleAssets.h>

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <HlodBuild/HlodStaleAssets.h>

namespace rocks {

namespace {

Result<void> DeleteAsset(Allocator& allocator, AssetService& assets, const AssetDatabaseLock& lock,
                         AssetId asset, Array<HlodUndeletedAsset>& out) noexcept {
    auto entry = assets.Index().FindById(asset);
    if (!entry) {
        // 이미 없다.
        return entry.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                    : Result<void>::Failure(entry.Error());
    }

    // 지우면 색인의 항목이 없어지므로 경로를 먼저 옮겨 적는다.
    HlodUndeletedAsset failed(allocator);
    if (auto named = failed.path.TryAssign(entry.Value()->path.View()); !named) {
        return named;
    }

    AssetDeleteResult deleted(allocator);
    auto done = assets.Delete(lock, failed.path.View(), false, deleted);
    if (done || done.Error() == ErrorCode::NotFound) {
        return Result<void>::Success();
    }

    failed.error = done.Error();
    failed.referencers = Move(deleted.referencerPaths);
    return out.TryPushBack(Move(failed));
}

} // namespace

Result<void> DeleteHlodStaleAssets(Allocator& allocator, AssetService& assets,
                                   const AssetDatabaseLock& lock, AssetId data,
                                   Span<const AssetId> kept,
                                   Array<HlodUndeletedAsset>& out) noexcept {
    Array<AssetId> stale(allocator);
    if (auto listed = ListHlodStaleAssets(allocator, assets.Index(), data, kept, stale); !listed) {
        return listed;
    }

    for (const AssetId& asset : stale) {
        if (auto deleted = DeleteAsset(allocator, assets, lock, asset, out); !deleted) {
            return deleted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
