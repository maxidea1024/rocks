#pragma once

#include "../Tools/TerrainToolKind.h"
#include "../Tools/TerrainToolMode.h"
#include "TerrainEditBlock.h"
#include "TerrainNewNotice.h"

#include <Localization/Text.h>

namespace rocks {

// 지형 편집 모드가 화면에 보이는 글이다(Docs/Design/Terrain 7.9.4절). 패널과 메시지 창이 함께 쓴다.

// 도구를 쓸 수 없는 까닭이다. None이면 빈 글이다.
Text TerrainEditBlockText(TerrainEditBlock block) noexcept;

// 새 지형을 만들지 못한 까닭이다. None이면 빈 글이다.
Text TerrainNewNoticeText(TerrainNewNotice notice) noexcept;

// 도구의 이름과 한 줄 설명이다(UE 도구 막대의 이름과 툴팁).
Text TerrainToolName(TerrainToolKind kind) noexcept;
Text TerrainToolDescription(TerrainToolKind kind) noexcept;

// 탭의 이름과 한 줄 설명이다.
Text TerrainToolModeName(TerrainToolMode mode) noexcept;
Text TerrainToolModeDescription(TerrainToolMode mode) noexcept;

} // namespace rocks
