#pragma once

#include <Serialization/PackedRecordLayout.h>

// 숫자 struct 배열을 한 덩어리로 담은 필드(WireType::PackedRecords = 20)를 읽는다(설계:
// Docs/Design/PackedStructArray.ko.md 3.1·4.4·4.5절).
//
// 형식(little endian): u8 형식 번호 1 + u32 원소 수(1 이상) + u32 노드 수 + 원소 struct(Guid ID,
// u32 버전, u32 자식 수) + 노드들(Guid 필드 ID, u32 wire tag, tag가 Record면 Guid struct ID, u32
// 버전, u32 자식 수) + 값(원소마다 숫자 잎을 노드 순서로). 필드 값 자리에만 오며 컨테이너 안
// 자리(WireSlot)는 받지 않는다.
namespace rocks {

// 머리를 모두 검증한 뒤 구성과 값 범위를 내준다. 구성만 소유하고 값은 원본 byte를 빌리므로 원본은
// 이 reader보다 오래 살아야 한다. 이동만 된다.
//
// 사용 예:
//   auto packed = PackedRecordsReader::OpenField(allocator, parent, field, maxItems);
//   if (!packed) {
//       return Result<void>::Failure(packed.Error());
//   }
//
//   for (uint32 index = 0; index < packed.Value().ItemCount(); ++index) {
//       const Span<const uint8> row = packed.Value().Row(index);
//       // Layout().Nodes()[n].rowOffset에서 잎 값을 읽는다
//   }
class ROCKS_SERIALIZATION_API PackedRecordsReader {
public:
    // payload는 값 하나의 ArchiveReader(위치 0)다. 형식 번호가 1이 아니면 Unsupported, 원소 수가
    // maxItems를 넘으면 CapacityExceeded, 그 밖에 머리가 규칙과 다르거나 남은 byte가 원소 수 × 행
    // 크기와 다르면 CorruptData다. 원소 수만큼 작업량을 먼저 청구한다.
    static Result<PackedRecordsReader> Open(Allocator& allocator, ArchiveReader&& payload,
                                            uint32 maxItems) noexcept;
    // parent가 돌려준 PackedRecords 필드를 parent와 같은 예산·한도로 연다. wire tag가 다르면
    // TypeMismatch, 이동된 parent나 parent 밖의 범위는 InvalidArgument다.
    static Result<PackedRecordsReader> OpenField(Allocator& allocator, const RecordReader& parent,
                                                 const FieldView& field, uint32 maxItems) noexcept;

    PackedRecordsReader(PackedRecordsReader&&) noexcept = default;
    PackedRecordsReader& operator=(PackedRecordsReader&&) noexcept = default;
    PackedRecordsReader(const PackedRecordsReader&) = delete;
    PackedRecordsReader& operator=(const PackedRecordsReader&) = delete;

    uint32 ItemCount() const noexcept {
        return count_;
    }

    const PackedRecordLayout& Layout() const noexcept {
        return layout_;
    }

    // 모든 원소의 값이다(원소 수 × 행 크기).
    Span<const uint8> Rows() const noexcept {
        return rows_;
    }

    // index번째 원소의 값이다. 범위 밖이면 빈 범위다.
    Span<const uint8> Row(uint32 index) const noexcept;

    // Bool 잎의 값이 모두 0이나 1인지 본다(아니면 CorruptData). Open은 값을 읽지 않으므로 값을
    // 그대로 옮기거나 지나가는 쪽이 부른다. Bool 잎이 없으면 바로 끝난다.
    Result<void> CheckBools() const noexcept;

    // index번째 원소를 태그형 Record 하나로 펼쳐 out 뒤에 쓴다. 같은 구성으로 저장한 RecordList
    // 항목과 같은 byte다. 범위 밖 index는 InvalidArgument, 한도 초과는 CapacityExceeded다.
    // 실패하면 out의 내용은 정해지지 않는다.
    //
    // 사용 예(원소마다 같은 writer를 다시 쓴다):
    //   writer.Clear();
    //   if (auto written = packed.WriteItemRecord(index, writer); !written) {
    //       return written;
    //   }
    Result<void> WriteItemRecord(uint32 index, ArchiveWriter& out,
                                 RecordLimits limits = {}) const noexcept;

private:
    explicit PackedRecordsReader(Allocator& allocator) noexcept : layout_(allocator) {
    }

    PackedRecordLayout layout_;
    Span<const uint8> rows_;
    uint32 count_ = 0;
};

} // namespace rocks
