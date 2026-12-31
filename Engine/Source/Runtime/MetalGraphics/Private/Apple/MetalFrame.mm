#include "MetalDeviceImpl.h"

#include <Graphics/ConstantBuffer.h>
#include <Graphics/EmptyPass.h>
#include <Platform/Memory.h>

// 프레임·패스 시작과 제출, 명령 기록(CommandContext)이다. 기록은 command buffer 하나에 render
// encoder(그리기)와 blit encoder(복사)를 번갈아 연다. render encoder를 다시 열 때는 앞 내용을
// Load로 잇는다. 상태는 그리기마다 모두 건다(PrepareDraw) — encoder가 바뀌어도 상태를 잃지 않는다.
namespace rocks::graphics::metal {

namespace {

MTLLoadAction LoadOf(LoadAction action) noexcept {
    switch (action) {
    case LoadAction::Load:
        return MTLLoadActionLoad;
    case LoadAction::Clear:
        return MTLLoadActionClear;
    case LoadAction::DontCare:
        break;
    }

    return MTLLoadActionDontCare;
}

// 단계 순서(ConstantBufferStageIndex)다.
constexpr uint32 VertexStage = 0;
constexpr uint32 PixelStage = 1;
constexpr uint32 ComputeStage = 2;

// ApplyConstants·ApplySlots가 자원을 거는 encoder 감쌈이다. render는 VS·PS, compute는 CS만 받는다.
struct RenderBinder {
    id<MTLRenderCommandEncoder> encoder;

    static bool Accepts(uint32 stage) noexcept {
        return stage == VertexStage || stage == PixelStage;
    }

    void Bytes(uint32 stage, const void* data, NSUInteger length, NSUInteger index) const noexcept {
        if (stage == VertexStage) {
            [encoder setVertexBytes:data length:length atIndex:index];
        } else {
            [encoder setFragmentBytes:data length:length atIndex:index];
        }
    }

    void Buffer(uint32 stage, id<MTLBuffer> buffer, NSUInteger offset,
                NSUInteger index) const noexcept {
        if (stage == VertexStage) {
            [encoder setVertexBuffer:buffer offset:offset atIndex:index];
        } else {
            [encoder setFragmentBuffer:buffer offset:offset atIndex:index];
        }
    }

    void Texture(uint32 stage, id<MTLTexture> texture, NSUInteger index) const noexcept {
        if (stage == VertexStage) {
            [encoder setVertexTexture:texture atIndex:index];
        } else {
            [encoder setFragmentTexture:texture atIndex:index];
        }
    }

    void Sampler(uint32 stage, id<MTLSamplerState> sampler, NSUInteger index) const noexcept {
        if (stage == VertexStage) {
            [encoder setVertexSamplerState:sampler atIndex:index];
        } else {
            [encoder setFragmentSamplerState:sampler atIndex:index];
        }
    }
};

struct ComputeBinder {
    id<MTLComputeCommandEncoder> encoder;

    static bool Accepts(uint32 stage) noexcept {
        return stage == ComputeStage;
    }

    void Bytes(uint32, const void* data, NSUInteger length, NSUInteger index) const noexcept {
        [encoder setBytes:data length:length atIndex:index];
    }

    void Buffer(uint32, id<MTLBuffer> buffer, NSUInteger offset, NSUInteger index) const noexcept {
        [encoder setBuffer:buffer offset:offset atIndex:index];
    }

    void Texture(uint32, id<MTLTexture> texture, NSUInteger index) const noexcept {
        [encoder setTexture:texture atIndex:index];
    }

    void Sampler(uint32, id<MTLSamplerState> sampler, NSUInteger index) const noexcept {
        [encoder setSamplerState:sampler atIndex:index];
    }
};

} // namespace

Result<CommandContext*> MetalDevice::BeginFrame(const SwapChainPassDesc& desc) noexcept {
    const SwapChainHandle handle = desc.swapChain;
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<CommandContext*>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return Result<CommandContext*>::Failure(ErrorCode::StaleHandle);
    }

    if (recording_) {
        return Result<CommandContext*>::Failure(ErrorCode::Busy);
    }

    if (timeline_.IsLost()) {
        return Result<CommandContext*>::Failure(ErrorCode::Destroyed);
    }

    // present 뒤 drawable 내용은 정의되지 않는다. 이어 그리기는 그리는 중인 프레임만 받는다.
    if (desc.load == LoadAction::Load && !record->frameOpen) {
        Diagnostic message;
        message.Text("swap chain load without a frame drawn since its present");
        auto rejected = Reject(message);
        return Result<CommandContext*>::Failure(rejected.Error());
    }

    if (!record->drawable) {
        @autoreleasepool {
            record->drawable =
                ObjRef<id<CAMetalDrawable>>::Retain([record->layer.Get() nextDrawable]);
        }

        if (!record->drawable) {
            record->broken = true;
            return FailWith<CommandContext*>("CAMetalLayer nextDrawable returned no drawable");
        }

        record->broken = false;
    }

    // Raw는 같은 drawable을 부호화 없이 쓰는 view에 그린다. HDR 색 공간은 layer 형식이 이미
    // 부호화하지 않으므로 drawable에 바로 그린다.
    const bool rawView =
        desc.encoding == SwapChainEncoding::Raw && record->colorSpace == SwapChainColorSpace::Srgb;
    if (rawView && !record->rawView) {
        @autoreleasepool {
            record->rawView = ObjRef<id<MTLTexture>>::Adopt([[record->drawable.Get() texture]
                newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm]);
        }

        if (!record->rawView) {
            return FailWith<CommandContext*>("newTextureViewWithPixelFormat (swap chain)");
        }
    }

    Target target;
    target.width = record->width;
    target.height = record->height;
    target.colorCount = 1;
    target.format = SwapChainPassFormat(desc.encoding, record->colorSpace);
    target.swapChain = true;
    @autoreleasepool {
        MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
        MTLRenderPassColorAttachmentDescriptor* color =
            [[pass colorAttachments] objectAtIndexedSubscript:0];
        [color setTexture:rawView ? record->rawView.Get() : [record->drawable.Get() texture]];
        [color setLoadAction:LoadOf(desc.load)];
        [color setStoreAction:MTLStoreActionStore];
        [color setClearColor:MTLClearColorMake(desc.clear.r, desc.clear.g, desc.clear.b,
                                               desc.clear.a)];
        auto begun = BeginRecording(target, pass);
        if (!begun) {
            return Result<CommandContext*>::Failure(begun.Error());
        }
    }

    presentTarget_ = handle;
    presentOnEnd_ = desc.present;
    record->frameOpen = true;
    return Result<CommandContext*>::Success(this);
}

