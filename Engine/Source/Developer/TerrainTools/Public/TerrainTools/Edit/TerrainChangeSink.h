#pragma once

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
    // 돌려주면 조작은 그 오류로 끝나고 아무 component도 바꾸지 않는다. entry.removed는 이 호출
    // 동안만 유효하다.
    virtual Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept = 0;
};

} // namespace rocks
