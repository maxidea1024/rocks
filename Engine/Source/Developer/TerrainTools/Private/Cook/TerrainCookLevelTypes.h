#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Guid.h>
#include <Core/Result.h>

namespace rocks {

struct AssetIndexEntry;

} // namespace rocks

namespace rocks::terrain_tools {

// 레벨의 본문이나 배치 원소에 type의 component가 있는지를 색인의 타입 태그로 본다. type은
// GeneratedType<T>::Id()다. 오류: 할당 실패.
Result<bool> CookedLevelHasType(const AssetIndexEntry& level, const Guid& type) noexcept;

} // namespace rocks::terrain_tools

#endif // ROCKS_WITH_EDITOR_DATA
