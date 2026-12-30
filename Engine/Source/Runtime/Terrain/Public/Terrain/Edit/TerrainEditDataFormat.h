#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataHeader.h>
#include <Terrain/Edit/TerrainEditDataOwner.h>

namespace rocks {

// component 편집 소스의 byte 형식이다(Docs/Design/Terrain 2.3절 "byte 형식(판 8)"). 레벨 패키지의
// component별 bulk(TNR13)에 이 byte를 둔다. 모두 little-endian이고 마커 "TNED"·판 번호로 시작한다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = TerrainEditDataFormat::TryWrite(editData, bytes); !written) { ... }
//   auto read = TerrainEditDataFormat::TryRead(bytes.View());
//   // read.Value()는 editData와 같은 값이다.
struct ROCKS_TERRAIN_API TerrainEditDataFormat {
    // 이 코드가 쓰는 판이다. 읽기는 이 판까지다.
    static constexpr uint16 Version = 8;

    // data를 output 끝에 덧붙인다(output을 비우지 않는다). pending은 data 밖에서 아는 남은
    // 병합(예약 테이블)이고 data.merged.pending과 합쳐 적는다. owner는 이 byte의 주인이다(모르면
    // 빈 값). 실패: data.Validate()의 오류
    // (InvalidArgument·OutOfMemory)와 uint32를 넘는 항목 수 Overflow는 쓰기 전에 내므로 output이
    // 그대로다. 쓰는 중 할당 실패는 OutOfMemory이고 output은 실패 전까지 쓴 byte를 가질 수 있다.
    static Result<void> TryWrite(const TerrainComponentEditData& data, Array<uint8>& output,
                                 TerrainMergeKind pending = TerrainMergeKind::None,
                                 const TerrainEditDataOwner& owner = {}) noexcept;

    // bytes 전체를 편집 소스 하나로 읽는다. 실패: 마커 다름·잘림·남는 byte·알 수 없는 남은
    // 병합 마커·알 수 없는 마커 bit·허용 밖 component 크기·겹치거나 null인 GUID·layerInfo(layer
    // 안·병합 결과 안)·차례가 어긋나거나 빈 패치 행과 brush 결과 행은 CorruptData, 이 코드보다 새
    // 판은 Unsupported, 할당 실패는 OutOfMemory. 안의 grass map이나 충돌 map만 읽을 수 없거나
    // 크기가 다르면 둘 다 없음으로 읽고 Warning을 남긴다(다시 만든다). 앞의 주인은
    // 버린다(TryReadHeader).
    static Result<TerrainComponentEditData> TryRead(Span<const uint8> bytes) noexcept;

    // 앞부분만 읽는다. 레벨의 많은 행 가운데 필요한 것을 고를 때 쓴다: 나머지 byte는
    // 보지 않으므로 bytes는 앞의 HeaderBytes만 있어도 된다. 판 7보다 앞선 byte는 빈 주인이다.
    // 실패: 마커 다름·잘림·허용 밖 값은 CorruptData, 이 코드보다 새 판은 Unsupported.
    //
    // 사용 예:
    //   auto header = TerrainEditDataFormat::TryReadHeader(row);
    //   if (header && header.Value().owner.terrainGuid == terrain) { ... }
    static Result<TerrainEditDataHeader> TryReadHeader(Span<const uint8> bytes) noexcept;

    // 이 코드가 쓰는 판의 앞부분 byte 수다.
    static constexpr usize HeaderBytes = 36;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
