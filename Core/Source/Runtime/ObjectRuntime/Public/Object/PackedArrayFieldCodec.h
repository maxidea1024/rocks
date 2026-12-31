#pragma once

#include <Object/StructFieldCodec.h>
#include <Serialization/PackedRecordsReader.h>

// 묶음 배열(WireType::PackedRecords) 읽기의 타입 무관 본문이다(Docs/Design/
// PackedStructArray.ko.md 4.2–4.4절). struct 원소 배열 codec(Object/ArrayFieldCodec.h)만 부른다.
namespace rocks::detail {

// 값을 채울 배열 하나다. 검증만 할 때는 쓰지 않는다.
struct PackedArrayTarget {
    void* array = nullptr;
    // 배열을 비우고 기본 생성한 원소 count개로 채운다.
    Result<void> (*resize)(void* array, ConstructionContext* construction, ObjectHandle owner,
                           usize count) noexcept = nullptr;
    // index번째 원소의 주소다.
    void* (*element)(void* array, usize index) noexcept = nullptr;
    // 원소가 한 덩어리로 붙어 있는지다(StructRefArray는 원소마다 블록이 따로다).
    bool contiguous = false;
};

// 연 묶음 배열이다. migrated가 비어 있지 않으면 구성에 옛 버전 struct가 있어 이관했다는 뜻이고,
// 그때 읽을 값은 migrated(필드 하나짜리 Record — 원소 struct의 ID와 지금 버전) 안의 필드다.
struct OpenedPackedArray {
    PackedRecordsReader reader;
    Span<const uint8> migrated;
};

// 지금 위치(struct 원소 배열 필드)의 묶음 값을 열고, 옛 버전 struct가 있으면 이관한다. 두 단계가
// 같은 판정을 하며 2단계는 1단계의 보관본을 꺼낸다. 원소 struct ID가 다르면 TypeMismatch다.
ROCKS_OBJECTRUNTIME_API Result<OpenedPackedArray>
OpenPackedArray(const FieldView& field, FieldDecodeContext& context) noexcept;

// 연 묶음을 지금 스키마로 해석한다. target이 없으면 검증만, 있고 construction이 없으면 관찰, 둘 다
// 있으면 적용이다(배열 codec의 세 방식). 이관이 필요한 묶음은 받지 않는다(InvalidArgument).
// 원소 메모리와 원소 수의 2단계 몫까지 청구한다. elementBytes는 원소 하나의 메모리 byte다.
//
// 사용 예:
//   auto opened = OpenPackedArray(field, context);
//   if (!opened) {
//       return Result<void>::Failure(opened.Error());
//   }
//
//   if (opened.Value().migrated.IsEmpty()) {
//       return DecodePackedArray(construction, owner, &target, sizeof(S), opened.Value().reader,
//                                context);
//   }
ROCKS_OBJECTRUNTIME_API Result<void>
DecodePackedArray(ConstructionContext* construction, ObjectHandle owner,
                  const PackedArrayTarget* target, usize elementBytes,
                  const PackedRecordsReader& reader, FieldDecodeContext& context) noexcept;

} // namespace rocks::detail
