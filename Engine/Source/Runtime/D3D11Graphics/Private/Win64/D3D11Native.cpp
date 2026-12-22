#include "D3D11DeviceImpl.h"

#include "D3D11PixelFormats.h"

#include <Core/Diagnostics/Log.h>

// native 접근이다(Docs/Design/Renderer 50.7절 UP3a1). 프레임은 deferred context에 기록되지만 외부
// SDK(NGX)는 deferred context를 받지 않으므로, 외부 기록을 열 때 지금까지의 기록을 immediate
// context에서 실행하고 immediate context를 넘긴다(그 뒤 기록은 다시 deferred context — EndFrame이
// 나머지를 실행한다).
namespace rocks::graphics::d3d11 {

Result<NativeDevice> D3D11Device::GetNativeDevice() const noexcept {
    NativeDevice native;
    native.api = NativeApi::D3D11;
    native.device = device_.Get();
    native.queue = immediate_.Get();
    native.adapterLuid = adapterLuid_;
    return Result<NativeDevice>::Success(native);
}

Result<NativeTexture> D3D11Device::GetNativeTexture(TextureHandle texture) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<NativeTexture>::Failure(ErrorCode::WrongContext);
    }

    const TextureRecord* record = textures_.Find(texture.slot);
    if (record == nullptr) {
        return Result<NativeTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const FormatMapping mapping = MappingOf(record->format);
    NativeTexture native;
    native.resource = record->texture.Get();
    if (record->uav.Get() != nullptr) {
        native.format = static_cast<uint32>(mapping.uav);
    } else {
        native.format = static_cast<uint32>(mapping.srv != DXGI_FORMAT_UNKNOWN ? mapping.srv
                                                                               : mapping.resource);
    }

    // view 기록은 SRV·UAV가 범위를 담고 자원(texture)을 원 텍스처와 나눈다. 범위는 기록하지
    // 않으므로 자원 전체다(D3D11 SDK 입력은 자원만 받는다).
    native.width = record->width;
    native.height = record->height;
    native.mipCount = record->mipLevels;
    native.sliceCount = record->slices;
    return Result<NativeTexture>::Success(native);
}

Result<NativeCommands> D3D11Device::BeginNativeCommands() noexcept {
    platform::LockGuard lock(gate_);
    // attachment가 묶인 기록에서도 연다(그래프는 compute pass를 앞 raster 기록에 이어 쓴다 —
    // Renderer 50.7절 개정 517). FinishCommandList가 deferred 상태를 비우고, ExecuteCommandList
    // (FALSE)가 immediate 상태를 비워 외부 코드는 묶인 attachment 없이 시작한다.
    if (!recording_ || nativeOpen_) {
        return Result<NativeCommands>::Failure(ErrorCode::WrongContext);
    }

    // EndFrame과 같은 순서다: 쌓인 업로드 → 지금까지의 프레임 기록. timestamp가 있으면 disjoint
    // 구간을 지금 열어 EndFrame이 닫는다(D3D11 timestamp는 disjoint 구간 안에서만 의미가 있다).
    auto uploads = FlushUploadsLocked();
    if (!uploads) {
        return Result<NativeCommands>::Failure(uploads.Error());
    }

    ComRef<ID3D11CommandList> commands;
    const HRESULT finished = deferred_->FinishCommandList(FALSE, commands.Out());
    if (FAILED(finished)) {
        return FailWith<NativeCommands>("ID3D11DeviceContext::FinishCommandList", finished);
    }

    const TimestampRange stamps = timestamps_.OpenRange();
    if (stamps.count != 0 && openDisjoint_ == nullptr) {
        openDisjoint_ = disjointQueries_[stamps.first / MaxTimestampsPerFrame].Get();
        immediate_->Begin(openDisjoint_);
    }

    immediate_->ExecuteCommandList(commands.Get(), FALSE);
    nativeOpen_ = true;
    NativeCommands native;
    native.api = NativeApi::D3D11;
    native.commands = immediate_.Get();
    return Result<NativeCommands>::Success(native);
}

void D3D11Device::EndNativeCommands() noexcept {
    platform::LockGuard lock(gate_);
    if (!nativeOpen_) {
        Log::Error(LogGraphicsD3D11, "EndNativeCommands was called without BeginNativeCommands");
        return;
    }

    nativeOpen_ = false;
    // FinishCommandList가 deferred context를 기본 상태로 되돌렸다. 묶음 기록을 비워 다음 호출이
    // 다시 묶게 한다(BeginRecording과 같은 초기 상태 — compute pass라 attachment는 없다).
    boundPipeline_ = {};
    for (BoundVertexBuffer& bound : boundVertex_) {
        bound = {};
    }

    boundIndex_ = {};
    for (BufferViewHandle& view : boundViews_) {
        view = {};
    }

    for (BufferViewHandle& view : boundWriteViews_) {
        view = {};
    }

    for (TextureHandle& view : boundWriteTextures_) {
        view = {};
    }

    for (uint32 stage = 0; stage < ConstantBufferStageCount; ++stage) {
        for (uint32 slot = 0; slot < MaxResourceSlots; ++slot) {
            boundTextures_[stage][slot] = {};
            boundSamplers_[stage][slot] = nullptr;
        }
    }

    for (auto& stage : boundConstants_) {
        for (BoundConstant& bound : stage) {
            bound = {};
        }
    }

    inputsDirty_ = false;
    // FinishCommandList가 OM attachment도 풀었다. 다음 그리기가 다시 묶는다.
    targetsUnbound_ = target_.colorCount != 0 || !target_.depth.IsNull();
    pixelUavsBound_ = false;
    // 그리기별 상수 버퍼(b13)와 그 내용도 다시 건다(동적 버퍼 내용은 새 기록에서 DISCARD 전까지
    // 정해지지 않는다 — 값은 SetDrawConstants가 준 그대로).
    ID3D11DeviceContext* context = deferred_.Get();
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11Buffer* constants = constants_.Get();
    context->VSSetConstantBuffers(RootConstantsRegister, 1, &constants);
    context->PSSetConstantBuffers(RootConstantsRegister, 1, &constants);
    context->CSSetConstantBuffers(RootConstantsRegister, 1, &constants);
    WriteConstants();
}

void D3D11Device::CloseOpenDisjoint() noexcept {
    if (openDisjoint_ != nullptr) {
        immediate_->End(openDisjoint_);
        openDisjoint_ = nullptr;
    }
}

} // namespace rocks::graphics::d3d11
