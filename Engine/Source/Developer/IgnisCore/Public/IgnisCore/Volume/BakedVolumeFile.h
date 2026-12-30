#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <IgnisCore/Volume/BakedVolume.h>

// 볼륨 파일(final/volume.rigv)이다(Docs/Design/Ignis 14.18.7절). worker가 만들고 게시가 읽는다.
//
//   헤더(160 byte, little-endian): 매직 "RIGV", 형식 판 u32, BakeScene revision 32 byte, 후처리 판
//     u32, 볼륨 단위 해시를 이은 해시 32 byte, 첫 표본점의 world 격자 번호 i64 × 3, 표본 간격 f64,
//     색인 칸 수 i32 × 3, 하늘 층이 있는지 u32, 벽돌 수 u32, 무효 표본·묻힌 벽돌·거둔 벽돌 수 u32 ×
//     3, 예약 u32, 본문 크기·압축 크기 u64 × 2
//   본문(zstd): 벽돌마다 단계 u32·색인 칸 i32 × 3·Level u32, 층 byte(ambient 4, SH 여섯 층 4씩,
//     하늘 층이 있으면 4, directional 가림 1 — 층마다 5³ texel, 채널은 r, g, b, a 순서)
//   끝: 압축 크기를 뺀 헤더와 압축 전 본문의 해시 32 byte
namespace rocks::ignis {

inline constexpr uint8 BakedVolumeFileMagic[4] = {'R', 'I', 'G', 'V'};
inline constexpr uint32 BakedVolumeFileFormatVersion = 1;

// 파일의 가장 작은 크기다. 파일 끝의 이만큼만 읽어도 해시를 얻는다(ReadBakeUnitFileHash).
inline constexpr usize BakedVolumeFileMinBytes = 192;

// baked를 파일 byte로 out에 쓰고 파일 끝의 해시를 돌려준다.
//
// 실패: InvalidArgument(벽돌의 자리나 순서, 배열 크기가 규칙과 다름), OutOfMemory. 실패하면 out은
// 그대로다.
ROCKS_IGNISCORE_API Result<ContentHash> WriteBakedVolumeFile(const BakedVolume& baked,
                                                             Array<uint8>& out) noexcept;

// 벽돌 brickCount개를 담은 파일이 가질 수 있는 가장 큰 크기다.
ROCKS_IGNISCORE_API uint64 MaxBakedVolumeFileBytes(uint32 brickCount) noexcept;

// 헤더의 조건만 읽는다. 본문은 풀지 않는다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData.
ROCKS_IGNISCORE_API Result<BakedVolumeKey> ReadBakedVolumeKey(Span<const uint8> bytes) noexcept;

// 읽은 파일이다.
struct BakedVolumeFile {
    explicit BakedVolumeFile(Allocator& allocator) noexcept : baked(allocator) {
    }

    BakedVolume baked;
    // 파일 끝의 해시다. 결과 checksum의 입력이다.
    ContentHash hash;
};

// 파일 전체를 읽고 해시와 값 범위를 검사한다. 읽은 벽돌은 색인 안에 있고 자리가 단계에 맞으며
// 순서대로이고, 가장 거친 벽돌이 모두 있다. 벽돌이 maxBricks보다 많으면 손상이다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakedVolumeFile>
ReadBakedVolumeFile(Span<const uint8> bytes, uint32 maxBricks, Allocator& allocator) noexcept;

} // namespace rocks::ignis
