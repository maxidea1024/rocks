#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <IgnisCore/Lightmap/BakedAllocation.h>

// 할당 파일(.rigl)이다(Docs/Design/Ignis 14.15.2절). worker가 만들고 게시가 읽는다.
//
//   헤더(160 byte, little-endian): 매직 "RIGL", 형식 판 u32, BakeScene revision 32 byte, 후처리 판
//     u32, denoiser 신원의 해시 32 byte, 할당 번호·폭·높이 u32 × 3, 단위 해시를 이은 해시 32 byte,
//     층 bit·덮인 texel 수·무효 texel 수·관련 Static 광원 수·무관 광원 수 u32 × 5, 예약 u32,
//     본문 크기·압축 크기 u64 × 2
//   본문(zstd): scaleVectors[4]·addVectors[4]·invUniformPenumbraSize f32, 광원 번호 목록 둘 u32,
//     층이 있으면 덮음 byte, 있는 층의 texel(계수 0–3, 하늘 가림, 그림자 채널 0–3 순서)
//   끝: 압축 크기를 뺀 헤더와 압축 전 본문의 해시 32 byte
namespace rocks::ignis {

inline constexpr uint8 BakedAllocationFileMagic[4] = {'R', 'I', 'G', 'L'};
inline constexpr uint32 BakedAllocationFileFormatVersion = 1;

// 파일의 가장 작은 크기다. 파일 끝의 이만큼만 읽어도 해시를 얻는다(ReadBakeUnitFileHash).
inline constexpr usize BakedAllocationFileMinBytes = 192;

// baked를 파일 byte로 out에 쓰고 파일 끝의 해시를 돌려준다.
//
// 실패: InvalidArgument(배열 크기나 층, 광원 순서가 규칙과 다름), OutOfMemory. 실패하면 out은
// 그대로다.
ROCKS_IGNISCORE_API Result<ContentHash> WriteBakedAllocationFile(const BakedAllocation& baked,
                                                                 Array<uint8>& out) noexcept;

// width × height 할당을 담은 파일이 가질 수 있는 가장 큰 크기다. lightCount는 장면의 광원 수다.
ROCKS_IGNISCORE_API uint64 MaxBakedAllocationFileBytes(uint32 width, uint32 height,
                                                       uint32 lightCount) noexcept;

// 헤더의 조건만 읽는다. 본문은 풀지 않는다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData.
ROCKS_IGNISCORE_API Result<BakedAllocationKey>
ReadBakedAllocationKey(Span<const uint8> bytes) noexcept;

// 읽은 파일이다.
struct BakedAllocationFile {
    explicit BakedAllocationFile(Allocator& allocator) noexcept : baked(allocator) {
    }

    BakedAllocation baked;
    // 파일 끝의 해시다. 결과 checksum의 입력이다.
    ContentHash hash;
};

// 파일 전체를 읽고 해시와 값 범위를 검사한다. lightCount는 장면의 광원 수이고, 그보다 큰 광원
// 번호는 손상이다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakedAllocationFile>
ReadBakedAllocationFile(Span<const uint8> bytes, uint32 lightCount, Allocator& allocator) noexcept;

} // namespace rocks::ignis
