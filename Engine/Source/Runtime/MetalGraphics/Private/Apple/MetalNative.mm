#include "MetalDeviceImpl.h"

#include <Core/Diagnostics/Log.h>

// native 접근이다(Docs/Design/Renderer 50.8b절 UP6a — UE IMetalDynamicRHI 대응). 외부 기록은 열린
// encoder가 없는 command buffer를 받아 자기 encoder를 열고 닫는다. 상태는 그리기·dispatch마다 모두
// 다시 걸므로(MetalFrame.mm) 닫을 때 무효로 할 캐시가 없다.
namespace rocks::graphics::metal {

Result<NativeDevice> MetalDevice::GetNativeDevice() const noexcept {
    NativeDevice native;
    native.api = NativeApi::Metal;
    native.device = device_.Get();
    native.queue = queue_.Get();
    return Result<NativeDevice>::Success(native);
}

Result<NativeTexture> MetalDevice::GetNativeTexture(TextureHandle texture) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<NativeTexture>::Failure(ErrorCode::WrongContext);
    }

    const TextureRecord* record = textures_.Find(texture.slot);
    if (record == nullptr) {
        return Result<NativeTexture>::Failure(ErrorCode::InvalidArgument);
    }

    // view의 원 텍스처는 Metal view 객체가 붙들고 있다(원 handle은 이미 놓았을 수 있다).
    id<MTLTexture> view = record->texture.Get();
    id<MTLTexture> parent = record->view ? [view parentTexture] : nil;
    NativeTexture native;
    native.resource = parent != nil ? parent : view;
    native.view = view;
    native.format = static_cast<uint32>([view pixelFormat]);
    native.width = record->width;
    native.height = record->height;
    native.firstMip = parent != nil ? static_cast<uint32>([view parentRelativeLevel]) : 0;
    native.mipCount = static_cast<uint32>([view mipmapLevelCount]);
    native.firstSlice = parent != nil ? static_cast<uint32>([view parentRelativeSlice]) : 0;
    const MTLTextureType type = [view textureType];
    const bool cube = type == MTLTextureTypeCube || type == MTLTextureTypeCubeArray;
    native.sliceCount = static_cast<uint32>([view arrayLength]) * (cube ? CubeFaceCount : 1u);
    return Result<NativeTexture>::Success(native);
}

Result<NativeCommands> MetalDevice::BeginNativeCommands() noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_ || nativeOpen_) {
        return Result<NativeCommands>::Failure(ErrorCode::WrongContext);
    }

    // command buffer는 encoder를 한 번에 하나만 연다. 열린 것을 닫고 다음 그리기가 Load로 다시
    // 연다.
    EndEncoders();
    nativeOpen_ = true;
    NativeCommands native;
    native.api = NativeApi::Metal;
    native.commands = frameCommands_.Get();
    return Result<NativeCommands>::Success(native);
}

void MetalDevice::EndNativeCommands() noexcept {
    platform::LockGuard lock(gate_);
    if (!nativeOpen_) {
        Log::Error(LogGraphicsMetal, "EndNativeCommands was called without BeginNativeCommands");
        return;
    }

    nativeOpen_ = false;
}

} // namespace rocks::graphics::metal
