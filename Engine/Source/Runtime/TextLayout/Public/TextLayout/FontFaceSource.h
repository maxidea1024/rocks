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

// BeginRead로 부탁한 읽기 하나가 끝났다는 알림이다. error는 None이거나 Read와 같은 오류다. 아무
// 스레드에서나 온다. 이것이 돌아오기 전에 소스와 destination이 없어질 수 있으므로, 부른 소스는 그
// 뒤에 그 읽기의 것을 만지지 않는다.
using FontReadDone = void (*)(void* context, ErrorCode error) noexcept;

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
    // ShuttingDown이다. NotReady는 주지 않는다(FontFaceCache가 비동기로 읽는 중이라는 뜻으로 쓴다)
    // — 주면 InvalidArgument로 바꿔 더 읽지 않는다.
    virtual Result<void> Read(uint64 offset, Span<uint8> destination) noexcept = 0;

    // Read와 같은 범위를 기다리지 않고 읽는다. 성공하면 done(context, 결과)을 정확히 한 번 부른다
    // (이 함수 안에서 불러도 된다). destination은 그때까지 살아 있다. 실패하면 done을 부르지 않고,
    // 오류의 뜻은 Read와 같다. 여러 읽기를 한꺼번에 부탁할 수 있다. 기본 구현은 Read로 읽고 바로
    // done을 부른다(메모리에서 읽는 소스).
    virtual Result<void> BeginRead(uint64 offset, Span<uint8> destination, FontReadDone done,
                                   void* context) noexcept;

    // 파일 손잡이를 놓고 진행 중인 읽기의 취소를 부탁한다. 취소한 읽기의 done도 온다 — 부른 쪽은
    // done을 모두 받은 뒤에 소스를 부순다. 여러 번 불러도 된다.
    virtual void Close() noexcept = 0;
};

} // namespace rocks::text
