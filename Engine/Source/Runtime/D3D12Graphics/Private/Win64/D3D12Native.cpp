#include "D3D12DeviceImpl.h"

#include "D3D12PixelFormats.h"

#include <Core/Diagnostics/Log.h>

// native 접근이다(Docs/Design/Renderer 50.7절 UP3a1 — UE ID3D12DynamicRHI RHIGetDevice·
// RHIGetGraphicsCommandList·RHIGetResource·RHIFinishExternalComputeWork 대응).
namespace rocks::graphics::d3d12 {

Result<NativeDevice> D3D12Device::GetNativeDevice() const noexcept {
    NativeDevice native;
    native.api = NativeApi::D3D12;
    native.device = device_.Get();
    native.queue = queue_.Get();
    const LUID luid = device_->GetAdapterLuid();
    native.adapterLuid = (static_cast<uint64>(static_cast<uint32>(luid.HighPart)) << 32) |
                         static_cast<uint64>(luid.LowPart);
    return Result<NativeDevice>::Success(native);
}

Result<NativeTexture> D3D12Device::GetNativeTexture(TextureHandle texture) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<NativeTexture>::Failure(ErrorCode::WrongContext);
    }

    const TextureRecord* record = textures_.Find(texture.slot);
    if (record == nullptr) {
        return Result<NativeTexture>::Failure(ErrorCode::InvalidArgument);
    }

    // view의 자원과 상태는 원 텍스처 기록이 쥔다.
    const TextureRecord* owner = record->view ? textures_.Find(record->source) : record;
    if (owner == nullptr) {
        return Result<NativeTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const FormatMapping mapping = MappingOf(record->format);
    NativeTexture native;
    native.resource = owner->resource.Get();
    if (record->writable) {
        native.format = static_cast<uint32>(mapping.uav);
    } else if (record->view) {
        native.format = static_cast<uint32>(ViewSrvFormat(owner->format, 0, record->format));
    } else {
        native.format = static_cast<uint32>(mapping.srv != DXGI_FORMAT_UNKNOWN ? mapping.srv
                                                                               : mapping.resource);
    }

    native.width = owner->width;
    native.height = owner->height;
    native.firstMip = record->viewRange.firstMip;
    native.mipCount = record->viewRange.mipCount;
    native.firstSlice = record->viewRange.firstSlice;
    native.sliceCount = record->viewRange.sliceCount;
    native.state = static_cast<uint32>(
        owner->current.At(record->viewRange.firstMip, record->viewRange.firstSlice));
    return Result<NativeTexture>::Success(native);
}

Result<NativeCommands> D3D12Device::BeginNativeCommands() noexcept {
    platform::LockGuard lock(gate_);
    // D3D12에는 render pass 객체가 없어 attachment가 묶인 기록에서도 연다(그래프는 compute pass를
    // 앞 raster 기록에 이어 쓴다 — Renderer 50.7절 개정 517). OM은 닫을 때 다시 묶는다.
    if (!recording_ || nativeOpen_) {
        return Result<NativeCommands>::Failure(ErrorCode::WrongContext);
    }

    // 전이는 Transition이 바로 list에 기록하므로 내보낼 쌓인 barrier가 없다.
    nativeOpen_ = true;
    NativeCommands native;
    native.api = NativeApi::D3D12;
    native.commands = list_;
    return Result<NativeCommands>::Success(native);
}

void D3D12Device::EndNativeCommands() noexcept {
    platform::LockGuard lock(gate_);
    if (!nativeOpen_) {
        Log::Error(LogGraphicsD3D12, "EndNativeCommands was called without BeginNativeCommands");
        return;
    }

    nativeOpen_ = false;
    // 외부 코드가 root signature·descriptor heap·pipeline을 바꿨을 수 있다. 다음 그리기·dispatch가
    // root를 다시 걸고(ApplyRootBindings), heap과 묶인 pipeline은 지금 다시 건다.
    appliedGraphicsRoot_ = nullptr;
    appliedComputeRoot_ = nullptr;
    ID3D12DescriptorHeap* heaps[] = {online_.Get(), onlineSamplers_.Get()};
    list_->SetDescriptorHeaps(2, heaps);
    if (const PipelineRecord* pipeline = pipelines_.Find(boundPipeline_)) {
        list_->SetPipelineState(pipeline->state.Get());
        if (!pipeline->compute) {
            list_->IASetPrimitiveTopology(pipeline->topology);
        }
    }

    // 외부 코드가 OM을 바꿨을 수 있다. 이 기록의 attachment를 다시 묶는다(clear 없이).
    const bool depth = textures_.Find(target_.depth.slot) != nullptr;
    if (target_.colorCount != 0 || depth) {
        list_->OMSetRenderTargets(target_.colorCount,
                                  target_.colorCount != 0 ? target_.rtvs : nullptr, FALSE,
                                  depth ? &target_.dsv : nullptr);
    }
}

} // namespace rocks::graphics::d3d12
