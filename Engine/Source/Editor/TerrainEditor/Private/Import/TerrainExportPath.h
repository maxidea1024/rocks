#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

enum class TerrainExportProblem : uint8;
struct TerrainExportFiles;

// 내보낼 파일로 친 경로를 out에 담는다. 확장자를 적지 않았으면 png를 붙인다(UE —
// Docs/Design/Terrain 8.9.8절). 빈 경로는 그대로 비어 있다. file은 out의 것이 아니어야 한다. 오류:
// 할당 실패 OutOfMemory.
//
// 사용 예:
//   String path(allocator);
//   if (auto made = MakeTerrainExportPath("D:/Maps/Alps", path); !made) { ... }   // Alps.png
Result<void> MakeTerrainExportPath(StringView file, String& out) noexcept;

// files를 쓸 수 없는 까닭이다(8.10.6절). 경로가 비어 있는 것은 보지 않는다. 쓸 수 없는 형식이
// 먼저이고, 다음은 둘이 같은 파일을 쓰는지다: 값 파일과 함께 쓰는 파일(.raw의 .json)을 모두 본다.
// 대소문자와 구분자의 모양은 가리지 않고, 심볼릭 링크는 풀지 않는다. 오류: 할당 실패 OutOfMemory.
//
// 사용 예:
//   (void)files.AddHeights("D:/Out/Alps.raw", formats);
//   (void)files.AddWeights("D:/Out/Alps.r8", formats);
//   auto problem = CheckTerrainExport(files);            // Clash: 둘 다 Alps.json을 쓴다
Result<TerrainExportProblem> CheckTerrainExport(const TerrainExportFiles& files) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
