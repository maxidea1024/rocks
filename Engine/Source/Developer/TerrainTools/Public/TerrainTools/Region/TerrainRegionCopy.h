#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <TerrainTools/Region/TerrainRegionBox.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionCopyOptions.h>

namespace rocks {

class World;

// World에 놓인 지형에서 상자 안을 복사한다(Docs/Design/Terrain 8.9.7절 — UE
// FLandscapeToolStrokeCopy::Apply). edit layer 하나의 값을 읽고 지형은 바꾸지 않는다. 잠긴 layer도
// 읽는다.
//
// - 상자를 정점 간격으로 나눈 샘플마다 둘레의 네 정점을 섞는다. 상자의 크기가 음수여도 뒤집지
//   않는다(뒤집기는 붙일 때 듣는다).
// - 상자의 위아래로 벗어난 높이는 천장과 바닥에서 잘린다.
// - component가 없는 정점은 값을 섞지 않고 비율만 줄인다.
//
// 사용 예:
//   auto clip = CopyTerrainRegion(world, terrainGuid, layerGuid, box, {});
//   if (clip && clip.Value()) { ... PasteTerrainRegion(...) }
//
// 복사된 샘플이 하나도 없으면(상자가 지형이나 선택 영역 밖) 성공이고 빈 pointer다. 오류: 유효하지
// 않은 상자와 없는 layer InvalidArgument, 샘플이 TerrainRegionClip의 상한을 넘으면
// CapacityExceeded, World의 다른 편집이 진행 중이면 Busy, 지형이나 주인이 없으면 NotFound, 할당
// 실패 OutOfMemory, 읽기의 오류. 게임 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<SharedPtr<const TerrainRegionClip>>
CopyTerrainRegion(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                  const TerrainRegionBox& box, const TerrainRegionCopyOptions& options) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
