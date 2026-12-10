#pragma once

// navmesh tile 데이터 byte 꺼내기다(모듈 안·시험 전용 — Detour 형식을 드러내지 않는다).
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Navigation/NavMesh.h>

namespace rocks::navigation {

// navmesh의 tile slot을 차례로 보아 지은 tile마다 byte 수(uint32 little endian 4 byte)와 tile
// 데이터 byte를 out 뒤에 더한다. 같은 입력·설정으로 지은 navmesh는 같은 byte다(scheduler 빌드와
// 직렬 빌드 비교 — Docs/Design/Navigation 4.7절). 오류: NotReady(빈 navmesh), OutOfMemory(실패하면
// out은 부르기 전 크기로 돌아간다).
ROCKS_NAVIGATION_API Result<void> AppendTileBytes(const NavMesh& navMesh,
                                                  Array<uint8>& out) noexcept;

} // namespace rocks::navigation
