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

// 묶음 하나의 재료가 맞는지다. sources는 묶음의 component를 칸의 행 우선 순서
// (TerrainPolyteGroups::Components의 순서)로 둔다. 병합이 남은 재료인지는 보지 않는다.
//
// 오류: 빈 sources, 순서가 어긋나거나 겹친 칸, 한 묶음에 들지 않는 칸, null이거나 구조가 어긋난
// 편집 소스, 서로 다른 component 크기, 그 크기에 맞지 않는 settings InvalidArgument.
ROCKS_TERRAIN_API Result<void>
ValidateTerrainPolyteSources(const TerrainPolyteSettings& settings,
                             Span<const TerrainPolyteSource> sources) noexcept;

// 묶음 하나의 메시 모양을 정하는 데이터의 해시다(Docs/Design/Terrain 16.3절 — UE
// ALandscapeProxy::GetNaniteContentId). settings, component 크기, component마다 칸, 병합한 높이와
// 법선, 구멍 weight를 넣는다. 다른 칠 weight와 머티리얼은 모양을 바꾸지 않으므로 넣지 않는다.
// 구멍을 칠하지 않은 것과 모두 0인 것은 같다.
//
// 사용 예:
//   auto hash = TerrainPolyteContentHash(settings, sources.View());
//   const bool isStale = !hash || hash.Value() != group.contentHash;
//
// 오류: ValidateTerrainPolyteSources의 오류.
ROCKS_TERRAIN_API Result<ContentHash>
TerrainPolyteContentHash(const TerrainPolyteSettings& settings,
                         Span<const TerrainPolyteSource> sources) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
