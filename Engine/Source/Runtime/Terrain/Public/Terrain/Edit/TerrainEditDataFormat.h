#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/Edit/TerrainComponentEditData.h>

namespace rocks {

// component 편집 원천의 byte 형식이다(Docs/Design/Terrain 2.3절 "byte 형식(판 1)"). 레벨 패키지의
// component별 bulk(TNR13)에 이 byte를 둔다. 모두 little-endian이고 표지 "TNED"·판 번호로 시작한다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = TerrainEditDataFormat::TryWrite(editData, bytes); !written) { ... }
//   auto read = TerrainEditDataFormat::TryRead(bytes.View());
//   // read.Value()는 editData와 같은 값이다.
struct ROCKS_TERRAIN_API TerrainEditDataFormat {
    // 이 코드가 쓰고 읽는 판이다.
    static constexpr uint16 Version = 1;

    // data를 output 끝에 덧붙인다(output을 비우지 않는다). 실패: data.Validate()가 실패하면
    // InvalidArgument(output은 그대로), 할당 실패는 OutOfMemory, 크기 넘침은 Overflow(output은 실패
    // 전까지 쓴 byte를 가질 수 있다).
    static Result<void> TryWrite(const TerrainComponentEditData& data,
                                 Array<uint8>& output) noexcept;

    // bytes 전체를 편집 원천 하나로 읽는다. 실패: 표지 다름·잘림·남는 byte·0이 아닌 예약 값·알 수
    // 없는 표지 bit·허용 밖 component 크기·겹치거나 null인 GUID·layerInfo는 CorruptData, 이
    // 코드보다 새 판은 Unsupported, 할당 실패는 OutOfMemory.
    static Result<TerrainComponentEditData> TryRead(Span<const uint8> bytes) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
