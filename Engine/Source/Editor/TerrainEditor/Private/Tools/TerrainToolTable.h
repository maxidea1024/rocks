#pragma once

#include "TerrainToolKind.h"
#include "TerrainToolMode.h"

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <TerrainTools/Brush/TerrainBrushKind.h>
#include <TerrainTools/Paint/TerrainPaintTool.h>
#include <TerrainTools/World/TerrainSculptTool.h>

namespace rocks {

// 도구가 드는 탭과 순서, 높이를 고치는 도구의 종류, 그리고 도구가 쓸 수 있는 붓이다(Docs/Design/
// Terrain 8.9.3–8.9.7절, 8.10.3절).
//
// 사용 예:
//   for (const TerrainToolKind kind : TerrainToolsOf(TerrainToolMode::Sculpt)) { ... 단추 하나 ...
//   }

// kind가 드는 탭이다.
TerrainToolMode TerrainToolModeOf(TerrainToolKind kind) noexcept;

// mode의 도구들을 도구 막대의 순서로 준다. `,`와 `.` 키도 이 순서로 옮긴다.
Span<const TerrainToolKind> TerrainToolsOf(TerrainToolMode mode) noexcept;

// 붓으로 높이를 고치는 도구면 그 종류다. 아니면 비어 있다(경사로와 Mirror는
// 붓을 쓰지 않고, Visibility와 Mask는 높이를 고치지 않고, Copy/Paste는 칠도 고친다).
Optional<TerrainSculptTool> TerrainSculptToolOf(TerrainToolKind kind) noexcept;

// 칠 layer의 weight를 고치는 도구면 그 종류다. 아니면 비어 있다(PaintMask는 선택 영역만 고친다).
Optional<TerrainPaintTool> TerrainPaintToolOf(TerrainToolKind kind) noexcept;

// 선택 영역을 칠하는 도구인지다. 두 탭에 하나씩 있다.
constexpr bool IsTerrainMaskTool(TerrainToolKind kind) noexcept {
    return kind == TerrainToolKind::Mask || kind == TerrainToolKind::PaintMask;
}

// 도구가 고치는 대상이다(8.11.2절 — UE CurrentToolTarget). Manage 탭의 도구와 선택 영역을 칠하는
// 도구는 비어 있다: 앞 도구의 대상이 남는다.
Optional<TerrainToolTargetType> TerrainTargetTypeOf(TerrainToolKind kind) noexcept;

// 고른 edit layer에 쓰는 도구인지다(UE DoesCurrentToolAffectEditLayers).
bool AffectsTerrainEditLayers(TerrainToolKind kind) noexcept;

// kind가 쓸 수 있는 붓을 단추 순서로 준다(UE ValidBrushes). 첫 붓이 처음 붓이다. 비어 있으면
// 붓 도구가 아니다: component 도구의 붓은 하나뿐이고 고르지 않는다.
Span<const TerrainBrushKind> TerrainBrushesOf(TerrainToolKind kind) noexcept;

// 붓의 세기(TerrainSculptValues::strength)를 쓰는 도구인지다. 구멍은 있거나 없으므로 Visibility는
// 쓰지 않는다. 붓이 없는 경사로와 Mirror도 쓰지 않는다. Copy/Paste는 참이지만 Region 붓은 세기를
// 보지 않는다.
bool UsesTerrainBrushStrength(TerrainToolKind kind) noexcept;

// 선택 영역을 붓의 mask로 쓰는 설정을 보이는 도구인지다(UE SupportsMask). Visibility는 거짓이지만
// 붓은 영역을 따른다(8.9.6절).
bool ShowsTerrainRegionMask(TerrainToolKind kind) noexcept;

// 높이를 고치는 도구가 undo 메뉴에 남기는 이름이다(문자열 상수).
StringView TerrainSculptTitle(TerrainSculptTool tool) noexcept;

// 칠하는 도구가 undo 메뉴에 남기는 이름이다(문자열 상수).
StringView TerrainPaintTitle(TerrainPaintTool tool) noexcept;

} // namespace rocks