Result<CommandContext*> MetalDevice::BeginPass(const PassDesc& pass) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<CommandContext*>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    const auto fail = [this](ErrorCode code, const char* message) noexcept {
        auto assigned = lastError_.TryAssign(StringView(message, platform::CStringLength(message)));
        (void)assigned;
        return Result<CommandContext*>::Failure(code);
    };
    if (pass.queue != QueueKind::Graphics) {
        return fail(ErrorCode::Unsupported, "the Metal device has no async compute queue yet");
    }

    if (pass.colorCount > MaxColorTargets) {
        return fail(ErrorCode::InvalidArgument,
                    "pass has more color attachments than MaxColorTargets");
    }

    if (pass.colorCount > caps_.limits.colorAttachments) {
        return fail(ErrorCode::Unsupported,
                    "pass has more color attachments than the device supports");
    }

    const char* emptyDetail = nullptr;
    if (auto empty = CheckEmptyPass(caps_.limits, pass.emptyExtent,
                                    pass.colorCount != 0 || !pass.depth.texture.IsNull(),
                                    emptyDetail);
        !empty) {
        return fail(empty.Error(), emptyDetail);
    }

    // attachment 확인: 살아 있는 텍스처, view 아님, 용도, 같은 크기·표본 수, 중복 없음.
    Target target;
    bool sized = false;
    const auto check = [&](TextureHandle handle, bool depth, uint32 mip,
                           uint32 slice) noexcept -> ErrorCode {
        const TextureRecord* record = textures_.Find(handle.slot);
        if (record == nullptr) {
            return ErrorCode::StaleHandle;
        }

        if (record->view || (depth ? !record->depthTarget : !record->renderTarget) ||
            !IsAttachmentInRange(record->dimension, record->depth, record->mipLevels,
                                 record->slices, mip, slice)) {
            return ErrorCode::InvalidArgument;
        }

        const uint32 mipWidth = MipExtent(record->width, mip);
        const uint32 mipHeight = MipExtent(record->height, mip);
        if (sized && (mipWidth != target.width || mipHeight != target.height ||
                      record->sampleCount != target.sampleCount)) {
            return ErrorCode::InvalidArgument;
        }

        target.width = mipWidth;
        target.height = mipHeight;
        target.sampleCount = record->sampleCount;
        sized = true;
        return ErrorCode::None;
    };
    for (uint32 index = 0; index < pass.colorCount; ++index) {
        const ErrorCode checked = check(pass.colors[index].texture, false,
                                        pass.colors[index].mipLevel, pass.colors[index].slice);
        if (checked != ErrorCode::None) {
            return fail(checked, "color attachment is stale, not a render target, a view or of a "
                                 "different size");
        }

        for (uint32 other = 0; other < index; ++other) {
            if (pass.colors[other].texture == pass.colors[index].texture &&
                pass.colors[other].mipLevel == pass.colors[index].mipLevel &&
                pass.colors[other].slice == pass.colors[index].slice) {
                return fail(ErrorCode::InvalidArgument,
                            "color attachment appears twice in the pass");
            }
        }
    }

    const bool hasDepth = !pass.depth.texture.IsNull();
    if (hasDepth) {
        const ErrorCode checked =
            check(pass.depth.texture, true, pass.depth.mipLevel, pass.depth.slice);
        if (checked != ErrorCode::None) {
            return fail(checked, "depth attachment is stale, not a depth target, a view or of a "
                                 "different size");
        }
    }

    // resolve 대상: MSAA attachment의 1표본 RenderTarget, 같은 형식·크기, view 아님, 겹침 없음.
    for (uint32 index = 0; index < pass.colorCount; ++index) {
        const TextureHandle resolve = pass.colors[index].resolveTarget;
        if (resolve.IsNull()) {
            continue;
        }

        const TextureRecord* source = textures_.Find(pass.colors[index].texture.slot);
        const TextureRecord* resolved = textures_.Find(resolve.slot);
        if (resolved == nullptr) {
            return Result<CommandContext*>::Failure(ErrorCode::StaleHandle);
        }

        bool overlaps = resolve == pass.depth.texture;
        for (uint32 other = 0; other < pass.colorCount; ++other) {
            overlaps = overlaps || pass.colors[other].texture == resolve ||
                       (other != index && pass.colors[other].resolveTarget == resolve);
        }

        const uint32 resolveMip = pass.colors[index].resolveMipLevel;
        const uint32 resolveSlice = pass.colors[index].resolveSlice;
        if (source->sampleCount < 2 || resolved->view || !resolved->renderTarget ||
            resolved->sampleCount != 1 || resolved->format != source->format ||
            resolved->dimension == TextureDimension::Texture3D ||
            !IsAttachmentInRange(resolved->dimension, resolved->depth, resolved->mipLevels,
                                 resolved->slices, resolveMip, resolveSlice) ||
            MipExtent(resolved->width, resolveMip) != source->width ||
            MipExtent(resolved->height, resolveMip) != source->height || overlaps) {
            return fail(ErrorCode::InvalidArgument,
                        "resolve target needs an MSAA color attachment and a distinct "
                        "single-sample render target of the same format and size");
        }
    }

    if (recording_) {
        return Result<CommandContext*>::Failure(ErrorCode::Busy);
    }

    if (timeline_.IsLost()) {
        return Result<CommandContext*>::Failure(ErrorCode::Destroyed);
    }

    target.colorCount = pass.colorCount;
    @autoreleasepool {
        MTLRenderPassDescriptor* descriptor = [MTLRenderPassDescriptor renderPassDescriptor];
        for (uint32 index = 0; index < pass.colorCount; ++index) {
            const ColorAttachment& attachment = pass.colors[index];
            const TextureRecord* record = textures_.Find(attachment.texture.slot);
            MTLRenderPassColorAttachmentDescriptor* color =
                [[descriptor colorAttachments] objectAtIndexedSubscript:index];
            [color setTexture:record->texture.Get()];
            [color setLevel:attachment.mipLevel];
            if (record->dimension == TextureDimension::Texture3D) {
                [color setDepthPlane:attachment.slice];
            } else {
                [color setSlice:attachment.slice];
            }

            [color setLoadAction:LoadOf(attachment.load)];
            const ClearColor clear = ResolveClearColor(record->format, attachment.clear);
            [color setClearColor:MTLClearColorMake(clear.r, clear.g, clear.b, clear.a)];
            // render encoder를 다시 열 수 있으므로(blit 사이) 늘 저장한다.
            const TextureRecord* resolved = textures_.Find(attachment.resolveTarget.slot);
            if (resolved != nullptr) {
                [color setResolveTexture:resolved->texture.Get()];
                [color setResolveLevel:attachment.resolveMipLevel];
                [color setResolveSlice:attachment.resolveSlice];
                [color setStoreAction:MTLStoreActionStoreAndMultisampleResolve];
            } else {
                [color setStoreAction:MTLStoreActionStore];
            }

            target.colors[index] = attachment.texture;
        }

        if (pass.colorCount != 0) {
            const TextureRecord* first = textures_.Find(pass.colors[0].texture.slot);
            target.format = first->format;
            target.texture = pass.colors[0].texture;
        }

        if (hasDepth) {
            const TextureRecord* depth = textures_.Find(pass.depth.texture.slot);
            const bool readOnly = pass.depth.readOnly;
            target.depth = pass.depth.texture;
            target.depthReadOnly = readOnly;
            target.hasStencil = GetPixelFormatInfo(depth->format).stencilBits != 0;
            MTLRenderPassDepthAttachmentDescriptor* attachment = [descriptor depthAttachment];
            [attachment setTexture:depth->texture.Get()];
            [attachment setLevel:pass.depth.mipLevel];
            [attachment setSlice:pass.depth.slice];
            [attachment setLoadAction:readOnly ? MTLLoadActionLoad : LoadOf(pass.depth.depthLoad)];
            [attachment setStoreAction:MTLStoreActionStore];
            [attachment setClearDepth:pass.depth.clearDepth];
            if (target.hasStencil) {
                MTLRenderPassStencilAttachmentDescriptor* stencil = [descriptor stencilAttachment];
                [stencil setTexture:depth->texture.Get()];
                [stencil setLevel:pass.depth.mipLevel];
                [stencil setSlice:pass.depth.slice];
                [stencil
                    setLoadAction:readOnly ? MTLLoadActionLoad : LoadOf(pass.depth.stencilLoad)];
                [stencil setStoreAction:MTLStoreActionStore];
                [stencil setClearStencil:pass.depth.clearStencil];
            }
        }

        auto begun = BeginRecording(target, descriptor);
        if (!begun) {
            return Result<CommandContext*>::Failure(begun.Error());
        }
    }

    presentTarget_ = {};
    presentOnEnd_ = false;
    return Result<CommandContext*>::Success(this);
}

