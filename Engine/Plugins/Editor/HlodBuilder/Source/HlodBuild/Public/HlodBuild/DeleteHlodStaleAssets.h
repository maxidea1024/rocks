#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <HlodBuild/HlodUndeletedAsset.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetDatabaseLock;
class AssetService;

// ListHlodStaleAssets가 찾은 에셋의 파일을 지운다(Docs/Design/Hlod 3.6절의 2와 6). 다른 에셋이 쓰는
// 것은 지우지 않는다. 지우지 못한 것은 out에 담고 나머지를 계속 지운다. 다음에 다시 부르면 남은
// 것을 지운다.
//
// 사용 예:
//   Array<HlodUndeletedAsset> undeleted(allocator);
//   auto done = DeleteHlodStaleAssets(allocator, assets, lock, target.data, kept, undeleted);
//
// 오류: 목록을 만들지 못했다(할당 실패). 지우지 못한 것은 오류가 아니다.
ROCKS_HLODBUILD_API Result<void> DeleteHlodStaleAssets(Allocator& allocator, AssetService& assets,
                                                       const AssetDatabaseLock& lock, AssetId data,
                                                       Span<const AssetId> kept,
                                                       Array<HlodUndeletedAsset>& out) noexcept;

} // namespace rocks
