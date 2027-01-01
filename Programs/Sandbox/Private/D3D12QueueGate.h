#pragma once

#include <Graphics/Device.h>

namespace sandbox {

// D3D12 graphics queue를 세워 두는 문이다. Close 뒤에 낸 제출은 Open까지 실행되지 않으므로, GPU가
// 앞 제출을 아직 쥐고 있는 상태를 시간에 기대지 않고 만든다.
// - 닫아 둔 동안 WaitIdle이나 읽기처럼 GPU를 기다리는 호출을 하면 끝나지 않는다.
// - 소멸할 때도 연다.
class D3D12QueueGate {
public:
    D3D12QueueGate() noexcept = default;
    ~D3D12QueueGate() noexcept;

    D3D12QueueGate(const D3D12QueueGate&) = delete;
    D3D12QueueGate& operator=(const D3D12QueueGate&) = delete;

    // D3D12 장치가 아니거나(Windows 밖에서는 늘) fence를 만들지 못하면 거짓이고 queue는 그대로다.
    bool Close(rocks::graphics::Device& device) noexcept;
    void Open() noexcept;

private:
    // ID3D12Fence*다.
    void* fence_ = nullptr;
};

} // namespace sandbox