// 패스 상태를 처음부터 둔다(잠금 안). attachment가 있으면 render encoder를 바로 열어 clear를
// 실행한다.
Result<void> MetalDevice::BeginRecording(const Target& target,
                                         MTLRenderPassDescriptor* pass) noexcept {
    frameCommands_ = ObjRef<id<MTLCommandBuffer>>::Retain([queue_.Get() commandBuffer]);
    if (!frameCommands_) {
        return Fail("MTLCommandQueue commandBuffer");
    }

    passDescriptor_ = ObjRef<MTLRenderPassDescriptor*>::Retain(pass);
    renderEncoder_.Reset();
    blitEncoder_.Reset();
    computeEncoder_.Reset();
    renderOpened_ = false;
    target_ = target;
    recording_ = true;
    nativeOpen_ = false;
    markerDepth_ = 0;
    boundPipeline_ = {};
    for (BoundVertexBuffer& bound : boundVertex_) {
        bound = {};
    }

    boundIndex_ = {};
    for (uint32 slot = 0; slot < MaxDrawBufferViews; ++slot) {
        boundViews_[slot] = {};
        boundWriteViews_[slot] = {};
        boundWriteTextures_[slot] = {};
    }

    for (uint32 stage = 0; stage < ConstantBufferStageCount; ++stage) {
        for (uint32 slot = 0; slot < MaxResourceSlots; ++slot) {
            boundTextures_[stage][slot] = {};
            boundSamplers_[stage][slot] = nil;
        }

        for (BoundConstant& bound : boundConstants_[stage]) {
            bound = {};
        }
    }

    stencilReference_ = 0;
    viewport_ = {0.0, 0.0, static_cast<double>(target_.width), static_cast<double>(target_.height),
                 0.0, 1.0};
    scissor_ = {0, 0, target_.width, target_.height};
    // 그리기별 상수는 기록마다 0으로 시작한다(CommandContext::SetDrawConstants).
    platform::MemoryZero(constantValues_, sizeof(constantValues_));
    if (target_.colorCount != 0 || !target_.depth.IsNull()) {
        if (RenderEncoder() == nil) {
            recording_ = false;
            frameCommands_.Reset();
            passDescriptor_.Reset();
            return Fail("MTLCommandBuffer renderCommandEncoderWithDescriptor");
        }
    }

    return Result<void>::Success();
}

id<MTLRenderCommandEncoder> MetalDevice::RenderEncoder() noexcept {
    if (renderEncoder_) {
        return renderEncoder_.Get();
    }

    if (!passDescriptor_ || (target_.colorCount == 0 && target_.depth.IsNull())) {
        return nil;
    }

    if (blitEncoder_) {
        [blitEncoder_.Get() endEncoding];
        blitEncoder_.Reset();
    }

    if (computeEncoder_) {
        [computeEncoder_.Get() endEncoding];
        computeEncoder_.Reset();
    }

    MTLRenderPassDescriptor* pass = passDescriptor_.Get();
    if (renderOpened_) {
        // 앞 encoder가 저장한 내용을 잇는다(clear는 처음 한 번만).
        for (uint32 index = 0; index < target_.colorCount; ++index) {
            [[[pass colorAttachments] objectAtIndexedSubscript:index]
                setLoadAction:MTLLoadActionLoad];
        }

        [[pass depthAttachment] setLoadAction:MTLLoadActionLoad];
        [[pass stencilAttachment] setLoadAction:MTLLoadActionLoad];
    }

    @autoreleasepool {
        renderEncoder_ = ObjRef<id<MTLRenderCommandEncoder>>::Retain(
            [frameCommands_.Get() renderCommandEncoderWithDescriptor:pass]);
    }

    renderOpened_ = true;
    return renderEncoder_.Get();
}

id<MTLBlitCommandEncoder> MetalDevice::BlitEncoder() noexcept {
    if (renderEncoder_) {
        [renderEncoder_.Get() endEncoding];
        renderEncoder_.Reset();
    }

    if (computeEncoder_) {
        [computeEncoder_.Get() endEncoding];
        computeEncoder_.Reset();
    }

    if (!blitEncoder_) {
        @autoreleasepool {
            blitEncoder_ = ObjRef<id<MTLBlitCommandEncoder>>::Retain(
                [frameCommands_.Get() blitCommandEncoder]);
        }
    }

    return blitEncoder_.Get();
}

id<MTLComputeCommandEncoder> MetalDevice::ComputeEncoder() noexcept {
    if (renderEncoder_) {
        [renderEncoder_.Get() endEncoding];
        renderEncoder_.Reset();
    }

    if (blitEncoder_) {
        [blitEncoder_.Get() endEncoding];
        blitEncoder_.Reset();
    }

    if (!computeEncoder_) {
        @autoreleasepool {
            computeEncoder_ = ObjRef<id<MTLComputeCommandEncoder>>::Retain(
                [frameCommands_.Get() computeCommandEncoder]);
        }
    }

    return computeEncoder_.Get();
}

void MetalDevice::EndEncoders() noexcept {
    if (renderEncoder_) {
        [renderEncoder_.Get() endEncoding];
        renderEncoder_.Reset();
    }

    if (computeEncoder_) {
        [computeEncoder_.Get() endEncoding];
        computeEncoder_.Reset();
    }

    if (blitEncoder_) {
        [blitEncoder_.Get() endEncoding];
        blitEncoder_.Reset();
    }
}

Result<GpuFencePoint> MetalDevice::EndFrame() noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<GpuFencePoint>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<GpuFencePoint>::Failure(ErrorCode::InvalidArgument);
    }

    // 끝나지 않은 분리 전이는 계약 위반이다(검증 장치는 오류로 센다).
    const usize unended = splits_.Close();
    if (validation_) {
        validationErrors_ += unended;
    }

    EndEncoders();
    for (; markerDepth_ != 0; --markerDepth_) {
        [frameCommands_.Get() popDebugGroup];
    }

    recording_ = false;
    ObjRef<id<MTLCommandBuffer>> commands = Move(frameCommands_);
    passDescriptor_.Reset();
    // 이 프레임 전에 쌓인 업로드를 먼저 제출한다(같은 queue라 순서대로 실행된다).
    auto uploads = FlushUploadsLocked();
    if (!uploads) {
        AssignPendingRetires(fenceValue_);
        return Result<GpuFencePoint>::Failure(uploads.Error());
    }

    if (!presentTarget_.IsNull() && presentOnEnd_) {
        SwapChainRecord* record = swapChains_.Find(presentTarget_.slot);
        if (record != nullptr && record->drawable) {
            // command buffer가 drawable을 쥔다. 다음 프레임은 새 drawable을 얻는다.
            [commands.Get() presentDrawable:record->drawable.Get()];
            record->rawView.Reset();
            record->drawable.Reset();
            record->frameOpen = false;
            ++presents_;
        }
    }

    auto committed = CommitCommands(commands.Get());
    if (!committed) {
        AssignPendingRetires(RetainUntilDestructionFence);
        return Result<GpuFencePoint>::Failure(committed.Error());
    }

    const uint64 value = committed.Value();
    AssignPendingRetires(value);
    ProcessRetired();
    return Result<GpuFencePoint>::Success(timeline_.Point(value));
}

// --- CommandContext ---

void MetalDevice::SetPipeline(PipelineHandle handle) noexcept {
    platform::LockGuard lock(gate_);
    // 상태는 그리기 직전에 건다(PrepareDraw).
    boundPipeline_ = pipelines_.Find(handle.slot) != nullptr ? handle.slot : SlotHandle{};
}

void MetalDevice::SetVertexBuffers(uint32 firstStream,
                                   Span<const VertexBufferBinding> buffers) noexcept {
    platform::LockGuard lock(gate_);
    for (usize index = 0; index < buffers.Size(); ++index) {
        const usize stream = firstStream + index;
        if (stream >= MaxVertexStreams) {
            return;
        }

        boundVertex_[stream] = {buffers[index].buffer, buffers[index].offset};
    }
}

void MetalDevice::SetIndexBuffer(BufferHandle buffer, IndexFormat format, uint64 offset) noexcept {
    platform::LockGuard lock(gate_);
    boundIndex_ = {buffer, format, offset};
}

void MetalDevice::SetTexture(ShaderStage stage, uint32 slot, TextureHandle handle) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 stageIndex = ConstantBufferStageIndex(stage);
    if (stageIndex >= ConstantBufferStageCount || slot >= MaxResourceSlots) {
        return;
    }

    const TextureRecord* record = textures_.Find(handle.slot);
    SlotHandle bound = handle.slot;
    if (record == nullptr || !record->sampled) {
        // 그리기 때 대체 텍스처로 푼다(BoundTexture).
        bound = {};
        ++nullTextureBindings_;
    }

    boundTextures_[stageIndex][slot] = bound;
}

void MetalDevice::ClearTexture(ShaderStage stage, uint32 slot) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 stageIndex = ConstantBufferStageIndex(stage);
    if (stageIndex >= ConstantBufferStageCount || slot >= MaxResourceSlots) {
        return;
    }

    // 기록 시작 때와 같은 빈 칸이다(그리기 때 대체 텍스처로 풀고 세지 않는다).
    boundTextures_[stageIndex][slot] = {};
}

