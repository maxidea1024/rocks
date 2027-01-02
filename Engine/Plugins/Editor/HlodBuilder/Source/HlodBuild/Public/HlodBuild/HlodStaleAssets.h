#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;

// 굽기가 지울 에셋을 찾는다(Docs/Design/Hlod 3.6절의 지우는 규칙): data를 소유자로 적은 에셋
// 가운데 디스크에 있는 data의 출력 목록에도 kept(지금 일의 결과 파일이 적은 것)에도 없는 것이다.
// 참조하는 쪽이 먼저 나오므로 out의 차례대로 지우면 서로를 막지 않는다.
//
// data의 파일이 색인에 없거나, 파일의 기록을 읽지 못해 확실하지 않은 것은 담지 않는다. 사람이 만든
// 에셋은 소유 기록이 없어 걸리지 않는다.
//
// 사용 예:
//   Array<AssetId> stale(allocator);
//   if (auto listed = ListHlodStaleAssets(allocator, index, target.data, kept, stale); listed) {
//       for (const AssetId& asset : stale) { ... AssetService::Delete(force = false) ... }
//   }
//
// 오류: 할당 실패.
ROCKS_HLODBUILD_API Result<void> ListHlodStaleAssets(Allocator& allocator, const AssetIndex& index,
                                                     AssetId data, Span<const AssetId> kept,
                                                     Array<AssetId>& out) noexcept;

} // namespace rocks
