#pragma once

#include "../Bulk/BakeBulk.h"
#include "ExtractJobKind.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::bake_extract {

class ExtractGameLane;

// 파일에 없는 것(BakeBulkState::Unsaved)을 창구에서 하나씩 복사한다(Docs/Design/Ignis 14.20.9절
// IG-V6a "bulk"). 나머지는 그대로 둔다. 읽지 못한 까닭은 그 bulk에 남는다. 오류: 할당 실패,
// Cancelled.
Result<void> CopyUnsavedBulks(ExtractGameLane& lane, ExtractJobKind kind,
                              Span<bake_bulk::BakeBulk* const> bulks) noexcept;

} // namespace rocks::bake_extract
