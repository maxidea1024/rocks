#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>

namespace rocks::ignis {

// 게시할 Level의 단계 0 벽돌에서 이만큼 떨어진 색인 칸의 단계 0 벽돌까지 표본을 뽑는다. 이음매와
// 채우기와 오차 거두기가 읽는 이웃이 이 안에 든다.
inline constexpr int32 BakeVolumeNeighborCells = 6;

// 표본을 뽑을 벽돌의 번호다(오름차순, Docs/Design/Ignis 14.18.6절). 단계 1과 2는 모두, 단계 0은
// bakedLevels의 Level이 가진 벽돌과 그 곁의 벽돌이다. 게시할 벽돌의 값이 전체를 구울 때와 같다.
//
// 인자: bakedLevels는 BakeScene::bakedLevels(오름차순)다.
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<Array<uint32>> SelectBakeVolumeBricks(const BakeVolumeTree& tree,
                                                                 Span<const uint32> bakedLevels,
                                                                 Allocator& allocator) noexcept;

// 격자와 벽돌의 자리·주인, 고른 벽돌의 해시다. 볼륨 단위 파일이 어느 나무에서 나왔는지 적는 데
// 쓴다. 장면이 같아도 나무를 만드는 코드가 바뀌면 달라진다.
ROCKS_IGNISCORE_API ContentHash HashBakeVolumeTree(const BakeVolumeTree& tree,
                                                   Span<const uint32> selected) noexcept;

} // namespace rocks::ignis
