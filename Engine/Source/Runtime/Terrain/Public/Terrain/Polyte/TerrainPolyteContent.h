#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>
#include <Terrain/Polyte/TerrainPolyteSource.h>

namespace rocks {

// TerrainPolyteContentHash의 판이다. 해시의 식을 고치면 올린다: 저장한 묶음이 모두 낡은 것이 되고
// 레벨을 다시 저장해야 한다. 메시를 만드는 식을 고칠 때는 생성기의 판을 올린다.
inline constexpr uint32 TerrainPolyteContentVersion = 1;

// 묶음 하나의 메시 모양을 정하는 데이터의 해시다(Docs/Design/Terrain 16.3절 — UE
// ALandscapeProxy::GetNaniteContentId). settings, component 크기, component마다 칸, 병합한 높이와
// 법선, 구멍 weight를 넣는다. 다른 칠 weight와 머티리얼은 모양을 바꾸지 않으므로 넣지 않는다.
// 구멍을 칠하지 않은 것과 모두 0인 것은 같다.
//
// sources는 묶음의 component를 칸의 행 우선 순서(TerrainPolyteGroups::Components의 순서)로 둔다.
//
// 사용 예:
//   auto hash = TerrainPolyteContentHash(settings, sources.View());
//   const bool isStale = !hash || hash.Value() != group.contentHash;
//
// 오류: 빈 sources, 순서가 어긋나거나 겹친 칸, null이거나 구조가 어긋난 편집 소스, 서로 다른
// component 크기, 그 크기에 맞지 않는 settings InvalidArgument.
ROCKS_TERRAIN_API Result<ContentHash>
TerrainPolyteContentHash(const TerrainPolyteSettings& settings,
                         Span<const TerrainPolyteSource> sources) noexcept;

// 묶음에 구멍이 아닌 정점이 하나라도 있는지다. 거짓이면 어느 LOD에서도 삼각형이 없으므로 묶음을
// 두지 않는다. sources의 편집 소스는 null이 아니어야 한다(계약).
ROCKS_TERRAIN_API bool HasTerrainPolyteSurface(Span<const TerrainPolyteSource> sources) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
