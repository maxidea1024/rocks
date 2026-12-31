#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Preview/BakePreviewTile.h>
#include <IgnisCore/Scene/BakeAllocation.h>

// 미리보기 tile의 묶음 파일(preview/<번호>.tiles)이다(Docs/Design/Ignis 14.20.5절). worker가 쓰고
// 굽기 세션이 읽은 뒤 지운다.
//
//   헤더(48 byte, little-endian): 매직 "RIGP", 형식 판 u32, BakeScene revision 32 byte, 번호 u32,
//     tile 수 u32
//   tile마다: 할당 번호, x, y, 폭, 높이, 표본 수, 하늘 가림이 있는지(모두 u32), 계수 0과 계수 1
//     (texel마다 half × 4), 하늘 가림(texel마다 RGBA8)
//   끝: 앞의 모든 byte의 해시 32 byte
//
// 곧 지우는 파일이라 압축하지 않는다.
namespace rocks::ignis {

inline constexpr uint8 BakePreviewFileMagic[4] = {'R', 'I', 'G', 'P'};
inline constexpr uint32 BakePreviewFileFormatVersion = 1;

// 묶음 하나의 tile 수 상한이다.
inline constexpr uint32 MaxBakePreviewTiles = 256;

struct BakePreviewFile {
    explicit BakePreviewFile(Allocator& allocator) noexcept : tiles(allocator) {
    }

    ContentHash sceneRevision;
    // 파일 이름의 번호다. 1부터 하나씩 는다.
    uint32 number = 0;
    Array<BakePreviewTile> tiles;
};

// file을 파일 byte로 out에 쓴다.
//
// 실패: InvalidArgument(tile 수나 크기, 배열 크기가 규칙과 다름), OutOfMemory. 실패하면 out은
// 그대로다.
ROCKS_IGNISCORE_API Result<void> WriteBakePreviewFile(const BakePreviewFile& file,
                                                      Array<uint8>& out) noexcept;

// 파일이 가질 수 있는 가장 큰 크기다.
ROCKS_IGNISCORE_API uint64 MaxBakePreviewFileBytes() noexcept;

// 파일 전체를 읽고 해시와 범위를 검사한다. 읽은 tile은 저마다 자기 할당 안에 있다.
//
// 인자:
// - sceneRevision: 굽는 장면의 것이다. 다른 장면의 파일이면 CorruptData다.
// - allocations: BakeScene::allocations다.
//
// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakePreviewFile>
ReadBakePreviewFile(Span<const uint8> bytes, const ContentHash& sceneRevision,
                    Span<const BakeAllocation> allocations, Allocator& allocator) noexcept;

} // namespace rocks::ignis
