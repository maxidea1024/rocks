#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <TerrainTools/Edit/TerrainChangeRecord.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>

namespace rocks {

// TerrainEditData 쓰기의 변경 기록 받는 쪽이다(Docs/Design/Terrain 5.5절, TND10). 에디터는
// Transaction에 사각형 차이 단계를 쌓는 sink(TerrainEditor — 5.7절)를, commandlet·쿠커는
// TerrainDiscardChangeSink를 넘긴다. 그래서 TerrainTools가 Editor 모듈에 의존하지 않는다.
//
// 사용 예:
//   class StrokeSink final : public TerrainChangeSink {
//       Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override;
//       Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override;
//   };
//
// 수명: TerrainEditData가 사는 동안 빌린다. 같은 스레드에서만 불린다.
class TerrainChangeSink {
public:
    virtual ~TerrainChangeSink() = default;

    // 쓰기가 component 하나의 평면을 바꾸기 전에 부른다. 실패를 돌려주면 쓰기는 그 오류로 끝나고
    // 아무 평면도 바꾸지 않는다(에디터 sink는 열린 Transaction이 없으면 InvalidState — 조용히
    // 기록 없이 쓰지 않는다). change의 span은 이 호출 동안만 유효하다.
    virtual Result<void> RecordChange(const TerrainChangeRecord& change) noexcept = 0;

    // edit layer 조작이 component의 layer 항목을 넣거나 빼기 전에 부른다(5.5절 TN2d2). 실패를
    // 돌려주면 조작은 그 오류로 끝나고 아무 component도 바꾸지 않는다. entry.removed와
    // entry.added는 이 호출 동안만 유효하다(sink가 복사한다).
    virtual Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept = 0;

    // 한 조작이 남길 수 있는 기록 byte 예산이다(5.5절 TN2d2b1 — 큰 Clear·Delete가 넘으면
    // Warning). 에디터 sink는 TransactionLimits::maxSnapshotBytes를 돌려준다(그 Transaction은
    // 다음 Begin 때 기록부에서 버려져 되돌릴 수 없게 된다). 기본값은 한없음이다(기록하지 않는
    // sink).
    virtual usize SnapshotBudgetBytes() const noexcept {
        return NumericLimits<usize>::Max();
    }
};

} // namespace rocks