Result<void> MetalDevice::SetSampler(ShaderStage stage, uint32 slot,
                                     const SamplerDesc* sampler) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 stageIndex = ConstantBufferStageIndex(stage);
    if (!recording_ || stageIndex >= ConstantBufferStageCount || slot >= MaxResourceSlots ||
        (sampler != nullptr && !IsValidSamplerDesc(*sampler))) {
        (void)Fail("SetSampler needs a recording, a stage and slot in range and a valid sampler "
                   "description");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (sampler == nullptr) {
        boundSamplers_[stageIndex][slot] = nil;
        return Result<void>::Success();
    }

    auto made = SamplerFor(*sampler);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    boundSamplers_[stageIndex][slot] = made.Value();
    return Result<void>::Success();
}

void MetalDevice::SetBufferView(uint32 slot, BufferViewHandle handle) noexcept {
    platform::LockGuard lock(gate_);
    if (slot >= MaxDrawBufferViews) {
        return;
    }

    // 그래픽 단계는 읽기 view만 받는다. ReadWrite view와 stale handle은 slot을 비운다.
    const BufferViewRecord* view = bufferViews_.Find(handle.slot);
    const bool readable = view != nullptr && view->access == ViewAccess::Read;
    boundViews_[slot] = readable ? handle : BufferViewHandle{};
}

Result<void> MetalDevice::SetDrawConstants(Span<const uint8> bytes) noexcept {
    platform::LockGuard lock(gate_);
    const PipelineRecord* pipeline = recording_ ? pipelines_.Find(boundPipeline_) : nullptr;
    if (pipeline == nullptr || bytes.Size() != pipeline->drawConstantBytes) {
        return RejectDrawConstantSize(pipeline != nullptr, bytes.Size(),
                                      pipeline != nullptr ? pipeline->drawConstantBytes : 0u);
    }

    // 사본만 바꾼다. 그리기마다 set*Bytes가 그때의 값을 command buffer에 복사한다.
    if (bytes.Size() != 0) {
        platform::MemoryCopy(constantValues_, bytes.Data(), bytes.Size());
    }

    return Result<void>::Success();
}

void MetalDevice::SetConstantBuffer(ShaderStage stage, uint32 slot,
                                    ConstantBufferHandle buffer) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 index = ConstantBufferStageIndex(stage);
    if (index >= ConstantBufferStageCount || slot >= MaxConstantBufferSlots) {
        return;
    }

    const bool live = constantBuffers_.Find(buffer.slot) != nullptr;
    boundConstants_[index][slot] =
        live ? BoundConstant{buffer.slot, false, 0, nil} : BoundConstant{};
}

// 4 KiB 이하는 CPU 사본을 그리기마다 set*Bytes로 올린다. 넘으면 새 Shared 버퍼에 담아 이 기록이
// 끝날 때까지 살린다.
Result<void> MetalDevice::SetConstantData(ShaderStage stage, uint32 slot,
                                          Span<const uint8> bytes) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 index = ConstantBufferStageIndex(stage);
    if (!recording_ || index >= ConstantBufferStageCount || slot >= MaxConstantBufferSlots ||
        slot == RootConstantsBufferIndex || !IsValidConstantBufferBytes(bytes.Size())) {
        auto failed = Fail("SetConstantData needs a recording, a stage slot from 1 to 13 and "
                           "16-byte multiples of 16 to 65536 bytes");
        (void)failed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 size = static_cast<uint32>(bytes.Size());
    if (size <= MaxInlineBytes) {
        platform::MemoryCopy(inlineConstants_[index][slot], bytes.Data(), size);
        boundConstants_[index][slot] = BoundConstant{SlotHandle{}, true, size, nil};
        return Result<void>::Success();
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        boundConstants_[index][slot] = {};
        return reserved;
    }

    auto buffer = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
        newBufferWithBytes:bytes.Data()
                    length:size
                   options:MTLResourceStorageModeShared]);
    if (!buffer) {
        boundConstants_[index][slot] = {};
        return Fail("newBufferWithBytes (constant data)");
    }

    id<MTLBuffer> raw = buffer.Get();
    // 기록 중이므로 이 프레임의 fence 뒤에 놓인다.
    Defer(Move(buffer));
    boundConstants_[index][slot] = BoundConstant{SlotHandle{}, true, size, raw};
    return Result<void>::Success();
}

template <class Binder>
bool MetalDevice::ApplyConstants(const Binder& binder, const PipelineRecord& pipeline) noexcept {
    uint32 bytes[ConstantBufferStageCount][MaxConstantBufferSlots] = {};
    const ConstantBufferSlots& slots = pipeline.slots.constantSlots;
    for (uint32 stage = 0; stage < ConstantBufferStageCount; ++stage) {
        for (uint32 slot = 0; slot < MaxConstantBufferSlots; ++slot) {
            if ((slots.usedMask[stage] & (1u << slot)) == 0) {
                continue;
            }

            const BoundConstant& bound = boundConstants_[stage][slot];
            if (bound.data) {
                bytes[stage][slot] = bound.bytes;
            } else {
                const ConstantBufferRecord* record = constantBuffers_.Find(bound.handle);
                bytes[stage][slot] = record != nullptr ? record->bytes : 0u;
            }
        }
    }

    if (!ConstantBuffersSatisfied(slots, bytes)) {
        return false;
    }

    for (uint32 stage = 0; stage < ConstantBufferStageCount; ++stage) {
        if (!Binder::Accepts(stage)) {
            continue;
        }

        for (uint32 slot = 0; slot < MaxConstantBufferSlots; ++slot) {
            if ((slots.usedMask[stage] & (1u << slot)) == 0) {
                continue;
            }

            const BoundConstant& bound = boundConstants_[stage][slot];
            id<MTLBuffer> buffer = bound.buffer;
            if (!bound.data) {
                buffer = constantBuffers_.Find(bound.handle)->buffer.Get();
            }

            if (buffer == nil) {
                binder.Bytes(stage, inlineConstants_[stage][slot], bound.bytes, slot);
            } else {
                binder.Buffer(stage, buffer, 0, slot);
            }
        }
    }

    return true;
}

const TextureRecord* MetalDevice::ReadableTexture(uint32 stage, uint32 slot) const noexcept {
    const TextureRecord* texture =
        slot < MaxResourceSlots ? textures_.Find(boundTextures_[stage][slot]) : nullptr;
    return texture != nullptr && texture->sampled ? texture : nullptr;
}

const TextureRecord* MetalDevice::BoundTexture(uint32 stage,
                                               const PipelineSlotBinding& binding) const noexcept {
    const TextureRecord* texture = ReadableTexture(stage, binding.location);
    return texture != nullptr ? texture : textures_.Find(substitutes_.Find(binding).slot);
}

const TextureRecord* MetalDevice::SamplerTexture(uint32 stage, uint32 pair) const noexcept {
    const TextureRecord* texture = ReadableTexture(stage, pair);
    return texture != nullptr ? texture : textures_.Find(substitutes_.ForSampler().slot);
}

