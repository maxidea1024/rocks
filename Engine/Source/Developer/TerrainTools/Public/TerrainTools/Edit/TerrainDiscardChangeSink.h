#pragma once

#include <Base/Compiler.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>

namespace rocks {

// 기록하지 않는 변경 sink다(Docs/Design/Terrain 5.5절 — commandlet·쿠커·가져오기처럼 실행 취소가
// 없는 쓰기). 늘 성공한다.
//
// 사용 예:
//   TerrainDiscardChangeSink sink;
//   auto edit = TerrainEditData::Create(63, components, layers, sink);
//
// 수명: 상태가 없다. TerrainEditData보다 오래 살아야 한다.
class TerrainDiscardChangeSink final : public TerrainChangeSink {
public:
    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        (void)change;
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

#if ROCKS_WITH_EDITOR_DATA
    Result<void> RecordWeightPlane(const TerrainWeightPlaneRecord& record) noexcept override {
        (void)record;
        return Result<void>::Success();
    }
#endif
};

} // namespace rocks
