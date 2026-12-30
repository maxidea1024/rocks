#pragma once

#include "TerrainEditBlock.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

class TerrainToolTarget;

// target의 edit layer를 도구로 고칠 수 없는 까닭이다(Docs/Design/Terrain 8.9.3절). 고칠 수 있으면
// None이고, layer나 주인이 없으면 NoLayer다.
TerrainEditBlock TerrainLayerBlock(const TerrainToolTarget& target) noexcept;

// target의 spline을 고칠 수 없는 까닭이다(8.12.5절). 고른 edit layer가 아니라 spline layer를 본다:
// 숨었으면 SplinesHidden, 잠겼으면 SplinesLocked다. 그 layer가 없으면 None이다(지형이 바뀌지 않을
// 뿐이다). 주인이 없으면 NoOwner, layer를 읽지 못하면 NoLayer다.
TerrainEditBlock TerrainSplineLayerBlock(const TerrainToolTarget& target) noexcept;

// 도구가 layer를 고칠 수 없는 까닭(CheckTerrainToolLayer, CanClearTerrainEditLayer)을 화면의
// 까닭으로 바꾼다. None이면 None이다.
TerrainEditBlock TerrainLayerBlockOf(TerrainEditLayerRefusal refusal) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