template <class Binder>
bool MetalDevice::ApplySlots(const Binder& binder, const PipelineRecord& pipeline) noexcept {
    for (uint32 index = 0; index < pipeline.slots.count; ++index) {
        const PipelineSlotBinding& binding = pipeline.slots.bindings[index];
        if (binding.role == PipelineSlotRole::SharedSampler &&
            boundSamplers_[ConstantBufferStageIndex(binding.stage)][binding.location] == nil) {
            return false;
        }
    }

    // 구조화 버퍼의 byte 수(SPIRV-Cross 크기 side table, Metal buffer 인덱스로 찾는다)다.
    uint32 sizes[ConstantBufferStageCount][MaxBufferSizeEntries] = {};
    for (uint32 index = 0; index < pipeline.slots.count; ++index) {
        const PipelineSlotBinding& binding = pipeline.slots.bindings[index];
        const uint32 stage = ConstantBufferStageIndex(binding.stage);
        if (stage >= ConstantBufferStageCount || !Binder::Accepts(stage)) {
            continue;
        }

        const NSUInteger location = binding.location;
        switch (binding.role) {
        case PipelineSlotRole::Texture: {
            const TextureRecord* bound = BoundTexture(stage, binding);
            if (bound == nullptr) {
                return false;
            }

            binder.Texture(stage,
                           bound->sampleView ? bound->sampleView.Get() : bound->texture.Get(),
                           location);
            break;
        }
        case PipelineSlotRole::Sampler:
        case PipelineSlotRole::SharedSampler: {
            // 준 값, 없으면 짝 텍스처 desc 샘플러다(9.13절 3항).
            id<MTLSamplerState> sampler = boundSamplers_[stage][binding.location];
            if (sampler == nil) {
                sampler = SamplerTexture(stage, binding.pair)->sampler;
            }

            binder.Sampler(stage, sampler, location);
            break;
        }
        case PipelineSlotRole::BufferView:
        case PipelineSlotRole::WritableBuffer: {
            const bool write = binding.role == PipelineSlotRole::WritableBuffer;
            const BufferViewRecord* record = bufferViews_.Find(
                (write ? boundWriteViews_[binding.slot] : boundViews_[binding.slot]).slot);
            if (record == nullptr) {
                return false;
            }

            if (record->kind == BufferViewKind::Typed) {
                binder.Texture(stage, record->texture.Get(), location);
                break;
            }

            if (location < MaxBufferSizeEntries) {
                sizes[stage][location] = static_cast<uint32>(record->bytes);
            }

            binder.Buffer(stage, record->buffer.Get(), static_cast<NSUInteger>(record->offset),
                          location);
            break;
        }
        case PipelineSlotRole::WritableTexture: {
            const TextureRecord* record = textures_.Find(boundWriteTextures_[binding.slot].slot);
            if (record == nullptr) {
                return false;
            }

            binder.Texture(stage, record->texture.Get(), location);
            break;
        }
        }
    }

    for (uint32 stage = 0; stage < ConstantBufferStageCount; ++stage) {
        if (Binder::Accepts(stage) && pipeline.sizeIndex[stage] != NoSizeIndex) {
            binder.Bytes(stage, sizes[stage], sizeof(sizes[stage]), pipeline.sizeIndex[stage]);
        }
    }

    return true;
}

bool MetalDevice::StreamsBound() const noexcept {
    const PipelineRecord* pipeline = pipelines_.Find(boundPipeline_);
    if (pipeline == nullptr) {
        return false;
    }

    for (uint32 stream = 0; stream < MaxVertexStreams; ++stream) {
        if ((pipeline->streamMask & (1u << stream)) == 0) {
            continue;
        }

        const BufferRecord* buffer = buffers_.Find(boundVertex_[stream].buffer.slot);
        if (buffer == nullptr || boundVertex_[stream].offset >= buffer->size) {
            return false;
        }
    }

    return true;
}

bool MetalDevice::BufferViewsBound() const noexcept {
    const PipelineRecord* pipeline = pipelines_.Find(boundPipeline_);
    if (pipeline == nullptr) {
        return false;
    }

    BoundBufferViewInfo bound[MaxDrawBufferViews] = {};
    for (uint32 slot = 0; slot < MaxDrawBufferViews; ++slot) {
        const BufferViewRecord* view = bufferViews_.Find(boundViews_[slot].slot);
        if (view != nullptr) {
            bound[slot] = {true, view->kind, view->shaderType, view->stride};
        }
    }

    return DrawBufferSlotsSatisfied(pipeline->bufferSlots, bound);
}

id<MTLRenderCommandEncoder> MetalDevice::PrepareDraw(bool indexed) noexcept {
    PipelineRecord* pipeline = pipelines_.Find(boundPipeline_);
    if (!recording_ || pipeline == nullptr || (target_.colorCount == 0 && target_.depth.IsNull()) ||
        !StreamsBound() || !BufferViewsBound() ||
        (target_.depthReadOnly && pipeline->writesDepthStencil) ||
        pipeline->sampleCount != target_.sampleCount) {
        return nil;
    }

    const BufferRecord* index = buffers_.Find(boundIndex_.buffer.slot);
    if (indexed && (index == nullptr || boundIndex_.offset >= index->size)) {
        return nil;
    }

    id<MTLRenderPipelineState> state = pipeline->compute ? nil : PipelineStateFor(*pipeline);
    id<MTLRenderCommandEncoder> encoder = state != nil ? RenderEncoder() : nil;
    const RenderBinder binder{encoder};
    if (encoder == nil || !ApplyConstants(binder, *pipeline) || !ApplySlots(binder, *pipeline)) {
        return nil;
    }

    [encoder setRenderPipelineState:state];
    [encoder setDepthStencilState:pipeline->depthStencil.Get()];
    [encoder setStencilReferenceValue:stencilReference_];
    [encoder setCullMode:pipeline->cull];
    // 앞면은 화면 반시계다(D3D12 FrontCounterClockwise와 같은 뜻). Metal NDC는 D3D처럼 y가 위라
    // SPIR-V 경로가 y를 뒤집지 않아도 화면 감김이 같다.
    [encoder setFrontFacingWinding:MTLWindingCounterClockwise];
    [encoder setDepthBias:pipeline->depthBias
               slopeScale:pipeline->depthBiasSlope
                    clamp:pipeline->depthBiasClamp];
    [encoder setDepthClipMode:pipeline->depthClamp ? MTLDepthClipModeClamp : MTLDepthClipModeClip];
    [encoder setTriangleFillMode:pipeline->fill];
    [encoder setViewport:viewport_];
    // scissor는 대상 안이어야 한다(Metal 검증).
    MTLScissorRect scissor = scissor_;
    scissor.x = scissor.x < target_.width ? scissor.x : target_.width;
    scissor.y = scissor.y < target_.height ? scissor.y : target_.height;
    scissor.width =
        scissor.width < target_.width - scissor.x ? scissor.width : target_.width - scissor.x;
    scissor.height =
        scissor.height < target_.height - scissor.y ? scissor.height : target_.height - scissor.y;
    [encoder setScissorRect:scissor];
    for (uint32 stream = 0; stream < MaxVertexStreams; ++stream) {
        if ((pipeline->streamMask & (1u << stream)) == 0) {
            continue;
        }

        const BufferRecord* buffer = buffers_.Find(boundVertex_[stream].buffer.slot);
        [encoder setVertexBuffer:buffer->buffer.Get()
                          offset:static_cast<NSUInteger>(boundVertex_[stream].offset)
                         atIndex:VertexBufferTop - stream];
    }

    [encoder setVertexBytes:constantValues_
                     length:sizeof(constantValues_)
                    atIndex:RootConstantsBufferIndex];
    [encoder setFragmentBytes:constantValues_
                       length:sizeof(constantValues_)
                      atIndex:RootConstantsBufferIndex];
    return encoder;
}

void MetalDevice::Draw(uint32 vertexCount, uint32 instanceCount, uint32 firstVertex) noexcept {
    platform::LockGuard lock(gate_);
    id<MTLRenderCommandEncoder> encoder = PrepareDraw(false);
    if (encoder == nil) {
        ++ignoredDraws_;
        return;
    }

    if (vertexCount == 0 || instanceCount == 0) {
        return;
    }

    [encoder drawPrimitives:pipelines_.Find(boundPipeline_)->primitive
                vertexStart:firstVertex
                vertexCount:vertexCount
              instanceCount:instanceCount];
}

void MetalDevice::DrawIndexed(uint32 indexCount, uint32 instanceCount, uint32 firstIndex) noexcept {
    platform::LockGuard lock(gate_);
    id<MTLRenderCommandEncoder> encoder = PrepareDraw(true);
    if (encoder == nil) {
        ++ignoredDraws_;
        return;
    }

    if (indexCount == 0 || instanceCount == 0) {
        return;
    }

    const bool wide = boundIndex_.format == IndexFormat::UInt32;
    const uint64 offset = boundIndex_.offset + static_cast<uint64>(firstIndex) * (wide ? 4u : 2u);
    [encoder drawIndexedPrimitives:pipelines_.Find(boundPipeline_)->primitive
                        indexCount:indexCount
                         indexType:wide ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16
                       indexBuffer:buffers_.Find(boundIndex_.buffer.slot)->buffer.Get()
                 indexBufferOffset:static_cast<NSUInteger>(offset)
                     instanceCount:instanceCount];
}

