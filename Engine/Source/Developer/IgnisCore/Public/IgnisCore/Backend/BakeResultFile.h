#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeSampleTotals.h>

// 굽기가 끝났음을 알리는 파일(result.rigr)이다(Docs/Design/Ignis 14.10.12절). worker가 모든 단위
// 파일을 쓴 뒤 마지막에 쓴다. 부모는 이 파일이 있고 checksum이 단위 파일과 맞을 때만 성공으로 본다.
//
//   매직 "RIGR", 형식 판 u32, BakeScene revision 32 byte, 단위 수 u32, checksum 32 byte, 할당 수
//   u32, 할당마다 u64 × 3(BakeSampleTotals), 앞 byte 전부의 해시 32 byte
namespace rocks::ignis {

inline constexpr uint8 BakeResultFileMagic[4] = {'R', 'I', 'G', 'R'};
inline constexpr uint32 BakeResultFileFormatVersion = 1;

struct BakeResultFile {
    explicit BakeResultFile(Allocator& allocator) noexcept : allocations(allocator) {
    }

    ContentHash sceneRevision;
    uint32 unitCount = 0;
    // 단위 파일의 해시를 번호 순서로 이은 것의 해시다(HashBakeUnits).
    ContentHash checksum;
    // BakeScene::allocations마다의 표본 수다.
    Array<BakeSampleTotals> allocations;
};

// 단위 번호 순서의 해시에서 결과 checksum을 만든다.
ROCKS_IGNISCORE_API ContentHash HashBakeUnits(Span<const ContentHash> units) noexcept;

// 파일 byte를 out에 쓴다. 실패: OutOfMemory, CapacityExceeded(할당 수가 uint32를 넘음). 실패하면
// out은 그대로다.
ROCKS_IGNISCORE_API Result<void> WriteBakeResultFile(const BakeResultFile& result,
                                                     Array<uint8>& out) noexcept;

// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakeResultFile> ReadBakeResultFile(Span<const uint8> bytes,
                                                              Allocator& allocator) noexcept;

} // namespace rocks::ignis
