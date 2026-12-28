#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeUnitFileHeader.h>

// 작업 단위 파일의 겉(헤더·압축·해시)이다. 본문은 종류마다 다르다(BakeUnitFile·
// BakeShadowUnitFile·BakeDepthMapUnitFile·BakeVolumeUnitFile).
namespace rocks::ignis {

// 파일 헤더의 크기다.
inline constexpr usize BakeUnitFrameHeaderBytes = 152;

// 파일 앞의 헤더다. 압축 크기 말고는 모두 해시에 들어간다.
struct BakeUnitPreamble {
    BakeUnitFileHeader header;
    // 반투명 층이 넘친 광선 수다(라이트맵과 볼륨 단위만).
    uint64 overflowRays = 0;
    // 압축 전과 뒤의 본문 크기다. 쓸 때는 WriteBakeUnitFrame이 채운다.
    uint64 bodyBytes = 0;
    uint64 packedBytes = 0;
};

// 푼 본문이다.
struct BakeUnitBody {
    explicit BakeUnitBody(Allocator& allocator) noexcept : bytes(allocator) {
    }

    BakeUnitPreamble preamble;
    Array<uint8> bytes;
    ContentHash hash;
};

// 헤더의 값이 그 종류에서 나올 수 있는지다.
bool IsValidBakeUnitHeader(const BakeUnitFileHeader& header) noexcept;

// 실패: Unsupported(형식 판이 다름), CorruptData.
Result<BakeUnitPreamble> ReadBakeUnitPreamble(Span<const uint8> file) noexcept;

// 본문을 압축해 파일 byte를 out에 쓰고 해시를 돌려준다. 실패하면 out은 그대로다.
Result<ContentHash> WriteBakeUnitFrame(BakeUnitPreamble preamble, Span<const uint8> body,
                                       Array<uint8>& out) noexcept;

// 본문을 풀고 해시를 검사한다. kind가 다르거나 본문이 maxBodyBytes보다 크면 CorruptData다. 손상된
// 크기로 큰 메모리를 잡지 않게 한다.
//
// 실패: Unsupported, CorruptData, OutOfMemory.
Result<BakeUnitBody> ReadBakeUnitFrame(Span<const uint8> file, BakeWorkUnitKind kind,
                                       uint64 maxBodyBytes, Allocator& allocator) noexcept;

// 본문이 maxBodyBytes 이하인 파일의 최대 크기다.
uint64 MaxBakeUnitFrameBytes(uint64 maxBodyBytes) noexcept;

} // namespace rocks::ignis