id<MTLBuffer> MetalDevice::IndirectArguments(BufferHandle arguments, uint64 offset,
                                             uint64 bytes) noexcept {
    const BufferRecord* record = buffers_.Find(arguments.slot);
    if (record == nullptr || !HasAnyBufferUsage(record->desc.usage, BufferUsage::Indirect) ||
        offset % 4 != 0 || offset > record->size || record->size - offset < bytes) {
        return nil;
    }

    return record->buffer.Get();
}

void MetalDevice::DrawIndirect(BufferHandle arguments, uint64 offset) noexcept {
    platform::LockGuard lock(gate_);
    id<MTLBuffer> buffer = IndirectArguments(arguments, offset, sizeof(DrawIndirectArguments));
    id<MTLRenderCommandEncoder> encoder = buffer != nil ? PrepareDraw(false) : nil;
    if (encoder == nil) {
        ++ignoredDraws_;
        return;
    }

    [encoder drawPrimitives:pipelines_.Find(boundPipeline_)->primitive
              indirectBuffer:buffer
        indirectBufferOffset:static_cast<NSUInteger>(offset)];
}

void MetalDevice::DrawIndexedIndirect(BufferHandle arguments, uint64 offset) noexcept {
    platform::LockGuard lock(gate_);
    id<MTLBuffer> buffer =
        IndirectArguments(arguments, offset, sizeof(DrawIndexedIndirectArguments));
    id<MTLRenderCommandEncoder> encoder = buffer != nil ? PrepareDraw(true) : nil;
    if (encoder == nil) {
        ++ignoredDraws_;
        return;
    }

    const bool wide = boundIndex_.format == IndexFormat::UInt32;
    [encoder drawIndexedPrimitives:pipelines_.Find(boundPipeline_)->primitive
                         indexType:wide ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16
                       indexBuffer:buffers_.Find(boundIndex_.buffer.slot)->buffer.Get()
                 indexBufferOffset:static_cast<NSUInteger>(boundIndex_.offset)
                    indirectBuffer:buffer
              indirectBufferOffset:static_cast<NSUInteger>(offset)];
}

id<MTLComputeCommandEncoder> MetalDevice::PrepareDispatch() noexcept {
    const PipelineRecord* pipeline = pipelines_.Find(boundPipeline_);
    if (!recording_ || pipeline == nullptr || !pipeline->compute || !BufferViewsBound()) {
        return nil;
    }

    // 쓰기 slot마다 맞는 view가 묶여야 한다(D3D11 PrepareDispatch와 같은 판정).
    BoundBufferViewInfo written[MaxDrawBufferViews] = {};
    for (uint32 slot = 0; slot < MaxDrawBufferViews; ++slot) {
        const BufferViewRecord* view = bufferViews_.Find(boundWriteViews_[slot].slot);
        if (view != nullptr) {
            written[slot] = {true, view->kind, view->shaderType, view->stride};
        }

        if ((pipeline->writeTextures & (1u << slot)) != 0 &&
            textures_.Find(boundWriteTextures_[slot].slot) == nullptr) {
            return nil;
        }
    }

    if (!DrawBufferSlotsSatisfied(pipeline->writeSlots, written)) {
        return nil;
    }

    id<MTLComputeCommandEncoder> encoder = ComputeEncoder();
    const ComputeBinder binder{encoder};
    if (encoder == nil || !ApplyConstants(binder, *pipeline) || !ApplySlots(binder, *pipeline)) {
        return nil;
    }

    [encoder setComputePipelineState:pipeline->computeState.Get()];
    [encoder setBytes:constantValues_
               length:sizeof(constantValues_)
              atIndex:RootConstantsBufferIndex];
    return encoder;
}

void MetalDevice::Dispatch(uint32 groupCountX, uint32 groupCountY, uint32 groupCountZ) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 counts[3] = {groupCountX, groupCountY, groupCountZ};
    for (uint32 axis = 0; axis < 3; ++axis) {
        if (counts[axis] > caps_.limits.computeGroupCount[axis]) {
            ++ignoredDraws_;
            return;
        }
    }

    id<MTLComputeCommandEncoder> encoder = PrepareDispatch();
    if (encoder == nil) {
        ++ignoredDraws_;
        return;
    }

    if (groupCountX == 0 || groupCountY == 0 || groupCountZ == 0) {
        return;
    }

    [encoder dispatchThreadgroups:MTLSizeMake(groupCountX, groupCountY, groupCountZ)
            threadsPerThreadgroup:pipelines_.Find(boundPipeline_)->threads];
}

void MetalDevice::DispatchIndirect(BufferHandle arguments, uint64 offset) noexcept {
    platform::LockGuard lock(gate_);
    id<MTLBuffer> buffer = IndirectArguments(arguments, offset, sizeof(DispatchIndirectArguments));
    id<MTLComputeCommandEncoder> encoder = buffer != nil ? PrepareDispatch() : nil;
    if (encoder == nil) {
        ++ignoredDraws_;
        return;
    }

    [encoder dispatchThreadgroupsWithIndirectBuffer:buffer
                               indirectBufferOffset:static_cast<NSUInteger>(offset)
                              threadsPerThreadgroup:pipelines_.Find(boundPipeline_)->threads];
}

void MetalDevice::SetWritableBufferView(uint32 slot, BufferViewHandle view) noexcept {
    platform::LockGuard lock(gate_);
    if (slot >= MaxDrawBufferViews) {
        return;
    }

    const BufferViewRecord* record = bufferViews_.Find(view.slot);
    const bool writable = record != nullptr && record->access == ViewAccess::ReadWrite;
    boundWriteViews_[slot] = writable ? view : BufferViewHandle{};
    // 쓰기 slot은 버퍼·텍스처가 같은 번호 공간이다(나중에 묶은 하나만 남는다).
    boundWriteTextures_[slot] = {};
}

void MetalDevice::SetWritableTexture(uint32 slot, TextureHandle view) noexcept {
    platform::LockGuard lock(gate_);
    if (slot >= MaxDrawBufferViews) {
        return;
    }

    const TextureRecord* record = textures_.Find(view.slot);
    const bool writable = record != nullptr && record->writable;
    boundWriteTextures_[slot] = writable ? view : TextureHandle{};
    boundWriteViews_[slot] = {};
}

void MetalDevice::SetViewport(const Viewport& viewport) noexcept {
    if (viewport.width <= 0.0f || viewport.height <= 0.0f) {
        return;
    }

    platform::LockGuard lock(gate_);
    viewport_ = {viewport.x,      viewport.y,        viewport.width,
                 viewport.height, viewport.minDepth, viewport.maxDepth};
}

void MetalDevice::SetScissor(const ScissorRect& scissor) noexcept {
    platform::LockGuard lock(gate_);
    scissor_ = {scissor.x, scissor.y, scissor.width, scissor.height};
}

void MetalDevice::SetStencilReference(uint32 reference) noexcept {
    platform::LockGuard lock(gate_);
    stencilReference_ = reference;
}

// D3D11처럼 Metal 드라이버가 자원 hazard를 추적한다(기본 hazard tracking). 명시 전이를 낮출 곳이
// 없다.
void MetalDevice::Transition(Span<const ResourceTransition> transitions) noexcept {
    (void)transitions;
}

SplitTransition MetalDevice::BeginTransitions(Span<const ResourceTransition> transitions) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return {};
    }

    return splits_.Begin(transitions);
}

void MetalDevice::EndTransitions(SplitTransition split,
                                 Span<const ResourceTransition> transitions) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return;
    }

    const SplitEndResult ended = splits_.End(split, transitions);
    if (ended == SplitEndResult::Unknown) {
        ++ignoredDraws_;
    } else if (ended == SplitEndResult::Mismatch && validation_) {
        ++validationErrors_;
    }
}

