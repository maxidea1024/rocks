#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <IgnisCore/Backend/BakeAllocationResult.h>
#include <IgnisCore/Backend/BakeBackendKind.h>

// 굽기가 끝났음을 알리는 파일(result.rigr)이다(Docs/Design/Ignis 14.10.12절). worker가 모든 단위
// 파일과 할당 파일, 볼륨 파일을 쓴 뒤 마지막에 쓴다. 부모는 이 파일이 있고 checksum이 그 파일들과
// 맞을 때만 성공으로 본다.
//
//   매직 "RIGR", 형식 판 u32, BakeScene revision 32 byte, 단위 수 u32, checksum 32 byte, 장치
//   u32(BakeBackendKind), 그 판 u32, denoiser 신원의 byte 수 u32와 글자, 볼륨의 표본 수
//   u64 × 3(BakeSampleTotals), 볼륨 파일이 있는지 u32와 그 해시 32 byte(없으면 0), 할당 수 u32,
//   할당마다 u64 × 3(BakeSampleTotals)과 u32 × 3(texel 수와 층), 앞 byte 전부의 해시 32 byte
namespace rocks::ignis {

inline constexpr uint8 BakeResultFileMagic[4] = {'R', 'I', 'G', 'R'};
inline constexpr uint32 BakeResultFileFormatVersion = 5;
// denoiser 신원의 글자 수 상한이다.
inline constexpr usize BakeMaxDenoiserIdentityBytes = 256;

struct BakeResultFile {
    explicit BakeResultFile(Allocator& allocator) noexcept
        : denoiser(allocator), allocations(allocator) {
    }

    ContentHash sceneRevision;
    uint32 unitCount = 0;
    // 단위 파일과 할당 파일의 해시를 번호 순서로 잇고 볼륨 파일의 해시를 더한 것의
    // 해시다(HashBakeResult).
    ContentHash checksum;
    // 계산한 장치와 그 판이다. 게시가 denoiser의 신원과 함께 자료에 적는다.
    BakeBackendKind backend = BakeBackendKind::Cpu;
    uint32 backendVersion = 0;
    // 쓴 denoiser의 신원이다.
    String denoiser;
    // 볼륨 단위 전체의 표본 수다. 반구마다 따로 센다.
    BakeSampleTotals volumeSamples;
    // 볼륨 파일(final/volume.rigv)의 해시다. 볼륨이 없으면 비어 있다.
    Optional<ContentHash> volume;
    // BakeScene::allocations마다의 통계다. 할당 파일도 이만큼 있다.
    Array<BakeAllocationResult> allocations;
};

// 단위 수와, 단위 번호 순서의 해시를 이은 것의 해시다. 할당 파일이 어느 단위에서 나왔는지 적는 데
// 쓴다.
ROCKS_IGNISCORE_API ContentHash HashBakeUnits(Span<const ContentHash> units) noexcept;

// 단위 수, 단위 파일의 해시, 할당 파일의 해시(각각 번호 순서), 있으면 볼륨 파일의 해시를 이어 결과
// checksum을 만든다.
ROCKS_IGNISCORE_API ContentHash HashBakeResult(Span<const ContentHash> units,
                                               Span<const ContentHash> allocations,
                                               const Optional<ContentHash>& volume) noexcept;

// 파일 byte를 out에 쓴다. 실패: OutOfMemory, CapacityExceeded(할당 수가 uint32를 넘거나 신원이 너무
// 긺). 실패하면 out은 그대로다.
ROCKS_IGNISCORE_API Result<void> WriteBakeResultFile(const BakeResultFile& result,
                                                     Array<uint8>& out) noexcept;

// 실패: Unsupported(형식 판이 다름), CorruptData, OutOfMemory.
ROCKS_IGNISCORE_API Result<BakeResultFile> ReadBakeResultFile(Span<const uint8> bytes,
                                                              Allocator& allocator) noexcept;

} // namespace rocks::ignis
