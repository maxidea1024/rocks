#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Plume/PlumeChannelLayout.h>

namespace rocks {

// 효과 채널 원소 묶음이다(Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md
// 12.14.5절 — UE FNiagaraDataChannelGameData의 변수별 byte 배열). 변수마다 열 하나이고 원소 수는
// 모든 열이 같다. 원소 byte는 layout의 게임 저장 성분 차례다.
//
// 사용 예:
//   PlumeChannelStore store(allocator, layout);
//   auto start = store.TryGrow(4);                  // 0으로 채운 원소 넷
//   double* x = reinterpret_cast<double*>(store.Element(slot, start.Value()));
//
// 수명: layout을 SharedPtr로 쥔다. 비우기(Clear)는 메모리를 놓지 않는다.
// 스레드: 한 스레드에서만 쓴다.
class ROCKS_PLUME_API PlumeChannelStore {
public:
    PlumeChannelStore(Allocator& allocator, SharedPtr<const PlumeChannelLayout> layout) noexcept;

    PlumeChannelStore(PlumeChannelStore&&) noexcept = default;
    PlumeChannelStore& operator=(PlumeChannelStore&&) noexcept = default;
    PlumeChannelStore(const PlumeChannelStore&) = delete;
    PlumeChannelStore& operator=(const PlumeChannelStore&) = delete;

    const PlumeChannelLayout& Layout() const noexcept;
    const SharedPtr<const PlumeChannelLayout>& LayoutRef() const noexcept;

    // 원소 수다.
    usize Count() const noexcept;

    // count개를 더 담을 자리를 잡는다(원소 수는 그대로). 실패하면 바꾸지
    // 않는다(OutOfMemory·Overflow).
    Result<void> TryReserveMore(usize count) noexcept;

    // 0으로 채운 원소 count개를 끝에 붙이고 그 첫 번호를 돌려준다. 실패하면 바꾸지 않는다.
    Result<usize> TryGrow(usize count) noexcept;

    // from의 [first, first + count) 원소를 끝에 붙인다. 전제: 같은 모양의 layout(SameShape), 범위
    // 안. 실패하면 바꾸지 않는다.
    Result<void> TryAppend(const PlumeChannelStore& from, usize first, usize count) noexcept;

    // 원소를 모두 지운다(메모리는 둔다).
    void Clear() noexcept;

    // 변수 slot의 원소 index의 첫 byte다. 전제: slot이 이 layout의 것, index < Count().
    uint8* Element(PlumeChannelSlot slot, usize index) noexcept;
    const uint8* Element(PlumeChannelSlot slot, usize index) const noexcept;

    // 두 묶음을 바꾼다(전제: 같은 allocator).
    void SwapWith(PlumeChannelStore& other) noexcept;

private:
    Allocator* allocator_;
    SharedPtr<const PlumeChannelLayout> layout_;
    Array<Array<uint8>> columns_;
    usize count_ = 0;
};

} // namespace rocks
