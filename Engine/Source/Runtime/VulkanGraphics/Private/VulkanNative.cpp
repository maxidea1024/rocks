#include "VulkanDeviceImpl.h"

#include "VulkanFormats.h"

#include <Core/Diagnostics/Log.h>

// native 접근이다(Docs/Design/Renderer 50.7절 UP3a1 — UE IVulkanDynamicRHI RHIGetVkInstance·
// RHIGetVkDevice·RHIGetVkCommandBuffer·RHIGetVkImage·RHIFinishExternalComputeWork 대응).
namespace rocks::graphics::vulkan {

Result<NativeDevice> VulkanDevice::GetNativeDevice() const noexcept {
    NativeDevice native;
    native.api = NativeApi::Vulkan;
    native.device = device_;
    native.queue = queue_;
    native.instance = instance_;
    native.physicalDevice = physical_;
    native.getInstanceProcAddr = reinterpret_cast<void*>(functions_.vkGetInstanceProcAddr);
    native.getDeviceProcAddr = reinterpret_cast<void*>(functions_.vkGetDeviceProcAddr);
    native.queueFamily = queueFamily_;
    return Result<NativeDevice>::Success(native);
}

Result<NativeTexture> VulkanDevice::GetNativeTexture(TextureHandle texture) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<NativeTexture>::Failure(ErrorCode::WrongContext);
    }

    const TextureRecord* record = textures_.Find(texture.slot);
    if (record == nullptr) {
        return Result<NativeTexture>::Failure(ErrorCode::InvalidArgument);
    }

    // view의 이미지와 상태는 원 텍스처 기록이 쥔다.
    const TextureRecord* owner = record->isView ? textures_.Find(record->source) : record;
    if (owner == nullptr) {
        return Result<NativeTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureFormatInfo info = TextureFormat(owner->format);
    NativeTexture native;
    native.resource = owner->image;
    native.view = record->view;
    native.format = static_cast<uint32>(
        record->isView ? ViewFormat(owner->format, 0, record->format).format : info.format);
    native.width = owner->width;
    native.height = owner->height;
    native.firstMip = record->viewRange.firstMip;
    native.mipCount = record->viewRange.mipCount;
    native.firstSlice = record->viewRange.firstSlice;
    native.sliceCount = record->viewRange.sliceCount;
    native.state = static_cast<uint32>(ImageLayoutOf(
        owner->current.At(record->viewRange.firstMip, record->viewRange.firstSlice), info.aspect));
    return Result<NativeTexture>::Success(native);
}

Result<NativeCommands> VulkanDevice::BeginNativeCommands() noexcept {
    platform::LockGuard lock(gate_);
    // render pass(attachment·창 대상) 안에서는 열지 않는다(compute pass 전용).
    const bool renderPass = insideRenderPass_ || target_.image != VK_NULL_HANDLE ||
                            target_.colorCount != 0 || !target_.depth.IsNull();
    if (!recording_ || nativeOpen_ || renderPass) {
        return Result<NativeCommands>::Failure(ErrorCode::WrongContext);
    }

    // 전이는 Transition이 바로 명령 버퍼에 기록하므로 내보낼 쌓인 barrier가 없다.
    nativeOpen_ = true;
    NativeCommands native;
    native.api = NativeApi::Vulkan;
    native.commands = frame_;
    return Result<NativeCommands>::Success(native);
}

void VulkanDevice::EndNativeCommands() noexcept {
    platform::LockGuard lock(gate_);
    if (!nativeOpen_) {
        Log::Error(LogGraphicsVulkan, "EndNativeCommands was called without BeginNativeCommands");
        return;
    }

    nativeOpen_ = false;
    // 외부 코드가 pipeline·descriptor set·push 상수를 바꿨을 수 있다. 묶인 pipeline을 다시 걸고
    // 다음 그리기·dispatch가 descriptor set을 새로 만든다.
    if (const PipelineRecord* pipeline = pipelines_.Find(boundPipeline_)) {
        functions_.vkCmdBindPipeline(frame_,
                                     pipeline->compute ? VK_PIPELINE_BIND_POINT_COMPUTE
                                                       : VK_PIPELINE_BIND_POINT_GRAPHICS,
                                     pipeline->pipeline);
    }

    descriptorsDirty_ = true;
    currentSets_[0] = VK_NULL_HANDLE;
    currentSets_[1] = VK_NULL_HANDLE;
    for (uint32 index = 0; index < MaxPipelineBindings; ++index) {
        writtenConstantBuffers_[index] = VK_NULL_HANDLE;
        writtenConstantOffsets_[index] = 0;
    }
}

} // namespace rocks::graphics::vulkan
