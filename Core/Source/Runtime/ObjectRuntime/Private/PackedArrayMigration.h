#pragma once

#include <Object/PackedArrayFieldCodec.h>

namespace rocks::detail {

// 구성에서 중첩 struct 노드의 wire tag다.
inline constexpr uint32 PackedStructWire = static_cast<uint32>(WireType::Record);

// 구성에 지금보다 버전이 낮은 struct가 있어 이관해야 하는지다. 읽지 않는 열(모르는 필드·Transient·
// 형이 바뀐 필드·이 데이터에 없어야 하거나 건너뛰는 멤버) 아래는 보지 않는다. 지금 위치는 배열
// 필드여야 한다.
bool NeedsPackedMigration(StructView view, const PackedRecordLayout& layout,
                          FieldDecodeContext& context) noexcept;

// 원소를 하나씩 태그형 Record로 펼쳐 바깥 struct부터 이관하고, 결과를 지금 버전의 필드 값 하나로
// 다시 모아 문맥에 보관한다(1단계). 결과의 구성이 모두 같고 숫자 잎뿐이면 묶음, 아니면
// RecordList다. 2단계는 같은 순서의 보관본을 꺼낸다. 반환은 필드 하나짜리 Record다.
Result<Span<const uint8>> MigratePackedArray(StructView view, const PackedRecordsReader& reader,
                                             FieldDecodeContext& context) noexcept;

} // namespace rocks::detail
