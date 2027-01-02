#include "VulkanDeviceImpl.h"
#include "VulkanFormats.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <ShaderCore/ShaderFormatTypes.h>

// 장치 능력(RenderBase 4.4절 GX1), 버퍼 view·ReadBuffer(GX2), 그리기 descriptor set이다
// (Docs/Design/VulkanGraphics.ko.md 6절). 그리기 descriptor set은 파이프라인 layout마다 다르므로
// 그리기 직전에 기록(명령 버퍼)의 pool에서 받아 쓴다. pool은 그 기록을 다시 쓸 때(앞 제출의 fence가
// 끝났다) 통째로 reset한다(UE 비-bindless의 프레임 단위 pool과 같은 방식).
namespace rocks::graphics::vulkan {

void VulkanDevice::QueryDeviceCaps() noexcept {
    // maxMemoryAllocationSize는 1.1 core maintenance3 속성이다.
    VkPhysicalDeviceMaintenance3Properties maintenance3 = {};
    maintenance3.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES;
    // subgroup 속성은 1.1 core다. 크기의 범위는 확장이 있을 때만 묻는다.
    VkPhysicalDeviceSubgroupProperties subgroup = {};
    subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    subgroup.pNext = &maintenance3;
    VkPhysicalDeviceSubgroupSizeControlProperties subgroupSize = {};
    subgroupSize.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES;
    subgroupSize.pNext = &subgroup;
    VkPhysicalDeviceProperties2 properties2 = {};
    properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties2.pNext =
        subgroupSizeControl_ ? static_cast<void*>(&subgroupSize) : static_cast<void*>(&subgroup);
    functions_.vkGetPhysicalDeviceProperties2(physical_, &properties2);
    maxAllocationBytes_ = maintenance3.maxMemoryAllocationSize;

    const VkPhysicalDeviceLimits& device = properties_.limits;
    StageResourceLimits stage;
    stage.constantBuffers = device.maxPerStageDescriptorUniformBuffers;
    stage.sampledTextures = device.maxPerStageDescriptorSampledImages;
    stage.samplers = device.maxPerStageDescriptorSamplers;
    stage.storageBuffers = device.maxPerStageDescriptorStorageBuffers;
    stage.storageImages = device.maxPerStageDescriptorStorageImages;
    stage.uniformVectors = NotApplicableLimit;
    DeviceLimits& limits = caps_.limits;
    limits.vertex = stage;
    limits.pixel = stage;
    limits.compute = stage;
    limits.pipelineSampledTextures = device.maxDescriptorSetSampledImages;
    limits.pipelineSamplers = device.maxDescriptorSetSamplers;
    limits.pipelineStorageBuffers = device.maxDescriptorSetStorageBuffers;
    limits.pipelineStorageImages = device.maxDescriptorSetStorageImages;
    limits.perStageResources = device.maxPerStageResources;
    limits.pipelineUavs = NotApplicableLimit;
    limits.boundDescriptorSets = device.maxBoundDescriptorSets;
    limits.colorAttachments = device.maxColorAttachments;
    limits.emptyPassExtent =
        math::Min(math::Min(device.maxFramebufferWidth, device.maxFramebufferHeight),
                  math::Min(device.maxViewportDimensions[0], device.maxViewportDimensions[1]));
    limits.pixelOutputs = device.maxFragmentCombinedOutputResources;
    limits.viewports = enabledFeatures_.multiViewport == VK_TRUE ? device.maxViewports : 1u;
    limits.constantBufferBytes = device.maxUniformBufferRange;
    limits.rootConstantBytes = device.maxPushConstantsSize;
    limits.constantBufferOffsetAlignment =
        static_cast<uint32>(device.minUniformBufferOffsetAlignment);
    limits.storageBufferOffsetAlignment =
        static_cast<uint32>(device.minStorageBufferOffsetAlignment);
    limits.texelBufferOffsetAlignment = static_cast<uint32>(device.minTexelBufferOffsetAlignment);
    limits.storageBufferBytes = device.maxStorageBufferRange;
    limits.texelBufferElements = device.maxTexelBufferElements;
    limits.bufferBytes = maxAllocationBytes_;
    limits.vertexAttributes = device.maxVertexInputAttributes;
    limits.vertexStreams = device.maxVertexInputBindings;
    limits.interStageVectors = device.maxVertexOutputComponents / 4;
    limits.subpixelBits = device.subPixelPrecisionBits;
    for (uint32 axis = 0; axis < 3; ++axis) {
        limits.computeGroupCount[axis] = device.maxComputeWorkGroupCount[axis];
        limits.computeGroupSize[axis] = device.maxComputeWorkGroupSize[axis];
    }

    limits.computeGroupInvocations = device.maxComputeWorkGroupInvocations;
    limits.computeSharedMemoryBytes = device.maxComputeSharedMemorySize;
    limits.textureSize2D = device.maxImageDimension2D;
    limits.textureSize3D = device.maxImageDimension3D;
    limits.textureSizeCube = device.maxImageDimensionCube;
    limits.textureArrayLayers = device.maxImageArrayLayers;
    limits.samplerAnisotropy = anisotropy_ ? static_cast<uint32>(device.maxSamplerAnisotropy) : 1;

    DeviceFeatures& features = caps_.features;
    features.computeShaders = true;
    features.depthClamp = enabledFeatures_.depthClamp == VK_TRUE;
    features.wireframeFill = enabledFeatures_.fillModeNonSolid == VK_TRUE;
    features.depthBiasClamp = enabledFeatures_.depthBiasClamp == VK_TRUE;
    features.alphaToCoverage = true;
    features.sampleRateShading = enabledFeatures_.sampleRateShading == VK_TRUE;
    features.independentBlend = enabledFeatures_.independentBlend == VK_TRUE;
    features.dualSourceBlend = enabledFeatures_.dualSrcBlend == VK_TRUE;
    const bool multiViewport = enabledFeatures_.multiViewport == VK_TRUE;
    features.vertexViewportLayerOutput = viewportLayer_ && multiViewport;
    features.atomic64 = atomic64_;
    features.splitTransitions = sync2_;
    // transient heap·placed 자원(GX12)은 1.0 core 기능(vkBindImageMemory·vkBindBufferMemory
    // offset)이다.
    features.transientHeaps = true;
    features.rayTracingPipeline = rayTracingPipeline_;
    features.rayQuery = rayQuery_;
    // 크기 32인 그룹이 subgroup 하나가 되려면 크기의 범위가 32를 담고 compute 단계에서 정할 수
    // 있어야 한다.
    features.waveSize32 =
        subgroupSizeControl_ &&
        (subgroupSize.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0 &&
        subgroupSize.minSubgroupSize <= RequiredWaveSize &&
        subgroupSize.maxSubgroupSize >= RequiredWaveSize;
    features.indirectFirstInstance = enabledFeatures_.drawIndirectFirstInstance == VK_TRUE;
    features.multiDrawIndirect = enabledFeatures_.multiDrawIndirect == VK_TRUE;
    features.textureCubeArray = enabledFeatures_.imageCubeArray == VK_TRUE;
    features.textureRegionCopyReinterpret = true;
    // VkComponentMapping은 core다. AnisotropicPoint는 mipmapMode NEAREST에 이방성 배율을 더하므로
    // 늘 된다(배율은 samplerAnisotropy 한도로 줄인다).
    features.textureViewSwizzle = true;
    features.textureViewRanges = true;
    features.nativeInterop = true;
    features.anisotropicPointFilter = true;
    // sRGB 짝 형식은 MUTABLE_FORMAT 이미지의 view로 읽는다(Docs/Design/PixelFormat 14.2절).
    features.srgbPairView = true;
    features.vertexStores = enabledFeatures_.vertexPipelineStoresAndAtomics == VK_TRUE;
    features.pixelStores = enabledFeatures_.fragmentStoresAndAtomics == VK_TRUE;
    features.storageImageExtendedFormats =
        enabledFeatures_.shaderStorageImageExtendedFormats == VK_TRUE;
    // 형식을 선언한 storage image 읽기는 core다(형식 능력은 형식 질의가 판정한다).
    features.typedUavLoadAdditionalFormats = true;
    // HDR 출력은 surface 형식·색 공간 질의가 필요하다(스왑체인 HDR 단계). 장치만으로는 모른다.
    features.hdrOutput = false;
    features.resourceBindingTier = 0;
    features.shaderModel = 0;
    // 형식 장치 요구 비트다(DeviceFeatures::shaderDeviceRequirements — Info().apiVersion과 같은
    // 실효 판).
    constexpr VkSubgroupFeatureFlags SubgroupOperations =
        VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_VOTE_BIT |
        VK_SUBGROUP_FEATURE_ARITHMETIC_BIT | VK_SUBGROUP_FEATURE_BALLOT_BIT |
        VK_SUBGROUP_FEATURE_SHUFFLE_BIT;
    // 픽셀 단계에서는 가상 그림자의 mask가 투표 연산을 쓴다(VirtualShadowRays.rsh).
    constexpr VkShaderStageFlags SubgroupStages =
        VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const bool subgroupOperations =
        (subgroup.supportedOperations & SubgroupOperations) == SubgroupOperations &&
        (subgroup.supportedStages & SubgroupStages) == SubgroupStages;
    const uint32 apiVersion =
        properties_.apiVersion < RequestedApiVersion ? properties_.apiVersion : RequestedApiVersion;
    features.shaderDeviceRequirements =
        (apiVersion >= VK_API_VERSION_1_1 ? shader::DeviceRequiresVulkan1_1 : 0u) |
        (features.dualSourceBlend ? shader::DeviceRequiresVulkanDualSrcBlend : 0u) |
        (features.pixelStores ? shader::DeviceRequiresVulkanFragmentStores : 0u) |
        (subgroupOperations ? shader::DeviceRequiresVulkanSubgroupOperations : 0u);
    Log::Info(LogGraphicsVulkan,
              "Vulkan subgroups: size {Size}, operations for shaders {Operations}, fixed size 32 "
              "{WaveSize32}",
              subgroup.subgroupSize, subgroupOperations, features.waveSize32);
}

const DeviceCaps& VulkanDevice::Caps() const noexcept {
    return caps_;
}

uint32 VulkanDevice::GetPixelFormatSampleCounts(PixelFormat format) const noexcept {
    const uint32 number = PixelFormatNumber(format);
    return number <= MaxPixelFormatNumber ? sampleCounts_[number] : 0;
}

// 다른 스레드에서도 부를 수 있다(concurrentResourceCreation, 내부 잠금으로 직렬화한다).
Result<BufferViewHandle> VulkanDevice::CreateBufferView(BufferHandle handle,
                                                        const BufferViewDesc& desc) noexcept {
    platform::LockGuard lock(gate_);
    BufferRecord* buffer = buffers_.Find(handle.slot);
    if (buffer == nullptr) {
        return Result<BufferViewHandle>::Failure(ErrorCode::StaleHandle);
    }

    auto resolved = ResolveBufferView(buffer->desc, desc);
    if (!resolved) {
        auto failed = FailCode("CreateBufferView", resolved.Error(),
                               "buffer view breaks the view rules (kind, access, format or range)");
        return Result<BufferViewHandle>::Failure(failed.Error());
    }

    const ResolvedBufferView range = resolved.Value();
    auto limited =
        CheckBufferViewLimits(caps_.limits, GetPixelFormatCaps(desc.format), desc, range);
    if (!limited) {
        auto failed = FailCode("CreateBufferView", limited.Error(),
                               "buffer view needs a format capability, alignment or range the "
                               "Vulkan device does not provide");
        return Result<BufferViewHandle>::Failure(failed.Error());
    }

    // typed view 형식은 버퍼의 모든 texel usage(읽기 용도면 UNIFORM, 쓰기 용도면 STORAGE)를
    // 지원해야 한다(VUID-VkBufferViewCreateInfo-format-08778). 다른 형식으로 바꾸지 않고
    // Unsupported다.
    if (desc.kind == BufferViewKind::Typed) {
        PixelFormatCaps required = PixelFormatCaps::None;
        if (HasAnyBufferUsage(buffer->desc.usage, BufferUsage::ShaderRead)) {
            required = required | PixelFormatCaps::TexelBufferRead;
        }

        if (HasAnyBufferUsage(buffer->desc.usage, BufferUsage::ShaderWrite)) {
            required = required | PixelFormatCaps::TexelBufferWrite;
        }

        if (!HasPixelFormatCaps(GetPixelFormatCaps(desc.format), required)) {
            auto failed = FailCode("CreateBufferView", ErrorCode::Unsupported,
                                   "typed view format must support every texel usage of the "
                                   "buffer (read and write) on Vulkan");
            return Result<BufferViewHandle>::Failure(failed.Error());
        }
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<BufferViewHandle>::Failure(reserved.Error());
    }

    BufferViewRecord record;
    record.buffer = buffer->buffer;
    record.source = handle.slot;
    record.offset = range.offset;
    record.range = range.Bytes();
    record.format = desc.format;
    record.kind = desc.kind;
    record.access = desc.access;
    record.stride = desc.kind == BufferViewKind::Structured ? range.elementBytes : 0u;
    record.shaderType = desc.kind == BufferViewKind::Typed
                            ? GetPixelFormatInfo(desc.format).shaderType
                            : PixelShaderType::None;
    if (desc.kind == BufferViewKind::Typed) {
        VkBufferViewCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO;
        info.buffer = buffer->buffer;
        info.format = TextureFormat(desc.format).format;
        info.offset = range.offset;
        info.range = range.Bytes();
        const VkResult result =
            functions_.vkCreateBufferView(device_, &info, nullptr, &record.view);
        if (result != VK_SUCCESS) {
            return FailWith<BufferViewHandle>("vkCreateBufferView", result);
        }
    }

    if (desc.kind == BufferViewKind::AccelerationStructure) {
        VkAccelerationStructureCreateInfoKHR info = {};
        info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        info.buffer = buffer->buffer;
        info.offset = range.offset;
        info.size = range.Bytes();
        info.type = desc.level == AccelerationStructureLevel::Top
                        ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
                        : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        const VkResult result =
            functions_.vkCreateAccelerationStructureKHR(device_, &info, nullptr, &record.structure);
        if (result != VK_SUCCESS) {
            return FailWith<BufferViewHandle>("vkCreateAccelerationStructureKHR", result);
        }

        VkAccelerationStructureDeviceAddressInfoKHR query = {};
        query.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
        query.accelerationStructure = record.structure;
        record.level = desc.level;
        record.address = functions_.vkGetAccelerationStructureDeviceAddressKHR(device_, &query);
    }

    const VkBufferView view = record.view;
    const VkAccelerationStructureKHR structure = record.structure;
    auto added = bufferViews_.TryAdd(Move(record));
    if (!added) {
        if (view != VK_NULL_HANDLE) {
            functions_.vkDestroyBufferView(device_, view, nullptr);
        }

        if (structure != VK_NULL_HANDLE) {
            functions_.vkDestroyAccelerationStructureKHR(device_, structure, nullptr);
        }

        return Result<BufferViewHandle>::Failure(added.Error());
    }

    ++buffer->viewCount;
    return Result<BufferViewHandle>::Success(BufferViewHandle{added.Value()});
}

void VulkanDevice::ReleaseViewSource(const BufferViewRecord& view) noexcept {
    BufferRecord* source = buffers_.Find(view.source);
    if (source != nullptr) {
        --source->viewCount;
        return;
    }

    for (usize index = 0; index < orphanBuffers_.Size(); ++index) {
        OrphanBuffer& orphan = orphanBuffers_[index];
        if (orphan.buffer != view.buffer) {
            continue;
        }

        if (--orphan.viewCount == 0) {
            Retired entry;
            entry.buffer = orphan.buffer;
            entry.memory = orphan.memory;
            entry.heap = orphan.heap;
            entry.counted = Move(orphan.counted);
            RetireEntry(Move(entry));
            auto removed = orphanBuffers_.TryRemoveAtSwap(index);
            (void)removed;
        }

        return;
    }
}

void VulkanDevice::Retire(BufferViewHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    BufferViewRecord* record = bufferViews_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    Retired entry;
    entry.bufferView = record->view;
    entry.structure = record->structure;
    RetireEntry(Move(entry));
    ReleaseViewSource(*record);
    auto removed = bufferViews_.TryRemove(handle.slot);
    (void)removed;
}

// 버퍼 구간을 host 버퍼로 복사해 읽는다(시험·캡처용). 업로드 기록에 쌓으므로 앞선 업로드 뒤에
// 실행된다.
Result<void> VulkanDevice::ReadBuffer(BufferHandle handle, uint64 offset,
                                      Span<uint8> out) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return owner;
    }

