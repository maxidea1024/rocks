#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Polyte/TerrainPolyteGroup.h>

namespace rocks {

class World;

// 지형 Actor proxy를 지금 저장하면 적을 Polyte 메시 묶음을 구한다(Docs/Design/Terrain 16.7절):
// component를 묶음으로 나누고, 속성에서 설정을 정하고, 병합한 높이와 구멍의 해시를 구한다. 그릴
// 표면이 없는 묶음(모두 구멍)은 isEmpty로 적는다. World를 바꾸지 않는다. enablePolyte는 보지
// 않는다.
//
// 인자: level은 proxy를 저장하는 레벨이다. 게임이 메시의 id를 구할 때 쓴다.
//
// 사용 예:
//   Array<TerrainPolyteGroup> groups(TerrainAllocator());
//   if (auto built = BuildTerrainPolyteGroups(world, proxy, level, groups); !built) { ... }
//
// 오류(out은 빈다): 지형 색인에 없는 proxy NotFound, 높이나 weight의 병합이 남았으면 NotReady, 편집
// 소스가 없거나 어긋났으면 CorruptData, 정할 수 없는 설정이나 null인 level InvalidArgument, 할당
// 실패. 스레드: World의 게임 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<void>
BuildTerrainPolyteGroups(World& world, ObjectHandle proxy, AssetId level,
                         Array<TerrainPolyteGroup>& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
