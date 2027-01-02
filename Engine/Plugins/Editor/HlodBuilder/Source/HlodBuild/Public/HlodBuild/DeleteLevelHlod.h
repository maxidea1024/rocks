#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <HlodBuild/HlodUndeletedAsset.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetDatabaseLock;
class AssetService;

namespace platform {

class FileSystem;

} // namespace platform

// level의 굽기 결과를 모두 지운다(Docs/Design/Hlod 3.7절 --delete). 하던 일(jobFiles의 jobRoot)도
// 버린다. 빈 자료와 레벨의 연결은 남고, 굽지 않은 레벨과 똑같이 쿠킹된다. 지울 것이 없으면 아무것도
// 고치지 않고 거짓이다. 도중에 멈춰도 다시 부르면 마저 지운다. 지우지 못한 것은 undeleted에 담는다.
//
// 사용 예:
//   Array<HlodUndeletedAsset> undeleted(allocator);
//   auto deleted = DeleteLevelHlod(allocator, assets, lock, level, files, jobRoot, undeleted);
//
// 오류: ResolveHlodPublishTarget, LinkHlodData, HlodJobFolder, CommitHlodData의 오류, 할당 실패.
ROCKS_HLODBUILD_API Result<bool> DeleteLevelHlod(Allocator& allocator, AssetService& assets,
                                                 const AssetDatabaseLock& lock, AssetId level,
                                                 platform::FileSystem& jobFiles, StringView jobRoot,
                                                 Array<HlodUndeletedAsset>& undeleted) noexcept;

} // namespace rocks