    platform::LockGuard lock(gate_);
    const BufferRecord* record = buffers_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (recording_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (out.Size() == 0 || !AllowsBufferTransfer(record->desc.usage) || offset > record->size ||
        out.Size() > record->size - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return reserved;
    }

    Retired readback;
    auto created = CreateBufferWithMemory(out.Size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                          MemoryUsage::Readback, readback.buffer, readback.memory);
    if (!created) {
        return created;
    }

    auto opened = OpenUploadList();
    if (!opened) {
        DestroyRetired(readback);
        return opened;
    }

    RecordBufferCopy(record->buffer, offset, readback.buffer, 0, out.Size());
    VkBufferMemoryBarrier host = {};
    host.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host.buffer = readback.buffer;
    host.size = VK_WHOLE_SIZE;
    functions_.vkCmdPipelineBarrier(upload_, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                    VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &host, 0,
                                    nullptr);
    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        KeepUntilDestruction(Move(readback));
        return Result<void>::Failure(flushed.Error());
    }

    Result<void> outcome = WaitFenceOwner(flushed.Value());
    if (outcome) {
        {
            platform::LockGuard memoryLock(memoryGate_);
            memory_.Invalidate(readback.memory);
        }

        platform::MemoryCopy(out.Data(), readback.memory.mapped, out.Size());
    }

