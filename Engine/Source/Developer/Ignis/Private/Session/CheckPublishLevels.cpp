#include "CheckPublishLevels.h"

#include "../IgnisAllocator.h"
#include "../Publish/PublishTarget.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ProjectLayout.h>

namespace rocks::bake_session {

namespace CheckPublishLevels_cpp {

namespace {

// 디스크의 파일이 읽기 전용인지다(소스 관리에서 체크아웃하지 않은 파일). 없는 파일은 아니다.
Result<bool> IsReadOnlyFile(const EditorPackageSet& packages, StringView logicalPath) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    auto path = ParseLogicalPath(allocator, logicalPath);
    if (!path) {
        return Result<bool>::Failure(path.Error());
    }

    String file(allocator);
    if (auto made = packages.Index()->Layout().TryMakeFilePath(path.Value(), file); !made) {
        return Result<bool>::Failure(made.Error());
    }

    platform::FileInfo info;
    const platform::FileStatus read =
        packages.Files().Stat(file.View().Data(), file.View().ByteCount(), info);
    return Result<bool>::Success(read && info.readOnly);
}

// 저장할 수 없으면 그 오류를 돌려준다. 저장할 수 있으면 None이다.
ErrorCode PublishError(EditorPackageSet& packages, AssetId level) noexcept {
    bake_publish::PublishTarget target(detail::IgnisAllocator());
    if (auto resolved = bake_publish::ResolvePublishTarget(packages, level, target); !resolved) {
        return resolved.Error();
    }

    auto isDataReadOnly = IsReadOnlyFile(packages, target.dataPath.View());
    if (!isDataReadOnly) {
        return isDataReadOnly.Error();
    }

    // Level 파일은 연결이 바뀔 때만(처음 굽거나 다른 Level과 자료를 함께 가리킬 때) 바뀐다.
    auto isLevelReadOnly = target.isLinked ? Result<bool>::Success(false)
                                           : IsReadOnlyFile(packages, target.levelPath.View());
    if (!isLevelReadOnly) {
        return isLevelReadOnly.Error();
    }

    return isDataReadOnly.Value() || isLevelReadOnly.Value() ? ErrorCode::PermissionDenied
                                                             : ErrorCode::None;
}

} // namespace

} // namespace CheckPublishLevels_cpp

Result<void> AddRefusal(BakeRefusal refusal, AssetId level, uint64 value,
                        Array<BakeDiagnostic>& diagnostics) noexcept {
    BakeDiagnostic diagnostic(detail::IgnisAllocator());
    diagnostic.code = IgnisDiagnosticCode::BakeRefused;
    diagnostic.severity = IgnisDiagnosticSeverity::Error;
    diagnostic.detail = static_cast<uint64>(refusal);
    diagnostic.values[0] = value;
    diagnostic.asset = level;
    return diagnostics.TryPushBack(Move(diagnostic));
}

Result<void> CheckPublishLevels(EditorPackageSet* packages,
                                Span<const bake_extract::BakeLevel> levels,
                                Array<BakeDiagnostic>& diagnostics) noexcept {
    using namespace CheckPublishLevels_cpp;
    for (const bake_extract::BakeLevel& level : levels) {
        if (!level.isInBuildSet) {
            continue;
        }

        if (level.asset.IsNull()) {
            if (auto added = AddRefusal(BakeRefusal::LevelNotSaved, {}, 0, diagnostics); !added) {
                return added;
            }

            continue;
        }

        const ErrorCode error =
            packages != nullptr ? PublishError(*packages, level.asset) : ErrorCode::None;
        if (error == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(error);
        }

        if (error != ErrorCode::None) {
            if (auto added = AddRefusal(BakeRefusal::NotWritable, level.asset,
                                        static_cast<uint64>(error), diagnostics);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_session
