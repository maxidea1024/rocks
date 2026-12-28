#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainInfo;
class World;

// 지형에 아직 결과가 없거나 낡은 스크립트 brush가 있는지다(Docs/Design/Terrain 18.9절). brush가
// 만든 모양을 데이터로 굳히거나 옮기는 조작(Collapse All, Resize)이 먼저 본다. World를 바꾸지
// 않는다. 오류: brush나 edit layer나 component를 읽지 못한 오류, 할당 실패.
Result<bool> HasPendingTerrainBrushes(World& world, const TerrainInfo& info) noexcept;

// 지형의 주인 terrain을 가리키는 brush를 모두 뗀다. 숨긴 것과 붙은 layer가 없는 것도 든다. 필드
// 쓰기는 EditObjects(출처 Tool)다. 오류는 첫 실패이고 앞에 뗀 것은 되돌리지 않는다(Transaction을 연
// 쪽이 취소한다).
Result<void> DetachTerrainBrushes(World& world, ObjectHandle terrain) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
