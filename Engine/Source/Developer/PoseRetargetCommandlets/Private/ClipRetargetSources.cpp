#include "ClipRetargetSources.h"

#include "ClipRetargetExitCode.h"

#include <AssetCommandlets/ContinueCommand.h>
#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AssetDatabase/AssetIndex.h>
#include <PoseRetargetCommandlets/ClipRetargetCommandlet.h>

namespace rocks::commandlet_host {

namespace ClipRetargetSources_cpp {

namespace {

// 색인에 있는 에셋의 경로가 아니면 폴더로 본다. AssetId와 "/"는 폴더가 아니다. 오류: OutOfMemory.
Result<bool> IsFolder(const EditSession& session, StringView argument) noexcept {
    if (argument == "/" || !argument.StartsWith("/", StringComparison::CaseSensitive)) {
        return Result<bool>::Success(false);
    }

    if (argument.EndsWith("/", StringComparison::CaseSensitive)) {
        return Result<bool>::Success(true);
    }

    auto path = session.layout.ParsePath(argument);
    if (!path) {
        // "/Game" 같은 마운트의 이름도 여기다.
        return path.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(path.Error())
                                                      : Result<bool>::Success(true);
    }

    return Result<bool>::Success(session.service->Index().FindByPath(path.Value()).Error() ==
                                 ErrorCode::NotFound);
}

// 색인에 없는 argument를 별칭으로 볼 것인지다. 별칭 표를 읽지 못했으면 참이다(그 오류를 알리게).
// 끝이 /인 것과 마운트의 이름은 폴더일 뿐이다. 오류: OutOfMemory.
Result<bool> IsAliased(const EditSession& session, StringView argument) noexcept {
    if (argument.EndsWith("/", StringComparison::CaseSensitive)) {
        return Result<bool>::Success(false);
    }

    ErrorCode error = ErrorCode::None;
    auto path = session.layout.ParsePath(argument);
    if (path) {
        auto entry = session.service->FindEntry(path.Value());
        error = entry ? ErrorCode::None : entry.Error();
    } else {
        error = path.Error();
    }

    if (error == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(error);
    }

    return Result<bool>::Success(path && error != ErrorCode::NotFound);
}

} // namespace

} // namespace ClipRetargetSources_cpp

ClipRetargetSources::ClipRetargetSources(Allocator& allocator) noexcept
    : allocator_(&allocator), assets_(allocator), isFromFolder_(allocator) {
}

bool ClipRetargetSources::IsFromFolder(AssetId asset) const noexcept {
    const bool* const found = isFromFolder_.Find(asset);
    return found != nullptr && *found;
}

Result<void> ClipRetargetSources::AddAsset(AssetId asset, bool isFromFolder) noexcept {
    if (bool* const found = isFromFolder_.Find(asset); found != nullptr) {
        *found = *found && isFromFolder;
        return Result<void>::Success();
    }

    if (auto added = isFromFolder_.Insert(asset, isFromFolder); !added) {
        return Result<void>::Failure(added.Error());
    }

    return assets_.TryPushBack(asset);
}

Result<bool> ClipRetargetSources::AddFolder(const AssetIndex& index, StringView folder) noexcept {
    Array<const AssetIndexEntry*> entries(*allocator_);
    if (auto listed = index.ListUnder(folder, true, entries); !listed) {
        return listed.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(listed.Error())
                                                        : Result<bool>::Success(false);
    }

    bool found = false;
    for (const AssetIndexEntry* entry : entries) {
        if (entry->type != GeneratedType<AnimationClip>::Id() &&
            entry->type != GeneratedType<AnimationComposition>::Id()) {
            continue;
        }

        found = true;
        if (auto added = AddAsset(entry->id, true); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(found);
}

Result<int32> ClipRetargetSources::Add(CommandletOutput& output, const EditSession& session,
                                       StringView argument) noexcept {
    using namespace ClipRetargetSources_cpp;
    const AssetIndex& index = session.service->Index();
    bool isFolder = false;
    if (auto known = IsFolder(session, argument); known) {
        isFolder = known.Value();
    } else {
        return Result<int32>::Failure(known.Error());
    }

    if (isFolder) {
        const bool endsWithSlash = argument.EndsWith("/", StringComparison::CaseSensitive);
        auto found = AddFolder(
            index, argument.SliceBytes(0, argument.ByteCount() - (endsWithSlash ? 1 : 0)));
        if (!found) {
            return Result<int32>::Failure(found.Error());
        }

        if (found.Value()) {
            return Result<int32>::Success(ContinueCommand);
        }

        // 그런 폴더도 없으면 옮긴 에셋의 옛 경로일 수 있다. 별칭이 있거나 별칭 표를 읽지 못하면
        // ResolveAssetArgument가 풀고 알린다.
        auto isAliased = IsAliased(session, argument);
        if (!isAliased) {
            return Result<int32>::Failure(isAliased.Error());
        }

        if (!isAliased.Value()) {
            return Fail(output, *allocator_, ClipRetargetName, ClipRetargetFailed,
                        "NotFound: {}: no asset, and no folder with clips or compositions",
                        argument);
        }
    }

    AssetId asset;
    auto failure = Result<int32>::Success(ClipRetargetFailed);
    if (!ResolveAssetArgument(output, *allocator_, ClipRetargetName, session, argument, asset,
                              failure)) {
        return failure;
    }

    auto added = AddAsset(asset, false);
    return added ? Result<int32>::Success(ContinueCommand) : Result<int32>::Failure(added.Error());
}

} // namespace rocks::commandlet_host