    RetireEntry(Move(readback));
    return outcome;
}

void VulkanDevice::SetBufferView(uint32 slot, BufferViewHandle handle) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_ || slot >= MaxDrawBufferViews) {
        return;
    }

    // 그래픽 단계에는 UAV가 없으므로 ReadWrite view와 stale handle은 slot을 비운다.
    const BufferViewRecord* view = bufferViews_.Find(handle.slot);
    // 셰이더는 TLAS만 추적한다.
    const bool traceable =
        view != nullptr && (view->kind != BufferViewKind::AccelerationStructure ||
                            view->level == AccelerationStructureLevel::Top);
    const bool readable = traceable && view->access == ViewAccess::Read;
    boundViews_[slot] = readable ? handle : BufferViewHandle{};
    descriptorsDirty_ = true;
}

Result<VkDescriptorSet> VulkanDevice::AllocateFrameSet(VkDescriptorSetLayout layout) noexcept {
    CommandRecord& record = commands_[frameRecord_];
    VkDescriptorSetAllocateInfo allocate = {};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &layout;
    while (record.poolCursor < MaxDescriptorPoolsPerRecord) {
        if (record.poolCursor == record.poolCount) {
            // 새 pool은 앞 pool의 두 배다(한 프레임이 많이 그리면 pool 수가 아니라 크기로
            // 늘어난다).
            const uint32 sets = DescriptorSetsPerPool << record.poolCount;
            const VkDescriptorPoolSize sizes[] = {
                {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, sets * DescriptorTexturesPerSet},
                {VK_DESCRIPTOR_TYPE_SAMPLER, sets * DescriptorTexturesPerSet},
                {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, sets * 2},
                {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, sets},
                {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets * 2},
                // compute 쓰기 텍스처 slot(SetWritableTexture, 텍스처 GX2 A부)이다.
                {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, sets},
                // 상수 버퍼(RenderBase 9.11절)다. set 하나가 단계의 상수 버퍼 전부(최대
                // MaxConstantBufferSlots)를 담는다.
                {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, sets * MaxConstantBufferSlots},
                {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, sets * MaxConstantBufferSlots},
                // 광선 추적 장면(RayScene 3장)이다. 확장을 켠 장치에만 있는 종류라 늘 마지막에
                // 두고, 없으면 개수에서 뺀다.
                {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, sets}};
            VkDescriptorPoolCreateInfo info = {};
            info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            info.maxSets = sets;
            info.poolSizeCount =
                static_cast<uint32>(sizeof(sizes) / sizeof(sizes[0])) - (rayQuery_ ? 0u : 1u);
            info.pPoolSizes = sizes;
            VkDescriptorPool created = VK_NULL_HANDLE;
            const VkResult result =
                functions_.vkCreateDescriptorPool(device_, &info, nullptr, &created);
            if (result != VK_SUCCESS) {
                return FailWith<VkDescriptorSet>("vkCreateDescriptorPool", result);
            }

            record.pools[record.poolCount++] = created;
        }

        allocate.descriptorPool = record.pools[record.poolCursor];
        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkResult result = functions_.vkAllocateDescriptorSets(device_, &allocate, &set);
        if (result == VK_SUCCESS) {
            return Result<VkDescriptorSet>::Success(set);
        }

        if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL) {
            return FailWith<VkDescriptorSet>("vkAllocateDescriptorSets", result);
        }

        ++record.poolCursor;
    }

    // 상한(DescriptorSetsPerPool × (2^MaxDescriptorPoolsPerRecord - 1))을 넘은 그리기는 무시된다.
    // 조용히 지나가지 않게 처음 한 번 경고를 남기고 횟수를 센다.
    if (descriptorExhaustions_++ == 0) {
        Log::Warning(LogGraphicsVulkan,
                     "Vulkan draw descriptor pools of a frame are exhausted; further draws in the "
                     "frame are ignored");
    }

    auto failed = FailCode("AllocateFrameSet", ErrorCode::CapacityExceeded,
                           "draw descriptor set pools of this frame are exhausted");
    return Result<VkDescriptorSet>::Failure(failed.Error());
}

