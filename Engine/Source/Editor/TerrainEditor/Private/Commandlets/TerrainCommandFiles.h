#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainCommandPair.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 명령의 결과에 적을 파일들이다: "Alps.png"나 "Alps.png and 2 more". heightmap이 비어 있으면
// weights의 처음 것이 앞에 온다. 둘 다 비면 out도 비어 있다. 오류: 할당 실패 OutOfMemory.
//
// 사용 예:
//   String files(allocator);
//   auto listed = ListTerrainCommandFiles(options.file, options.weights.View(), files);
Result<void> ListTerrainCommandFiles(StringView heightmap, Span<const TerrainCommandPair> weights,
                                     String& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
