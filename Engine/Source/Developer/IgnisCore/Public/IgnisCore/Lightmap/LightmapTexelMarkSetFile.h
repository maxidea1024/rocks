#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSet.h>

// 자료 하나의 texel 상태 파일(texels.rign)이다(Docs/Design/Ignis 14.19.6절). 게시가 쓰고 편집기의
// 보기 모드가 읽는다. 구운 컴퓨터에만 있다.
//
//   헤더(48 byte, little-endian): 매직 "RIGN", 형식 판 u32, 자료의 publishId 16 byte, atlas 수·
//     물체 수 u32 × 2, 본문 크기·압축 크기 u64 × 2
//   본문(zstd): atlas마다 텍스처 id 16 byte와 폭·높이 u32 × 2, 물체마다 키 u64 × 2와 lod·texel 수
//     u32 × 4, atlas마다 상태 u8 × 폭 × 높이
//   끝: 압축 크기를 뺀 헤더와 압축 전 본문의 해시 32 byte
namespace rocks::ignis {

inline constexpr StringView LightmapTexelMarkSetFileName = "texels.rign";
inline constexpr uint8 LightmapTexelMarkSetFileMagic[4] = {'R', 'I', 'G', 'N'};
inline constexpr uint32 LightmapTexelMarkSetFileFormatVersion = 1;

// set을 파일 byte로 out에 쓴다.
//
// 실패: InvalidArgument(atlas의 크기와 상태 수가 다르거나, 모르는 상태가 있거나, 물체의 순서가
// 어긋남), OutOfMemory. 실패하면 out은 그대로다.
ROCKS_IGNISCORE_API Result<void> WriteLightmapTexelMarkSetFile(const LightmapTexelMarkSet& set,
                                                               Array<uint8>& out) noexcept;

// 파일 전체를 읽고 검사한다. 어느 자료의 것인지는 부른 쪽이 publishId와 텍스처 id로 본다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<LightmapTexelMarkSet>
ReadLightmapTexelMarkSetFile(Span<const uint8> bytes, Allocator& allocator) noexcept;

} // namespace rocks::ignis
