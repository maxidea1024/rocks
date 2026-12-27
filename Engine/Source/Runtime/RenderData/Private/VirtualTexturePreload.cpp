#include <RenderData/VirtualTexturePreload.h>

namespace rocks::render {

namespace {

constexpr uint32 PreloadErrorShift = 8;
constexpr uint32 PreloadStateMask = (1u << PreloadErrorShift) - 1u;

} // namespace

VirtualTexturePreloadState VirtualTexturePreload::State() const noexcept {
    return static_cast<VirtualTexturePreloadState>(value_.Load<platform::MemoryOrder::Acquire>() &
                                                   PreloadStateMask);
}

ErrorCode VirtualTexturePreload::Error() const noexcept {
    return static_cast<ErrorCode>(value_.Load<platform::MemoryOrder::Acquire>() >>
                                  PreloadErrorShift);
}

void VirtualTexturePreload::Cancel() noexcept {
    Settle(VirtualTexturePreloadState::Cancelled, ErrorCode::None);
}

void VirtualTexturePreload::Settle(VirtualTexturePreloadState state, ErrorCode error) noexcept {
    // 처음 값 0은 Waiting과 None이다. 먼저 정한 쪽이 남는다.
    uint32 waiting = 0;
    (void)value_.CompareExchangeStrong<platform::MemoryOrder::AcquireRelease,
                                       platform::MemoryOrder::Relaxed>(
        waiting, static_cast<uint32>(state) | (static_cast<uint32>(error) << PreloadErrorShift));
}

} // namespace rocks::render
