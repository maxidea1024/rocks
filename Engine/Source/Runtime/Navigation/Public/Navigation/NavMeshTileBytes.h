#pragma once

// navmesh tile 데이터 byte 꺼내기다(결정성 비교·진단 — Detour 형식을 드러내지 않는다).
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Navigation/NavMesh.h>

namespace rocks::navigation {

// navmesh의 tile을 좌표 (y, x, layer) 순서로 보아 tile마다 byte 수(uint32 little endian 4 byte)와
// 지은 tile 데이터 byte를 out 뒤에 더한다. link 영역과 다각형 firstLink는 뺀다(link는 navmesh에
// 더한 순서·salt로 채우는 실행 연결 — Docs/Design/Navigation 4.10절 NV4a2). 같은 입력·설정으로 지은
// tile은 같은 byte다(scheduler 빌드와 직렬 빌드, 증분 다시 짓기와 전체 빌드 비교 — 4.7절·4.10절).
// 오류: NotReady(빈 navmesh), OutOfMemory(실패하면 out은 부르기 전 크기로 돌아간다).
ROCKS_NAVIGATION_API Result<void> AppendTileBytes(const NavMesh& navMesh,
                                                  Array<uint8>& out) noexcept;

} // namespace rocks::navigation
