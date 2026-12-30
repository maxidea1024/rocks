#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks {

// 영속 ID 표다(Docs/Design/Plume/07-PlumeVm.ko.md 7.6절). 호출자(Plume 이미터)가 소유하고 실행이
// 갱신한다. 배정은 행 번호만의 함수라 chunk 크기·병렬·SIMD 폭과 무관하다.
// - acquire_id: 실행 시작의 freeCount를 F라 하면 행 r은 freeIds[F − 1 − r]를 받는다. 실행 뒤
//   freeCount는 F − rowCount이고, 받은 ID는 행 순서로 spawnedIds[spawnedCount..]에 붙는다.
// - update_id: 남은 행은 idToIndex[id] = 출력 열 위치(outputOffset + 남은 순번), 지워진 행은
//   idToIndex[id] = −1이고 ID가 free 목록 끝에 행 순서로 붙는다. 음수 ID(무효 행)는 건너뛴다.
//   maxUsedId는 남은 ID의 최대값과 기존 값 중 큰 값이다.
// - 둘이 함께 있으면 acquire_id가 실행 시작의 free 목록을 쓰고, update_id가 돌려준 ID는 그 뒤에
// 붙는다.
//
// 사용 예:
//   PlumeVmIdTable ids;
//   ids.idToIndex = idToIndexStorage;   // 크기 ≥ 쓰는 ID 최대값 + 1
//   ids.freeIds = freeStorage;          // 용량
//   ids.freeCount = freeCountNow;
//   ids.spawnedIds = spawnedStorage;    // 용량 ≥ spawnedCount + 행 수(acquire_id가 있으면)
//   binding.ids = &ids;
struct PlumeVmIdTable {
    Span<int32> idToIndex;
    Span<int32> freeIds; // 용량이다(freeCount 뒤는 비어 있음)
    int32 freeCount = 0;
    Span<int32> spawnedIds; // 용량이다
    int32 spawnedCount = 0;
    int32 maxUsedId = -1;
    int32 acquireTag = 0; // acquire_id가 tag 출력에 쓰는 값(UE IDAcquireTag)
};

} // namespace rocks
