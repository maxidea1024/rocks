#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeSampleTotals.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Backend/BakeUnitFileHeader.h>
#include <IgnisCore/Estimate/BakeTexelAccumulator.h>

// 작업 단위 하나의 누적 값 파일(.rigu)이다(Docs/Design/Ignis 14.10.12절).
//
//   헤더(152 byte, little-endian): 매직 "RIGU", 형식 판 u32, BakeScene revision 32 byte, 백엔드
//     종류·판 u32 × 2, 단위 종류·번호·할당 번호·광원 번호 u32 × 4, texel 사각형 u32 × 4, 첫
//     벽돌·벽돌 수 u32 × 2, 반구 수·목표 표본 수 u32 × 2, 벽돌 나무의 해시 32 byte, 넘친 광선
//     수·본문 크기·본문 압축 크기 u64 × 3
//   본문: BakeTexelAccumulator 배열(값마다 little-endian)의 zstd frame
//     (다른 종류의 본문은 BakeShadowUnitFile.h·BakeDepthMapUnitFile.h·BakeVolumeUnitFile.h)
//   끝: 압축 크기를 뺀 헤더와 압축 전 본문의 해시 32 byte
//
// 해시는 압축 전 byte로 구해 zstd 판과 관계없다.
namespace rocks::ignis {

inline constexpr uint8 BakeUnitFileMagic[4] = {'R', 'I', 'G', 'U'};
// 다른 판은 읽지 않고 다시 계산한다.
inline constexpr uint32 BakeUnitFileFormatVersion = 3;
// 정적 그림자 단위의 한 변(texel) 상한이다. 라이트맵 해상도의 상한과 같다.
inline constexpr uint32 BakeMaxShadowResolution = 4096;

// 읽은 라이트맵 단위 파일이다.
struct BakeUnitFile {
    explicit BakeUnitFile(Allocator& allocator) noexcept : texels(allocator) {
    }

    BakeUnitFileHeader header;
    BakeSampleTotals totals;
    // texel × 반구의 누적 값이다. 순서는 BakeUnitData::texels와 같다.
    Array<BakeTexelAccumulator> texels;
    // 파일 끝의 해시다. 결과 checksum의 입력이다.
    ContentHash hash;
};

// 단위 자료의 표본 수를 더한다.
ROCKS_IGNISCORE_API BakeSampleTotals SumBakeSamples(const BakeUnitData& data) noexcept;

// data를 파일 byte로 out에 쓰고 파일 끝의 해시를 돌려준다. header의 unit·hemispheres는 data와
// 같아야 한다.
//
// 예:
//   Array<uint8> bytes(allocator);
//   auto hash = WriteBakeUnitFile(header, data, bytes);
//
// 실패: InvalidArgument(header가 data와 다름, 다 쌓지 않은 texel이 있음), OutOfMemory. 실패하면
// out은 그대로다.
ROCKS_IGNISCORE_API Result<ContentHash> WriteBakeUnitFile(const BakeUnitFileHeader& header,
                                                          const BakeUnitData& data,
                                                          Array<uint8>& out) noexcept;

// 헤더만 읽는다. 본문은 풀지 않는다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData.
ROCKS_IGNISCORE_API Result<BakeUnitFileHeader>
ReadBakeUnitFileHeader(Span<const uint8> bytes) noexcept;

// 단위 파일의 가장 작은 크기다(헤더와 해시). 파일 끝의 이만큼만 읽어도 해시를 얻는다.
inline constexpr usize BakeUnitFileMinBytes = 184;

// 파일 끝에 적힌 해시만 읽는다. bytes는 파일 전체이거나 파일 끝의 BakeUnitFileMinBytes 이상이다.
// 내용과 맞는지는 보지 않는다.
//
// 실패: CorruptData(BakeUnitFileMinBytes보다 작음).
ROCKS_IGNISCORE_API Result<ContentHash> ReadBakeUnitFileHash(Span<const uint8> bytes) noexcept;

// header의 단위를 담은 파일이 가질 수 있는 가장 큰 크기다. lightCount는 장면의 광원 수다. 이보다 큰
// 파일은 읽지 않고 손상으로 본다.
ROCKS_IGNISCORE_API uint64 MaxBakeUnitFileBytes(const BakeUnitFileHeader& header,
                                                uint32 lightCount) noexcept;

// 파일 전체를 읽고 해시와 값 범위를 검사한다. bytes는 호출 동안만 읽는다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakeUnitFile> ReadBakeUnitFile(Span<const uint8> bytes,
                                                          Allocator& allocator) noexcept;

} // namespace rocks::ignis
