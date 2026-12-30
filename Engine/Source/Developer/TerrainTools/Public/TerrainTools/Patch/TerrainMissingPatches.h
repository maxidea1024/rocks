#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class World;

// 지형 terrainGuid의 component에서 빠진 패치의 행(TerrainAppliedPatch::missing)을 지우고 지운 행의
// 수를 돌려준다. 빠진 행은 패치가 든 레벨이 로드되지 않은 채 지형을 병합하면 생기고, 남아 있는
// 동안 그 component의 쿠킹이 거절된다(Docs/Design/Terrain 15.7절). 그 레벨을 지웠거나 더는 이
// 지형과 함께 쓰지 않을 때 부른다. 땅은 그대로다: 이미 패치 없이 병합된 모양이다. 그 레벨을 다시
// 로드하면 패치가 다시 적용된다.
//
// 편집 기록 없이 쓰고, 바꾼 proxy를 재저장 목록에 넣는다(TerrainWorldSubsystem::NoteProxyModified).
// 오류: 지형 색인이나 지형이 없으면 NotFound, component를 읽지 못한 오류, 할당 실패. 앞에 지운 행은
// 그대로 지워져 있다.
//
// 사용 예:
//   auto forgotten = ForgetMissingTerrainPatches(world, terrainGuid);
//   if (forgotten && forgotten.Value() > 0) { ... 레벨을 저장한다 ... }
ROCKS_TERRAINTOOLS_API Result<usize> ForgetMissingTerrainPatches(World& world,
                                                                 const Guid& terrainGuid) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
