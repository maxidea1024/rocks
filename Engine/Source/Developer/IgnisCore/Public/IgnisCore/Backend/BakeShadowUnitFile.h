#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeShadowUnitData.h>
#include <IgnisCore/Backend/BakeUnitFileHeader.h>

// 정적 그림자 단위의 파일이다(Docs/Design/Ignis 14.11.4·14.11.9절). 겉은 라이트맵 단위와
// 같고(BakeUnitFile.h) 본문만 다르다.
//
//   본문: 광원 수 u32, 광원마다 (번호, 채널, 상태) u32 × 3, 쓰는 채널 bit u32, 쓰는 채널마다 texel
//   값
//     f32 배열(채널 번호 순서)
namespace rocks::ignis {

// 읽은 파일이다.
struct BakeShadowUnitFile {
    explicit BakeShadowUnitFile(Allocator& allocator) noexcept : data(allocator) {
    }

    BakeUnitFileHeader header;
    BakeShadowUnitData data;
    // 파일 끝의 해시다. 결과 checksum의 입력이다.
    ContentHash hash;
};

// data를 파일 byte로 out에 쓰고 파일 끝의 해시를 돌려준다. header의 unit은 data와 같아야 한다.
//
// 실패: InvalidArgument(header가 data와 다름, 값의 수나 범위가 틀림, 광원이 번호 순서가 아님),
// OutOfMemory. 실패하면 out은 그대로다.
ROCKS_IGNISCORE_API Result<ContentHash> WriteBakeShadowUnitFile(const BakeUnitFileHeader& header,
                                                                const BakeShadowUnitData& data,
                                                                Array<uint8>& out) noexcept;

// 파일 전체를 읽고 해시와 값 범위를 검사한다. lightCount는 장면의 광원 수이고, 그보다 큰 광원
// 번호는 손상이다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakeShadowUnitFile>
ReadBakeShadowUnitFile(Span<const uint8> bytes, uint32 lightCount, Allocator& allocator) noexcept;

} // namespace rocks::ignis
