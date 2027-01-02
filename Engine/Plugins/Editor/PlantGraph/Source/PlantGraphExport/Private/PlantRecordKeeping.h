#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <PlantGraph/PlantBarkRecord.h>
#include <PlantGraph/PlantExportRecord.h>

// 그래프에 남기는 기록을 다룬다(Docs/Design/Foliage 19.5, 20.7절). Record는 PlantExportRecord나
// PlantBarkRecord다.
namespace rocks::plant {

// 오류: 할당 실패.
Result<void> CopyPlantRecord(const PlantExportRecord& from, PlantExportRecord& to) noexcept;
Result<void> CopyPlantRecord(const PlantBarkRecord& from, PlantBarkRecord& to) noexcept;

bool AreSamePlantRecords(const PlantExportRecord& left, const PlantExportRecord& right) noexcept;
bool AreSamePlantRecords(const PlantBarkRecord& left, const PlantBarkRecord& right) noexcept;

// graph가 적은 node의 기록이다. 없으면 null이다.
template <class Record>
const Record* FindPlantRecord(const Array<Record>& records, const Guid& graph,
                              const Guid& node) noexcept {
    for (const Record& record : records) {
        if (record.graph == graph && record.node == node) {
            return &record;
        }
    }

    return nullptr;
}

// from의 기록을 to의 끝에 복사한다. 오류: 할당 실패.
template <class Record>
Result<void> CopyPlantRecords(const Array<Record>& from, Array<Record>& to) noexcept {
    for (const Record& record : from) {
        Record copy(to.GetAllocator());
        auto copied = CopyPlantRecord(record, copy);
        if (copied) {
            copied = to.TryPushBack(Move(copy));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

// records에서 nodes에 없는 것을 빼고 updates의 것을 바꾸거나 더한다. 바뀐 것이 있으면 참이다.
// 오류: 할당 실패.
template <class Record>
Result<bool> UpdatePlantRecords(Array<Record>& records, Span<const Guid> nodes,
                                const Array<Record>& updates) noexcept {
    bool hasChanged = false;
    for (usize index = records.Size(); index > 0; --index) {
        bool isKept = false;
        for (const Guid& node : nodes) {
            isKept = isKept || node == records[index - 1].node;
        }

        if (isKept) {
            continue;
        }

        hasChanged = true;
        if (auto removed = records.TryRemoveAt(index - 1); !removed) {
            return Result<bool>::Failure(removed.Error());
        }
    }

    for (const Record& update : updates) {
        Record copy(records.GetAllocator());
        if (auto copied = CopyPlantRecord(update, copy); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        Record* known = nullptr;
        for (Record& record : records) {
            known = record.node == update.node ? &record : known;
        }

        if (known == nullptr) {
            if (auto added = records.TryPushBack(Move(copy)); !added) {
                return Result<bool>::Failure(added.Error());
            }

            hasChanged = true;
        } else if (!AreSamePlantRecords(*known, copy)) {
            *known = Move(copy);
            hasChanged = true;
        }
    }

    return Result<bool>::Success(hasChanged);
}

} // namespace rocks::plant
