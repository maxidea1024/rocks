#include <RenderData/RenderRequest.h>

namespace rocks::render {

namespace {

constexpr uint32 RequestErrorShift = 8;
constexpr uint32 RequestStateMask = (1u << RequestErrorShift) - 1u;

} // namespace

RenderRequestState RenderRequest::State() const noexcept {
    return static_cast<RenderRequestState>(value_.Load<platform::MemoryOrder::Acquire>() &
                                           RequestStateMask);
}

ErrorCode RenderRequest::Error() const noexcept {
    return static_cast<ErrorCode>(value_.Load<platform::MemoryOrder::Acquire>() >>
                                  RequestErrorShift);
}

void RenderRequest::Cancel() noexcept {
    Settle(RenderRequestState::Cancelled, ErrorCode::None);
}

void RenderRequest::Settle(RenderRequestState state, ErrorCode error) noexcept {
    // 처음 값 0은 Waiting과 None이다. 먼저 정한 쪽이 남는다.
    uint32 waiting = 0;
    (void)value_.CompareExchangeStrong<platform::MemoryOrder::AcquireRelease,
                                       platform::MemoryOrder::Relaxed>(
        waiting, static_cast<uint32>(state) | (static_cast<uint32>(error) << RequestErrorShift));
}

} // namespace rocks::render
