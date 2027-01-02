#include <HlodBuild/DeleteLevelHlod.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <HlodBuild/DeleteHlodStaleAssets.h>
#include <HlodBuild/HlodDataValues.h>
#include <HlodBuild/HlodJobChoice.h>
#include <HlodBuild/HlodJobFolder.h>
#include <HlodBuild/HlodPublishTarget.h>
#include <HlodBuild/PublishHlodData.h>

namespace rocks {

Result<bool> DeleteLevelHlod(Allocator& allocator, AssetService& assets,
                             const AssetDatabaseLock& lock, AssetId level,
                             platform::FileSystem& jobFiles, StringView jobRoot,
                             Array<HlodUndeletedAsset>& undeleted) noexcept {
    using Out = Result<bool>;
    EditorPackageSet& packages = assets.Packages();
    HlodPublishTarget target(allocator);
    if (auto resolved = ResolveHlodPublishTarget(allocator, packages, level, target); !resolved) {
        return Out::Failure(resolved.Error());
    }

    HlodJobFolder job(allocator, jobFiles);
    const HlodJobChoice choice(allocator);
    const auto discardJob = [&]() noexcept {
        auto opened = job.Open(jobRoot, Guid{}, choice, true);
        return opened ? job.Finish() : Result<void>::Failure(opened.Error());
    };
    if (target.isNewData && !target.isLinked) {
        // 자료의 파일만 잃었으면 그 에셋이 남아 있다.
        Array<const AssetIndexEntry*> owned(allocator);
        if (auto found = assets.Index().FindByOwner(target.data, owned); !found) {
            return Out::Failure(found.Error());
        }

        if (owned.IsEmpty()) {
            auto discarded = discardJob();
            return discarded ? Out::Success(false) : Out::Failure(discarded.Error());
        }
    }

    auto done = LinkHlodData(allocator, packages, lock, target);
    done = done ? discardJob() : Move(done);
    // 빈 자료를 저장하는 순간이 확정이다.
    done = done ? CommitHlodData(allocator, packages, lock, target, HlodDataValues(allocator))
                : Move(done);
    done = done ? DeleteHlodStaleAssets(allocator, assets, lock, target.data, {}, undeleted)
                : Move(done);
    return done ? Out::Success(true) : Out::Failure(done.Error());
}

} // namespace rocks
