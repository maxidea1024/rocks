#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeSampleTotals.h>
#include <IgnisCore/Backend/BakeUnitFileHeader.h>
#include <IgnisCore/Backend/BakeVolumeUnitData.h>

// 볼륨 벽돌 단위의 파일이다(Docs/Design/Ignis 14.18.6절). 겉은 라이트맵 단위와 같고
// (BakeUnitFile.h) 본문만 다르다.
//
//   본문: 표본점마다 반구 둘(직접 계수 9 × RGB, 모음 계수 9 × RGB, 하늘 가림 f32 × 3, 표본·뒷면·
//   버린 수 u32 × 3)과 directional 가림을 물은 수·막히지 않은 수 u32 × 2
namespace rocks::ignis {

// 읽은 파일이다. 넘친 광선 수는 단위의 합만 남으므로 totals에만 있다.
struct BakeVolumeUnitFile {
    explicit BakeVolumeUnitFile(Allocator& allocator) noexcept : data(allocator) {
    }

    BakeUnitFileHeader header;
    BakeSampleTotals totals;
    BakeVolumeUnitData data;
    // 파일 끝의 해시다. 결과 checksum의 입력이다.
    ContentHash hash;
};

// data를 파일 byte로 out에 쓰고 파일 끝의 해시를 돌려준다. header의 unit은 data와 같아야 한다.
//
// 실패: InvalidArgument(header가 data와 다름, 다 쌓지 않은 점이 있음), OutOfMemory. 실패하면 out은
// 그대로다.
ROCKS_IGNISCORE_API Result<ContentHash> WriteBakeVolumeUnitFile(const BakeUnitFileHeader& header,
                                                                const BakeVolumeUnitData& data,
                                                                Array<uint8>& out) noexcept;

// 파일 전체를 읽고 해시와 값 범위를 검사한다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakeVolumeUnitFile>
ReadBakeVolumeUnitFile(Span<const uint8> bytes, Allocator& allocator) noexcept;

} // namespace rocks::ignis