Result<void> MetalDevice::CopyBuffer(BufferHandle destination, uint64 destinationOffset,
                                     BufferHandle source, uint64 sourceOffset,
                                     uint64 size) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BufferRecord* to = buffers_.Find(destination.slot);
    const BufferRecord* from = buffers_.Find(source.slot);
    if (to == nullptr || from == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (size == 0 || destination == source || destinationOffset % 4 != 0 || sourceOffset % 4 != 0 ||
        size % 4 != 0 || destinationOffset > to->size || to->size - destinationOffset < size ||
        sourceOffset > from->size || from->size - sourceOffset < size) {
        auto failed =
            Fail("buffer copy range is empty, out of range, unaligned or within one buffer");
        (void)failed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    id<MTLBlitCommandEncoder> blit = BlitEncoder();
    if (blit == nil) {
        return Fail("MTLCommandBuffer blitCommandEncoder");
    }

    [blit copyFromBuffer:from->buffer.Get()
             sourceOffset:static_cast<NSUInteger>(sourceOffset)
                 toBuffer:to->buffer.Get()
        destinationOffset:static_cast<NSUInteger>(destinationOffset)
                     size:static_cast<NSUInteger>(size)];
    return Result<void>::Success();
}

Result<void> MetalDevice::CopyTexture(TextureHandle destination, TextureHandle source) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureRecord* to = textures_.Find(destination.slot);
    const TextureRecord* from = textures_.Find(source.slot);
    if (to == nullptr || from == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const auto attached = [this](TextureHandle handle) noexcept {
        for (uint32 index = 0; index < target_.colorCount; ++index) {
            if (target_.colors[index] == handle) {
                return true;
            }
        }

        return handle == target_.depth;
    };
    const PixelFormatInfo& info = GetPixelFormatInfo(from->format);
    if (destination == source || to->view || from->view || to->width != from->width ||
        to->height != from->height || to->format != from->format || info.planeCount > 1 ||
        to->sampleCount != from->sampleCount || to->dimension != TextureDimension::Texture2D ||
        from->dimension != TextureDimension::Texture2D || attached(destination) ||
        attached(source)) {
        auto failed = Fail("texture copy needs two distinct non-view single-plane 2D textures of "
                           "the same size, format and sample count outside the current pass");
        (void)failed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    id<MTLBlitCommandEncoder> blit = BlitEncoder();
    if (blit == nil) {
        return Fail("MTLCommandBuffer blitCommandEncoder");
    }

    const uint32 levels = to->mipLevels < from->mipLevels ? to->mipLevels : from->mipLevels;
    [blit copyFromTexture:from->texture.Get()
              sourceSlice:0
              sourceLevel:0
                toTexture:to->texture.Get()
         destinationSlice:0
         destinationLevel:0
               sliceCount:1
               levelCount:levels];
    return Result<void>::Success();
}

Result<void> MetalDevice::CopyTextureRegion(TextureHandle destination, TextureHandle source,
                                            const TextureCopyRegion& region) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureRecord* to = textures_.Find(destination.slot);
    const TextureRecord* from = textures_.Find(source.slot);
    if (to == nullptr || from == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const auto attached = [this](TextureHandle handle) noexcept {
        for (uint32 index = 0; index < target_.colorCount; ++index) {
            if (target_.colors[index] == handle) {
                return true;
            }
        }

        return handle == target_.depth;
    };
    const bool usable = destination != source && !to->view && !from->view &&
                        !attached(destination) && !attached(source);
    auto layout =
        usable ? CheckTextureCopyRegion(Caps(), DescribeRecord(*to), DescribeRecord(*from), region)
               : Result<TextureCopyLayout>::Failure(ErrorCode::InvalidArgument);
    if (!layout) {
        auto failed =
            Fail("texture region copy needs two distinct non-view 2D textures outside the current "
                 "pass, copyable formats and a region inside both mips");
        (void)failed;
        return Result<void>::Failure(layout.Error());
    }

    const MTLOrigin sourceOrigin = MTLOriginMake(static_cast<NSUInteger>(region.sourceOffset.x),
                                                 static_cast<NSUInteger>(region.sourceOffset.y), 0);
    const MTLOrigin destinationOrigin =
        MTLOriginMake(static_cast<NSUInteger>(region.destinationOffset.x),
                      static_cast<NSUInteger>(region.destinationOffset.y), 0);
    const MTLSize sourceSize = MTLSizeMake(static_cast<NSUInteger>(region.size.x),
                                           static_cast<NSUInteger>(region.size.y), 1);
    if (from->format == to->format) {
        id<MTLBlitCommandEncoder> direct = BlitEncoder();
        if (direct == nil) {
            return Fail("MTLCommandBuffer blitCommandEncoder");
        }

        [direct copyFromTexture:from->texture.Get()
                    sourceSlice:region.sourceSlice
                    sourceLevel:region.sourceMip
                   sourceOrigin:sourceOrigin
                     sourceSize:sourceSize
                      toTexture:to->texture.Get()
               destinationSlice:region.destinationSlice
               destinationLevel:region.destinationMip
              destinationOrigin:destinationOrigin];
        return Result<void>::Success();
    }

    // 형식이 다르면(sRGB 짝, 정수 texel → 압축 블록) GPU 버퍼를 거친다. 버퍼는 command buffer가
    // 실행을 마칠 때까지 붙든다.
    const TextureCopyLayout& shape = layout.Value();
    const NSUInteger rowBytes = static_cast<NSUInteger>(shape.blockColumns) * shape.blockBytes;
    const NSUInteger imageBytes = rowBytes * shape.blockRows;
    auto between = ObjRef<id<MTLBuffer>>::Adopt(
        [device_.Get() newBufferWithLength:imageBytes options:MTLResourceStorageModePrivate]);
    if (!between) {
        return Fail("newBufferWithLength (texture region copy)");
    }

    id<MTLBlitCommandEncoder> blit = BlitEncoder();
    if (blit == nil) {
        return Fail("MTLCommandBuffer blitCommandEncoder");
    }

    [blit copyFromTexture:from->texture.Get()
                     sourceSlice:region.sourceSlice
                     sourceLevel:region.sourceMip
                    sourceOrigin:sourceOrigin
                      sourceSize:sourceSize
                        toBuffer:between.Get()
               destinationOffset:0
          destinationBytesPerRow:rowBytes
        destinationBytesPerImage:imageBytes];
    [blit copyFromBuffer:between.Get()
               sourceOffset:0
          sourceBytesPerRow:rowBytes
        sourceBytesPerImage:imageBytes
                 sourceSize:MTLSizeMake(shape.destinationWidth, shape.destinationHeight, 1)
                  toTexture:to->texture.Get()
           destinationSlice:region.destinationSlice
           destinationLevel:region.destinationMip
          destinationOrigin:destinationOrigin];
    return Result<void>::Success();
}

// raw·R32 typed 쓰기 view를 한 값으로 채운다. blit fill은 byte 하나만 받으므로 네 byte가 같은
// 값만 된다.
Result<void> MetalDevice::ClearWritableBufferView(BufferViewHandle view, uint32 value) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BufferViewRecord* record = bufferViews_.Find(view.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->access != ViewAccess::ReadWrite) {
        auto failed = Fail("only writable views can be cleared");
        (void)failed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool clearable =
        record->kind == BufferViewKind::Raw ||
        (record->kind == BufferViewKind::Typed &&
         (record->format == PixelFormat::R32Uint || record->format == PixelFormat::R32Sint));
    if (!clearable) {
        auto failed = Fail("only raw and R32Uint or R32Sint typed views can be cleared");
        (void)failed;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 네 byte가 같은 값은 blit fill, 그 밖은 32 bit 채우기 kernel이다(view 범위만).
    const uint8 byte = static_cast<uint8>(value & 0xFFu);
    if (value == byte * 0x01010101u) {
        id<MTLBlitCommandEncoder> blit = BlitEncoder();
        if (blit == nil) {
            return Fail("MTLCommandBuffer blitCommandEncoder");
        }

        [blit fillBuffer:record->buffer.Get()
                   range:NSMakeRange(static_cast<NSUInteger>(record->offset),
                                     static_cast<NSUInteger>(record->bytes))
                   value:byte];
        return Result<void>::Success();
    }

    id<MTLComputePipelineState> fill = FillPipeline();
    id<MTLComputeCommandEncoder> encoder = fill != nil ? ComputeEncoder() : nil;
    if (encoder == nil) {
        return Fail("buffer fill pipeline creation");
    }

    constexpr NSUInteger GroupSize = 64;
    const uint32 words = static_cast<uint32>(record->bytes / 4);
    const uint32 arguments[2] = {value, words};
    [encoder setComputePipelineState:fill];
    [encoder setBuffer:record->buffer.Get()
                offset:static_cast<NSUInteger>(record->offset)
               atIndex:0];
    [encoder setBytes:arguments length:sizeof(arguments) atIndex:1];
    [encoder dispatchThreadgroups:MTLSizeMake((words + GroupSize - 1) / GroupSize, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(GroupSize, 1, 1)];
    return Result<void>::Success();
}

namespace {

// 장치 내부 셰이더다. 스왑체인 복사는 전체 화면 삼각형이 원본 텍셀을 그대로 읽는다(sRGB 형식끼리는
// 읽을 때 풀고 쓸 때 다시 묶는다). 채우기는 view 범위의 32 bit 단어를 한 값으로 쓴다.
constexpr char UtilityShaderSource[] = R"msl(
#include <metal_stdlib>
using namespace metal;
struct CopyVertex { float4 position [[position]]; };
vertex CopyVertex RocksCopyVertex(uint id [[vertex_id]]) {
    const float2 corner = float2((id << 1) & 2, id & 2);
    CopyVertex out;
    out.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
    return out;
}
fragment float4 RocksCopyFragment(CopyVertex in [[stage_in]],
                                  texture2d<float, access::read> source [[texture(0)]]) {
    return source.read(uint2(in.position.xy));
}
kernel void RocksFillWords(device uint* words [[buffer(0)]], constant uint2& fill [[buffer(1)]],
                           uint id [[thread_position_in_grid]]) {
    if (id < fill.y) {
        words[id] = fill.x;
    }
}
)msl";

} // namespace

id<MTLLibrary> MetalDevice::UtilityLibrary() noexcept {
    if (!utilityLibrary_) {
        @autoreleasepool {
            NSError* error = nil;
            MTLCompileOptions* options = [[[MTLCompileOptions alloc] init] autorelease];
            [options setLanguageVersion:MTLLanguageVersion2_4];
            NSString* source = [NSString stringWithUTF8String:UtilityShaderSource];
            utilityLibrary_ =
                ObjRef<id<MTLLibrary>>::Adopt([device_.Get() newLibraryWithSource:source
                                                                          options:options
                                                                            error:&error]);
        }
    }

    return utilityLibrary_.Get();
}

id<MTLComputePipelineState> MetalDevice::FillPipeline() noexcept {
    id<MTLLibrary> library = UtilityLibrary();
    if (!fillPipeline_ && library != nil) {
        @autoreleasepool {
            NSError* error = nil;
            id<MTLFunction> function = [library newFunctionWithName:@"RocksFillWords"];
            if (function != nil) {
                fillPipeline_ = ObjRef<id<MTLComputePipelineState>>::Adopt(
                    [device_.Get() newComputePipelineStateWithFunction:function error:&error]);
                [function release];
            }
        }
    }

    return fillPipeline_.Get();
}

id<MTLRenderPipelineState> MetalDevice::CopyPipelineFor(MTLPixelFormat format) noexcept {
    for (uint32 index = 0; index < copyPipelineCount_; ++index) {
        if (copyPipelines_[index].format == format) {
            return copyPipelines_[index].state.Get();
        }
    }

    if (copyPipelineCount_ == CopyPipelineCapacity) {
        return nil;
    }

    id<MTLLibrary> library = UtilityLibrary();
    if (library == nil) {
        return nil;
    }

    @autoreleasepool {
        NSError* error = nil;
        id<MTLFunction> vertex = [library newFunctionWithName:@"RocksCopyVertex"];
        id<MTLFunction> fragment = [library newFunctionWithName:@"RocksCopyFragment"];
        MTLRenderPipelineDescriptor* desc =
            [[[MTLRenderPipelineDescriptor alloc] init] autorelease];
        [desc setVertexFunction:vertex];
        [desc setFragmentFunction:fragment];
        [[[desc colorAttachments] objectAtIndexedSubscript:0] setPixelFormat:format];
        id<MTLRenderPipelineState> state =
            vertex != nil && fragment != nil
                ? [device_.Get() newRenderPipelineStateWithDescriptor:desc error:&error]
                : nil;
        [vertex release];
        [fragment release];
        if (state == nil) {
            return nil;
        }

        CopyPipeline& entry = copyPipelines_[copyPipelineCount_++];
        entry.format = format;
        entry.state = ObjRef<id<MTLRenderPipelineState>>::Adopt(state);
        return state;
    }
}

// 지금 패스의 색 0을 텍스처로 복사한다. 스왑체인 drawable은 대상과 형식이 달라(Srgb는 BGRA8)
// 그리기로 옮긴다 (CopyPipelineFor).
Result<void> MetalDevice::CopyPassTarget(TextureHandle destination) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureRecord* record = textures_.Find(destination.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (target_.swapChain) {
        const SwapChainRecord* swapChain = swapChains_.Find(presentTarget_.slot);
        if (swapChain == nullptr || !swapChain->drawable || !record->renderTarget ||
            record->sampleCount > 1 || record->mipLevels != 1 ||
            record->dimension != TextureDimension::Texture2D || record->width != target_.width ||
            record->height != target_.height || record->format != target_.format) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 대상과 같은 뜻의 view로 읽어 byte를 그대로 옮긴다(Raw 패스는 rawView).
        id<MTLTexture> source = target_.format == PixelFormat::RGBA8Unorm
                                    ? swapChain->rawView.Get()
                                    : [swapChain->drawable.Get() texture];
        id<MTLTexture> copy = record->texture.Get();
        id<MTLRenderPipelineState> state = CopyPipelineFor([copy pixelFormat]);
        if (state == nil) {
            return Fail("swap chain copy pipeline creation");
        }

        // 기록 순서를 지키도록 지금 encoder를 닫고 복사 패스를 따로 연다. 뒤 그리기는
        // RenderEncoder가 Load로 다시 연다.
        EndEncoders();
        @autoreleasepool {
            MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
            MTLRenderPassColorAttachmentDescriptor* color =
                [[pass colorAttachments] objectAtIndexedSubscript:0];
            [color setTexture:copy];
            [color setLoadAction:MTLLoadActionDontCare];
            [color setStoreAction:MTLStoreActionStore];
            id<MTLRenderCommandEncoder> encoder =
                [frameCommands_.Get() renderCommandEncoderWithDescriptor:pass];
            if (encoder == nil) {
                return Fail("MTLCommandBuffer renderCommandEncoderWithDescriptor (copy)");
            }

            [encoder setRenderPipelineState:state];
            [encoder setFragmentTexture:source atIndex:0];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [encoder endEncoding];
        }

        return Result<void>::Success();
    }

    const TextureRecord* passTexture = textures_.Find(target_.texture.slot);
    if (passTexture == nullptr || passTexture->dimension != TextureDimension::Texture2D ||
        passTexture->mipLevels != 1 || !record->renderTarget || record->sampleCount > 1 ||
        target_.sampleCount > 1 || record->mipLevels != 1 ||
        record->dimension != TextureDimension::Texture2D || destination == target_.texture ||
        record->width != target_.width || record->height != target_.height ||
        record->format != target_.format) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    id<MTLBlitCommandEncoder> blit = BlitEncoder();
    if (blit == nil) {
        return Fail("MTLCommandBuffer blitCommandEncoder");
    }

    [blit copyFromTexture:passTexture->texture.Get() toTexture:record->texture.Get()];
    return Result<void>::Success();
}

Result<uint64> MetalDevice::WriteTimestamp() noexcept {
    return Result<uint64>::Failure(ErrorCode::Unsupported);
}

// 캡처 도구(Xcode GPU 캡처)가 읽는 debug group으로 command buffer에 구간을 남긴다.
void MetalDevice::PushMarker(StringView name) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return;
    }

    const StringView clipped = ClipDebugMarkerName(name);
    @autoreleasepool {
        NSString* label = [[[NSString alloc] initWithBytes:clipped.Data()
                                                    length:clipped.ByteCount()
                                                  encoding:NSUTF8StringEncoding] autorelease];
        [frameCommands_.Get() pushDebugGroup:label != nil ? label : @""];
    }

    ++markerDepth_;
}

void MetalDevice::PopMarker() noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_ || markerDepth_ == 0) {
        ++ignoredDraws_;
        return;
    }

    [frameCommands_.Get() popDebugGroup];
    --markerDepth_;
}

} // namespace rocks::graphics::metal
