#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Lightmap/LightmapTexelMark.h>

// 할당 하나의 texel 상태 파일(.texels)이다(Docs/Design/Ignis 14.19.6절). worker가 할당 파일(.rigl)
// 옆에 쓰고 게시가 읽는다. 결과의 checksum에는 들지 않는다. 할당 파일의 해시를 적어 두므로, 다른
// 굽기가 남긴 파일을 이번 것으로 읽지 않는다.
//
//   헤더(64 byte, little-endian): 매직 "RIGM", 형식 판 u32, 할당 파일의 해시 32 byte, 폭·높이
//     u32 × 2, 본문 크기·압축 크기 u64 × 2
//   본문(zstd): texel마다 LightmapTexelMark u8
//   끝: 압축 크기를 뺀 헤더와 압축 전 본문의 해시 32 byte
namespace rocks::ignis {

inline constexpr uint8 LightmapTexelMarkFileMagic[4] = {'R', 'I', 'G', 'M'};
inline constexpr uint32 LightmapTexelMarkFileFormatVersion = 1;

// 어느 할당의 상태인지다.
struct LightmapTexelMarkKey {
    // WriteBakedAllocationFile이 돌려준 해시다.
    ContentHash allocation;
    uint32 width = 0;
    uint32 height = 0;
};

// marks를 파일 byte로 out에 쓴다.
//
// 실패: InvalidArgument(크기가 폭 × 높이와 다르거나 모르는 상태가 있음), OutOfMemory. 실패하면
// out은 그대로다.
ROCKS_IGNISCORE_API Result<void> WriteLightmapTexelMarkFile(const LightmapTexelMarkKey& key,
                                                            Span<const uint8> marks,
                                                            Array<uint8>& out) noexcept;

// width × height 할당의 파일이 가질 수 있는 가장 큰 크기다.
ROCKS_IGNISCORE_API uint64 MaxLightmapTexelMarkFileBytes(uint32 width, uint32 height) noexcept;

// key의 상태를 out에 담는다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData(상했거나 다른 할당의 파일), OutOfMemory.
ROCKS_IGNISCORE_API Result<void> ReadLightmapTexelMarkFile(Span<const uint8> bytes,
                                                           const LightmapTexelMarkKey& key,
                                                           Array<uint8>& out) noexcept;

} // namespace rocks::ignis
