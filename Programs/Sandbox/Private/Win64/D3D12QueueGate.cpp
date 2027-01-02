#include "D3D12QueueGate.h"

#include <Graphics/NativeInterop.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <d3d12.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace sandbox {

using namespace rocks;
using namespace rocks::graphics;

namespace {

constexpr UINT64 OpenValue = 1;

} // namespace

D3D12QueueGate::~D3D12QueueGate() noexcept {
    Open();
}

bool D3D12QueueGate::Close(Device& device) noexcept {
    Open();
    auto native = device.GetNativeDevice();
    if (!native || native.Value().api != NativeApi::D3D12) {
        return false;
    }

    auto* const owner = static_cast<ID3D12Device*>(native.Value().device);
    auto* const queue = static_cast<ID3D12CommandQueue*>(native.Value().queue);
    ID3D12Fence* fence = nullptr;
    if (FAILED(owner->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) {
        return false;
    }

    if (FAILED(queue->Wait(fence, OpenValue))) {
        fence->Release();
        return false;
    }

    fence_ = fence;
    return true;
}

void D3D12QueueGate::Open() noexcept {
    if (fence_ == nullptr) {
        return;
    }

    auto* const fence = static_cast<ID3D12Fence*>(fence_);
    fence_ = nullptr;
    // queue의 기다림은 fence 참조를 쥐지 않으므로, 신호를 준 뒤에 놓는다.
    (void)fence->Signal(OpenValue);
    fence->Release();
}

} // namespace sandbox
