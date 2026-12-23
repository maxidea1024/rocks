#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 내보낼 파일로 친 경로를 out에 담는다. 확장자를 적지 않았으면 png를 붙인다(UE —
// Docs/Design/Terrain 8.9.8절). 빈 경로는 그대로 비어 있다. file은 out의 것이 아니어야 한다. 오류:
// 할당 실패 OutOfMemory.
//
// 사용 예:
//   String path(allocator);
//   if (auto made = MakeTerrainExportPath("D:/Maps/Alps", path); !made) { ... }   // Alps.png
Result<void> MakeTerrainExportPath(StringView file, String& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
