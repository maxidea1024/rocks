#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeDepthMapUnitData.h>
#include <IgnisCore/Backend/BakeUnitFileHeader.h>

// 정적 그림자 깊이 맵 단위의 파일이다(Docs/Design/Ignis 14.11.4·14.11.10절). 겉은 라이트맵 단위와
// 같고(BakeUnitFile.h) 본문만 다르다.
//
//   본문: 행렬 f64 × 16(행 우선), 칸마다의 깊이 half float
namespace rocks::ignis {

// 읽은 파일이다.
struct BakeDepthMapUnitFile {
    explicit BakeDepthMapUnitFile(Allocator& allocator) noexcept : data(allocator) {
    }

    BakeUnitFileHeader header;
    BakeDepthMapUnitData data;
    // 파일 끝의 해시다. 결과 checksum의 입력이다.
    ContentHash hash;
};

// data를 파일 byte로 out에 쓰고 파일 끝의 해시를 돌려준다. header의 unit은 data와 같아야 한다.
//
// 실패: InvalidArgument(header가 data와 다름, 값의 수나 범위가 틀림), OutOfMemory. 실패하면 out은
// 그대로다.
ROCKS_IGNISCORE_API Result<ContentHash> WriteBakeDepthMapUnitFile(const BakeUnitFileHeader& header,
                                                                  const BakeDepthMapUnitData& data,
                                                                  Array<uint8>& out) noexcept;

// 파일 전체를 읽고 해시와 값 범위를 검사한다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakeDepthMapUnitFile>
ReadBakeDepthMapUnitFile(Span<const uint8> bytes, Allocator& allocator) noexcept;

} // namespace rocks::ignis
