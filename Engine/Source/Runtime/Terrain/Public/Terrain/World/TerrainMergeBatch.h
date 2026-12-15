#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainMergeRequest.h>

namespace rocks {

// 지형 하나에서 꺼낸 병합 예약 묶음이다(Docs/Design/Terrain 2.7절 TN2c2a —
// TerrainWorldSubsystem::TakeMergeRequests). 처리(병합)는 에디터 TN2d가 한다.
//
// - full: 지형 전체 예약 종류(None이면 전체 예약 없음).
// - components: component 예약(칸 키 행 우선 — y 다음 x, 결정적).
//
// 사용 예:
//   TerrainMergeBatch batch;
//   if (subsystem->TakeMergeRequests(guid, batch) && !batch.IsEmpty()) { ... }
//
// 에디터 데이터 빌드에만 있다.
struct TerrainMergeBatch {
    bool IsEmpty() const noexcept {
        return full == TerrainMergeKind::None && components.IsEmpty();
    }

    TerrainMergeKind full = TerrainMergeKind::None;
    Array<TerrainMergeRequest> components{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
