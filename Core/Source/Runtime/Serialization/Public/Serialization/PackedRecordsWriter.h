#pragma once

#include <Serialization/PackedRecordLayout.h>

namespace rocks {

// 바깥 ArchiveWriter 위에 PackedRecords payload(형식은 PackedRecordsReader.h)를 제자리로 쓴다.
// Begin이 머리를 쓰고, 호출자가 원소마다 잎의 값을 구성 순서로 out에 바로 쓴 뒤 End가 크기를
// 확인한다. 작업량은 out의 청구다. 실패하면 out의 내용은 정해지지 않으므로 그 writer를 버린다.
// out은 이 writer보다 오래 살아야 한다.
//
// 사용 예(x·y가 double인 원소):
//   auto packed = PackedRecordsWriter::Begin(out, layout, count, maxItems, maxBytes);
//   if (!packed) {
//       return Result<void>::Failure(packed.Error());
//   }
//
//   for (const Point& point : points) {
//       if (auto written = out.WriteF64(point.x); !written) {
//           return written;
//       }
//
//       if (auto written = out.WriteF64(point.y); !written) {
//           return written;
//       }
//   }
//
//   return packed.Value().End();
class ROCKS_SERIALIZATION_API PackedRecordsWriter {
public:
    // 끝나지 않은 layout이나 원소 0개는 InvalidArgument다(빈 배열은 RecordList로 쓴다). 원소 수가
    // maxItems를 넘거나 머리와 값의 합이 maxBytes를 넘으면 쓰기 전에 CapacityExceeded다.
    static Result<PackedRecordsWriter> Begin(ArchiveWriter& out, const PackedRecordLayout& layout,
                                             uint32 count, uint32 maxItems,
                                             usize maxBytes) noexcept;

    // 쓴 값이 원소 수 × 행 크기와 다르면 InvalidArgument다.
    Result<void> End() const noexcept;

private:
    PackedRecordsWriter(const ArchiveWriter& out, usize end) noexcept : out_(&out), end_(end) {
    }

    const ArchiveWriter* out_;
    // 값을 모두 썼을 때의 out 위치다.
    usize end_;
};

} // namespace rocks
