#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraph/PlantExportRecord.h>

// 그래프에 남기는 기록을 다룬다(Docs/Design/Foliage 19.5절).
namespace rocks::plant {

// node의 기록이다. 없으면 null이다.
const PlantExportRecord* FindPlantRecord(Span<const PlantExportRecord> records,
                                         const Guid& node) noexcept;

// 오류: 할당 실패.
Result<void> CopyPlantRecord(const PlantExportRecord& from, PlantExportRecord& to) noexcept;

bool AreSamePlantRecords(const PlantExportRecord& left, const PlantExportRecord& right) noexcept;

// records에서 nodes에 없는 것을 빼고 updates의 것을 바꾸거나 더한다. 바뀐 것이 있으면 참이다.
// 오류: 할당 실패.
Result<bool> UpdatePlantRecords(Array<PlantExportRecord>& records, Span<const Guid> nodes,
                                Span<const PlantExportRecord> updates) noexcept;

} // namespace rocks::plant
