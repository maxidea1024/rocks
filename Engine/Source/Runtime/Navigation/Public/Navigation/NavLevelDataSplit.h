#pragma once

// 레벨 navigation 데이터를 스트리밍 셀에 나누는 계산이다(Docs/Design/Navigation 8.3절 NV9a).
// World와 파일을 쓰지 않으며 같은 입력이면 같은 결과를 낸다.
//
// 사용 예:
//   Result<NavLevelData> whole = NavLevelData::Open(savedBytes);
//   Array<NavTileChunk> chunks(NavigationAllocator());
//   if (whole && BuildNavTileChunks(whole.Value(), chunkSize, chunks)) {
//       Result<Array<uint8>> main = WriteNavMainData(whole.Value());
//       const NavTileChunk* const placed[] = {&chunks[0]};
//       Result<Array<uint8>> cell = WriteNavCellData(whole.Value(), placed);
//   }
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavTileChunk.h>

namespace rocks {

// 묶음 칸 한 변의 하한(cm)이다. 이보다 작으면 안으로 줄인 셀 고르기 상자가 뜻을 잃는다.
inline constexpr double NavMinTileChunkSize = 100.0;

// whole의 tile을 World 원점 기준 chunkSize(cm) 칸으로 묶는다. tile은 중심이 든 칸 하나에만 들고,
// 모든 agent의 tile이 같은 칸을 쓴다. 결과는 (칸 y, 칸 x) 순이고 빈 묶음은 없다(tile이 없는
// 데이터는 묶음 0개다).
//
// 오류(out은 비운다): InvalidArgument(whole이 Whole 종류가 아님, chunkSize가 유한하지 않거나
// NavMinTileChunkSize보다 작음, 칸 번호가 double이 정확히 담는 정수 범위를 넘음), OutOfMemory.
ROCKS_NAVIGATION_API Result<void> BuildNavTileChunks(const NavLevelData& whole, double chunkSize,
                                                     Array<NavTileChunk>& out) noexcept;

// 주 데이터(NavLevelDataKind::Main)를 쓴다. whole의 상자와, 모든 tile의 좌표 목록만 든다.
//
// 오류: InvalidArgument(whole이 Whole 종류가 아니거나 agent가 없음), CapacityExceeded(byte 상한),
// OutOfMemory.
ROCKS_NAVIGATION_API Result<Array<uint8>> WriteNavMainData(const NavLevelData& whole) noexcept;

// 셀 데이터(NavLevelDataKind::Cell)를 쓴다. chunks는 그 셀에 놓인 묶음이고 순서는 결과에 영향이
// 없다. tile이 없는 agent는 넣지 않는다. tile byte는 원본 그대로다.
//
// 오류: InvalidArgument(whole이 Whole 종류가 아님, chunks가 비었거나 null이 있음, 원본에 없는 tile
// 번호, 같은 tile이 둘), CapacityExceeded(byte 상한), OutOfMemory.
ROCKS_NAVIGATION_API Result<Array<uint8>>
WriteNavCellData(const NavLevelData& whole, Span<const NavTileChunk* const> chunks) noexcept;

} // namespace rocks