void VulkanDevice::ResetRecordPools(CommandRecord& record) noexcept {
    for (uint32 index = 0; index < record.poolCount; ++index) {
        (void)functions_.vkResetDescriptorPool(device_, record.pools[index], 0);
    }

    record.poolCursor = 0;
    // 앞 제출이 끝났고 그 기록 끝에서 event를 reset했으므로 다시 쓴다.
    record.eventCursor = 0;
}

void VulkanDevice::DestroyRecordPools() noexcept {
    for (CommandRecord& record : commands_) {
        for (uint32 index = 0; index < record.poolCount; ++index) {
            functions_.vkDestroyDescriptorPool(device_, record.pools[index], nullptr);
        }

        record.poolCount = 0;
        record.poolCursor = 0;
        for (uint32 index = 0; index < record.eventCount; ++index) {
            functions_.vkDestroyEvent(device_, record.events[index], nullptr);
        }

        record.eventCount = 0;
        record.eventCursor = 0;
    }
}

bool VulkanDevice::PrepareDescriptors(VkPipelineBindPoint bindPoint) noexcept {
    const PipelineRecord* pipeline = pipelines_.Find(boundPipeline_);
    if (pipeline == nullptr) {
        return false;
    }

    // 공유 샘플러는 준 값이 있어야 그린다(RenderBase 9.13절 3항).
    for (uint32 index = 0; index < pipeline->bindingCount; ++index) {
        const PipelineBinding& binding = pipeline->bindings[index];
        if (binding.source == BindingSource::SharedSampler &&
            boundSamplers_[binding.stage][binding.binding] == VK_NULL_HANDLE) {
            return false;
        }
    }

    // 묶인 view가 파이프라인 slot 배치를 채우는지는 매 그리기 본다(view가 Retire되면 stale이다).
    BoundBufferViewInfo bound[MaxDrawBufferViews] = {};
    BoundBufferViewInfo written[MaxDrawBufferViews] = {};
    const BufferViewRecord* views[MaxDrawBufferViews] = {};
    const BufferViewRecord* writeViews[MaxDrawBufferViews] = {};
    for (uint32 slot = 0; slot < MaxDrawBufferViews; ++slot) {
        views[slot] = bufferViews_.Find(boundViews_[slot].slot);
        if (views[slot] != nullptr) {
            bound[slot] = {true, views[slot]->kind, views[slot]->shaderType, views[slot]->stride};
        }

        writeViews[slot] = bufferViews_.Find(boundWriteViews_[slot].slot);
        if (writeViews[slot] != nullptr) {
            written[slot] = {true, writeViews[slot]->kind, writeViews[slot]->shaderType,
                             writeViews[slot]->stride};
        }
    }

    if (!DrawBufferSlotsSatisfied(pipeline->bufferSlots, bound) ||
        !DrawBufferSlotsSatisfied(pipeline->writeSlots, written)) {
        return false;
    }

    // 텍스처로 쓰는 slot마다 쓰기 텍스처 view가 묶여야 한다.
    const TextureRecord* writeTextures[MaxDrawBufferViews] = {};
    for (uint32 slot = 0; slot < MaxDrawBufferViews; ++slot) {
        if ((pipeline->writeTextures & (1u << slot)) == 0) {
            continue;
        }

        writeTextures[slot] = textures_.Find(boundWriteTextures_[slot].slot);
        if (writeTextures[slot] == nullptr) {
            return false;
        }
    }

    // 상수 버퍼를 푼다(9.11절 4항). 선언 크기보다 작거나 없으면 그리지 않는다. 동적 binding은
    // 버퍼(VkBuffer)가 바뀔 때만, 일반 binding은 구간이 바뀔 때도 set을 다시 쓴다. 그 밖은 같은
    // set을 새 동적 offset으로 다시 묶는다.
    VkBuffer constantBuffers[MaxPipelineBindings] = {};
    VkDeviceSize constantOffsets[MaxPipelineBindings] = {};
    bool constantsChanged = false;
    bool dynamicConstants = false;
    for (uint32 index = 0; index < pipeline->bindingCount; ++index) {
        const PipelineBinding& binding = pipeline->bindings[index];
        if (binding.source != BindingSource::ConstantBuffer) {
            continue;
        }

        uint32 bytes = 0;
        constantBuffers[index] =
            ResolveConstant(binding.stage, binding.slot, constantOffsets[index], bytes);
        if (constantBuffers[index] == VK_NULL_HANDLE || bytes < binding.range) {
            return false;
        }

        const bool dynamic = binding.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        dynamicConstants = dynamicConstants || dynamic;
        constantsChanged = constantsChanged ||
                           writtenConstantBuffers_[index] != constantBuffers[index] ||
                           (!dynamic && writtenConstantOffsets_[index] != constantOffsets[index]);
    }

    const auto bindSets = [&]() noexcept {
        for (uint32 set = 0; set < 2; ++set) {
            if ((pipeline->setMask & (1u << set)) == 0) {
                continue;
            }

            uint32 offsets[MaxPipelineBindings] = {};
            uint32 offsetCount = 0;
            for (uint32 index = 0; index < pipeline->bindingCount; ++index) {
                const PipelineBinding& binding = pipeline->bindings[index];
                if (binding.set == set &&
                    binding.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) {
                    offsets[offsetCount++] = static_cast<uint32>(constantOffsets[index]);
                }
            }

            functions_.vkCmdBindDescriptorSets(frame_, bindPoint, pipeline->layout, set, 1,
                                               &currentSets_[set], offsetCount, offsets);
        }
    };
    if (!descriptorsDirty_ && !constantsChanged) {
        if (dynamicConstants) {
            bindSets();
        }

        return true;
    }

    VkDescriptorImageInfo images[MaxPipelineBindings] = {};
    VkDescriptorBufferInfo buffers[MaxPipelineBindings] = {};
    VkBufferView texelViews[MaxPipelineBindings] = {};
    VkWriteDescriptorSetAccelerationStructureKHR structures[MaxPipelineBindings] = {};
    VkWriteDescriptorSet writes[MaxPipelineBindings] = {};
    for (uint32 set = 0; set < 2; ++set) {
        if ((pipeline->setMask & (1u << set)) == 0) {
            continue;
        }

        auto allocated = AllocateFrameSet(pipeline->setLayouts[set]);
        if (!allocated) {
            return false;
        }

        uint32 count = 0;
        for (uint32 index = 0; index < pipeline->bindingCount; ++index) {
            const PipelineBinding& binding = pipeline->bindings[index];
            if (binding.set != set) {
                continue;
            }

            VkWriteDescriptorSet& write = writes[count];
            write = {};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = allocated.Value();
            write.dstBinding = binding.binding;
            write.descriptorCount = 1;
            write.descriptorType = binding.type;
            if (binding.source == BindingSource::Texture) {
                const TextureRecord* texture = BoundTexture(binding.stage, binding);
                if (texture == nullptr) {
                    return false;
                }

                // 깊이·스텐실 이미지는 DEPTH_STENCIL_READ_ONLY에서 읽는다(LayoutFor와 같은 기준).
                const bool depthStencil =
                    (texture->aspect & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) !=
                    0;
                images[count] = {VK_NULL_HANDLE, texture->view,
                                 depthStencil ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                              : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                write.pImageInfo = &images[count];
            } else if (binding.source == BindingSource::Sampler ||
                       binding.source == BindingSource::SharedSampler) {
                // 준 값, 없으면 짝 텍스처의 샘플러다.
                VkSampler sampler = boundSamplers_[binding.stage][binding.binding];
                if (sampler == VK_NULL_HANDLE) {
                    const TextureRecord* texture = SamplerTexture(binding.stage, binding.pair);
                    sampler = texture != nullptr ? texture->sampler : VK_NULL_HANDLE;
                }

                images[count] = {sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
                write.pImageInfo = &images[count];
            } else if (binding.source == BindingSource::ConstantBuffer) {
                const bool dynamic = binding.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                buffers[count] = {constantBuffers[index], dynamic ? 0 : constantOffsets[index],
                                  binding.range};
                write.pBufferInfo = &buffers[count];
                writtenConstantBuffers_[index] = constantBuffers[index];
                writtenConstantOffsets_[index] = constantOffsets[index];
            } else if (binding.source == BindingSource::WritableTexture) {
                images[count] = {VK_NULL_HANDLE, writeTextures[binding.slot]->view,
                                 VK_IMAGE_LAYOUT_GENERAL};
                write.pImageInfo = &images[count];
            } else {
                const BufferViewRecord* view = binding.source == BindingSource::WritableBufferView
                                                   ? writeViews[binding.slot]
                                                   : views[binding.slot];
                if (binding.type == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER ||
                    binding.type == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER) {
                    texelViews[count] = view->view;
                    write.pTexelBufferView = &texelViews[count];
                } else if (binding.type == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) {
                    structures[count] = {};
                    structures[count].sType =
                        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
                    structures[count].accelerationStructureCount = 1;
                    structures[count].pAccelerationStructures = &view->structure;
                    write.pNext = &structures[count];
                } else {
                    buffers[count] = {view->buffer, view->offset, view->range};
                    write.pBufferInfo = &buffers[count];
                }
            }

            ++count;
        }

        functions_.vkUpdateDescriptorSets(device_, count, writes, 0, nullptr);
        currentSets_[set] = allocated.Value();
    }

    bindSets();
    descriptorsDirty_ = false;
    return true;
}

} // namespace rocks::graphics::vulkan
