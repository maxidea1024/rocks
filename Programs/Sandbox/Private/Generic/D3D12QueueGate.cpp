#include "D3D12QueueGate.h"

namespace sandbox {

// Windows 밖에는 D3D12 장치가 없으므로 닫을 queue도 없다.
D3D12QueueGate::~D3D12QueueGate() noexcept = default;

bool D3D12QueueGate::Close(rocks::graphics::Device&) noexcept {
    return false;
}

void D3D12QueueGate::Open() noexcept {
    fence_ = nullptr;
}

} // namespace sandbox
