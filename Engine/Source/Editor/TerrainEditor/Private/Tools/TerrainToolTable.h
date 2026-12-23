#pragma once

#include "TerrainToolKind.h"
#include "TerrainToolMode.h"

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/World/TerrainSculptTool.h>

namespace rocks {

// 도구가 드는 탭과 순서, 그리고 높이를 고치는 도구의 종류다(Docs/Design/Terrain 8.9.3절).
//
// 사용 예:
//   for (const TerrainToolKind kind : TerrainToolsOf(TerrainToolMode::Sculpt)) { ... 단추 하나 ...
//   }

// kind가 드는 탭이다.
TerrainToolMode TerrainToolModeOf(TerrainToolKind kind) noexcept;

// mode의 도구들을 도구 막대의 순서로 준다. `,`와 `.` 키도 이 순서로 옮긴다.
Span<const TerrainToolKind> TerrainToolsOf(TerrainToolMode mode) noexcept;

// 붓으로 높이를 고치는 도구면 그 종류다. 아니면 비어 있다.
Optional<TerrainSculptTool> TerrainSculptToolOf(TerrainToolKind kind) noexcept;

// 높이를 고치는 도구가 undo 메뉴에 남기는 이름이다(문자열 상수).
StringView TerrainSculptTitle(TerrainSculptTool tool) noexcept;

} // namespace rocks
