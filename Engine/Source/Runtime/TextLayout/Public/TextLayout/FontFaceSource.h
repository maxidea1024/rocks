#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 글꼴 원본을 필요할 때 읽는 소스다(Docs/Design/Font 13.4절). 구현은 에셋을 아는 모듈과 시험이
// 하고, FontFaceData가 지연(전체를 한 번)이나 스트림(범위마다)으로 읽는다.
namespace rocks::text {

// 원본 안의 byte 범위다.
struct FontByteRange {
    uint64 offset = 0;
    uint64 size = 0;
};

// 만든 스레드에서만 부른다. 소유한 FontFaceData가 다 읽었거나 닫힐 때 Close를 부르고 부순다.
//
// 구현 예(메모리에 든 원본):
//   class MemorySource final : public text::FontFaceSource {
//       uint64 Bytes() const noexcept override { return bytes_.Size(); }
//       text::FontByteRange Block(uint64) const noexcept override { return {0, bytes_.Size()}; }
//       Result<void> Read(uint64 offset, Span<uint8> destination) noexcept override { … }
//       void Close() noexcept override {}
//   };
class ROCKS_TEXTLAYOUT_API FontFaceSource {
public:
    virtual ~FontFaceSource() = default;

    // 원본 byte 수다. 소스가 사는 동안 바뀌지 않는다.
    virtual uint64 Bytes() const noexcept = 0;

    // offset(Bytes()보다 작다)을 담은, 한 번에 읽기 좋은 범위다. 예: 해시 블록 단위로 검증하는
    // 파일이면 그 블록이다. 원본 안에 있어야 하고 offset을 담아야 한다. 같은 블록 안의 offset은
    // 모두 같은 범위를 준다.
    virtual FontByteRange Block(uint64 offset) const noexcept = 0;

    // [offset, offset + destination.Size())를 채우고 돌아온다(동기). 범위는 늘 원본 안이다.
    // 실패하면 destination의 내용은 정해지지 않는다. OutOfMemory·Cancelled·ShuttingDown은 다음에
    // 다시 읽고, 그 밖의 오류는 이 원본을 더 읽지 않는다(IsRetryableFontError). 닫은 뒤는
    // ShuttingDown이다.
    virtual Result<void> Read(uint64 offset, Span<uint8> destination) noexcept = 0;

    // 진행 중인 읽기를 끝내고 파일 손잡이를 놓는다. 여러 번 불러도 된다.
    virtual void Close() noexcept = 0;
};

} // namespace rocks::text
