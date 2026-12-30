#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>

namespace rocks {

class TerrainInfo;

// 지형의 component가 있는 칸들을 행 우선 순서로 keys에 담는다. 할당에 실패하면 Warning을 남기고
// 거짓이다.
bool ReadTerrainComponentKeys(const TerrainInfo& info, Array<IntVec2>& keys) noexcept;

// key 칸의 component가 가진 정점의 사각형(max는 들지 않는다)이다. quads는 한 변의 quad 수다.
IntRect TerrainComponentVertices(IntVec2 key, int32 quads) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
