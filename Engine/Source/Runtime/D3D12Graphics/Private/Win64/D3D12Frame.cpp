#include "D3D12DeviceImpl.h"
#include "D3D12PresentTiming.h"

namespace rocks::graphics::d3d12 {

namespace {

// Present가 이만큼 막히면 로그에 남긴다. 처음 몇 번은 모두, 그 뒤로는 드문드문 남긴다.
constexpr uint64 SlowPresentNanoseconds = 250'000'000;
constexpr uint64 SlowPresentReports = 8;
constexpr uint64 SlowPresentEvery = 60;

} // namespace

Result<CommandContext*> D3D12Device::BeginFrame(const SwapChainPassDesc& desc) noexcept {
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

    if (record->mode == SwapChainPresentMode::Paced) {
        return FailCode<CommandContext*>(
            ErrorCode::InvalidArgument,
            "a paced swap chain is drawn through AcquirePacedFrame, not BeginFrame");
    }

    if (record->broken) {
        return FailWith<CommandContext*>("swap chain has no buffers after a failed resize");
    }

    // present 뒤의 백버퍼 내용은 정의되지 않는다(flip discard). 이어 그리기는 그리는 중인 프레임만.
    if (desc.load == LoadAction::Load && !record->frameOpen) {
        return FailCode<CommandContext*>(ErrorCode::InvalidArgument,
                                         "swap chain load without a frame drawn since its present");
    }

    const uint32 backBuffer = record->swapChain->GetCurrentBackBufferIndex();
    auto begun = BeginRecording();
    if (!begun) {
        return Result<CommandContext*>::Failure(begun.Error());
    }

    target_ = {};
    target_.resource = record->buffers[backBuffer].Get();
    target_.restState = D3D12_RESOURCE_STATE_PRESENT;
    target_.rtv = rtvs_.Cpu(desc.encoding == SwapChainEncoding::Raw ? record->rawRtv[backBuffer]
                                                                    : record->rtv[backBuffer]);
    target_.width = record->width;
    target_.height = record->height;
    target_.format = SwapChainPassFormat(desc.encoding, record->colorSpace);
    target_.colorCount = 1;
    target_.rtvs[0] = target_.rtv;
    presentTarget_ = handle;
    presentOnEnd_ = desc.present;
    record->frameOpen = true;
    PassDesc pass;
    pass.colorCount = 1;
    pass.colors[0].load = desc.load;
    pass.colors[0].clear = desc.clear;
    StartPass(pass);
    return Result<CommandContext*>::Success(this);
}

Result<GpuFencePoint> D3D12Device::EndFrame() noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<GpuFencePoint>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);

    if (!recording_) {
        return Result<GpuFencePoint>::Failure(ErrorCode::InvalidArgument);
    }

    // compute queue 기록은 compute queue에 제출한다(RG4).
    if (computeRecording_) {
        return EndComputeRecording();
    }

    // 끝나지 않은 분리 전이는 적용하지 않는다(계약 위반이므로 검증 장치는 오류로 센다).
    const usize unended = splits_.Close();
    if (validation_ && unended != 0) {
        validationErrors_ += unended;
        auto failed = Fail("split transitions were begun but not ended before EndFrame");
        (void)failed;
    }

    ResolveAttachments();

    // 스왑체인 백버퍼만 present 상태로 돌린다. offscreen 대상은 RenderTarget 그대로 둔다(GX5:
    // 다음 사용이 명시 전이나 암묵 전이로 바꾼다).
    if (!presentTarget_.IsNull()) {
        const D3D12_RESOURCE_BARRIER back = TransitionBarrier(
            target_.resource, D3D12_RESOURCE_STATE_RENDER_TARGET, target_.restState);
        list_->ResourceBarrier(1, &back);
    }

    CloseMarkers();
    const TimestampRange stamps = timestamps_.OpenRange();
    if (stamps.count != 0) {
        list_->ResolveQueryData(timestampHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, stamps.first,
                                stamps.count, timestampReadback_.Get(),
                                uint64{stamps.first} * sizeof(uint64));
    }

    recording_ = false;
    allocators_[recordingAllocator_].inUse = false;
    // 이 프레임 전에 쌓인 업로드(생성 초기 데이터·내용 갱신)를 먼저 실행한다.
    auto uploads = FlushUploadsLocked();
    if (!uploads) {
        allocators_[recordingAllocator_].fenceValue = fenceValue_;
        CloseTransientRings(false, fenceValue_);
        AssignPendingRetires(fenceValue_);
        timestamps_.Close(fenceValue_, false);
        (void)list_->Close();
        SettleTracking(false);
        return Result<GpuFencePoint>::Failure(uploads.Error());
    }

    if (FAILED(list_->Close())) {
        // 아무것도 제출하지 않았다. 이 기록만 참조하던 자원은 지금까지의 제출 뒤에 놓아도 된다.
        allocators_[recordingAllocator_].fenceValue = fenceValue_;
        CloseTransientRings(false, fenceValue_);
        AssignPendingRetires(fenceValue_);
        timestamps_.Close(fenceValue_, false);
        SettleTracking(false);
        return FailWith<GpuFencePoint>("command list close failed");
    }

    ID3D12CommandList* lists[] = {list_};
    queue_->ExecuteCommandLists(1, lists);
    SettleTracking(true);

    Result<void> outcome = Result<void>::Success();
    if (!presentTarget_.IsNull() && presentOnEnd_) {
        SwapChainRecord* record = swapChains_.Find(presentTarget_.slot);
        if (record != nullptr) {
            record->frameOpen = false;
            const UINT flags = !record->vsync && allowTearing_ ? DXGI_PRESENT_ALLOW_TEARING : 0u;
            const uint64 start = platform::MonotonicNanoseconds();
            const HRESULT presented = record->swapChain->Present(record->vsync ? 1 : 0, flags);
            const uint64 shown = platform::MonotonicNanoseconds();
            ReportSlowPresent(*record, shown - start);
            if (FAILED(presented)) {
                // Fail이 장치 제거를 판정해 손실 전이 때 한 번 Error로 남긴다.
                outcome = Fail("IDXGISwapChain::Present", presented);
            } else {
                ++presents_;
                RecordDirectPresent(*record, shown);
            }
        }
    }

    auto signaled = SignalQueue();
    if (!signaled) {
        // 장치 제거 등으로 완료를 알 수 없다. 이 프레임이 쓴 자원·기록 저장소는 소멸 때까지
        // 놓지 않는다.
        allocators_[recordingAllocator_].fenceValue = RetainUntilDestructionFence;
        CloseTransientRings(false, RetainUntilDestructionFence);
        AssignPendingRetires(RetainUntilDestructionFence);
        timestamps_.Close(RetainUntilDestructionFence, false);
        DrainValidationMessages();
        return Result<GpuFencePoint>::Failure(signaled.Error());
    }

    const uint64 value = signaled.Value();
    allocators_[recordingAllocator_].fenceValue = value;
    CloseTransientRings(false, value);
    AssignPendingRetires(value);
    timestamps_.Close(value, true);
    ProcessRetired();
    DrainValidationMessages();
    if (!outcome) {
        return Result<GpuFencePoint>::Failure(outcome.Error());
    }

    return Result<GpuFencePoint>::Success(timeline_.Point(value));
}

void D3D12Device::RecordDirectPresent(SwapChainRecord& record, uint64 shown) noexcept {
    const uint64 inputTime = record.presentInputTime;
    record.presentInputTime = 0;
    ++record.statistics.renderedPresents;
    record.statistics.inputToPresent = inputTime != 0 && shown > inputTime ? shown - inputTime : 0;
    const uint64 displayed =
        RecordPresentTiming(*record.swapChain.Get(), record.timeline, inputTime);
    if (displayed != 0) {
        record.statistics.inputToDisplay = displayed;
    }
}

// 표시가 오래 막히면 남긴다. 화면이 표시를 받아 주지 않으면(잠긴 화면, 해상도 전환) 프레임마다
// 막힌다.
void D3D12Device::ReportSlowPresent(const SwapChainRecord& record, uint64 elapsed) noexcept {
    if (elapsed < SlowPresentNanoseconds) {
        return;
    }

    ++slowPresents_;
    if (slowPresents_ > SlowPresentReports && slowPresents_ % SlowPresentEvery != 0) {
        return;
    }

    DXGI_QUERY_VIDEO_MEMORY_INFO memory = {};
    ComRef<IDXGIAdapter3> adapter;
    if (SUCCEEDED(
            factory_->EnumAdapterByLuid(device_->GetAdapterLuid(), IID_PPV_ARGS(adapter.Out())))) {
        (void)adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory);
    }

    Log::Warning(LogGraphicsD3D12,
                 "Present was blocked for {Elapsed} ms ({Count} so far): {Width}x{Height}, vsync "
                 "{Vsync}, video memory {Used} of {Budget} MiB",
                 elapsed / 1'000'000u, slowPresents_, record.width, record.height, record.vsync,
                 memory.CurrentUsage >> 20, memory.Budget >> 20);
}

// 묶인 정점 버퍼 하나를 지금 파이프라인의 stride로 IA에 건다.
void D3D12Device::ApplyVertexBuffer(uint32 stream) noexcept {
    const BufferRecord* buffer = buffers_.Find(boundVertex_[stream].buffer.slot);
    const PipelineRecord* pipeline = pipelines_.Find(boundPipeline_);
    if (buffer == nullptr || boundVertex_[stream].offset >= buffer->size) {
        return;
    }

    D3D12_VERTEX_BUFFER_VIEW view = {};
    view.BufferLocation = buffer->address + boundVertex_[stream].offset;
    view.SizeInBytes = static_cast<UINT>(buffer->size - boundVertex_[stream].offset);
    view.StrideInBytes = pipeline != nullptr ? pipeline->strides[stream] : 0u;
    if (computeRecording_) {
        return;
    }

    list_->IASetVertexBuffers(stream, 1, &view);
}

// 묶인 파이프라인이 선언한 stream에 모두 유효한 버퍼가 있는지다.
bool D3D12Device::StreamsBound() const noexcept {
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

Result<void> D3D12Device::BeginRecording() noexcept {
    // 이전 제출이 끝난 저장소만 다시 쓸 수 있다.
    auto picked = PickCommandAllocator();
    if (!picked) {
        return Result<void>::Failure(picked.Error());
    }

    AllocatorRecord& record = allocators_[picked.Value()];
    if (FAILED(record.allocator->Reset()) ||
        FAILED(list_->Reset(record.allocator.Get(), nullptr))) {
        return Fail("command list reset failed");
    }

    recordingAllocator_ = picked.Value();
    record.inUse = true;
    recording_ = true;
    ResetBindings();
    return Result<void>::Success();
}

void D3D12Device::ResetBindings() noexcept {
    markerDepth_ = 0;
    nativeOpen_ = false;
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
            boundSamplers_[stage][slot] = NoBoundSampler;
        }
    }

    for (auto& stage : boundConstants_) {
        for (BoundConstant& bound : stage) {
            bound = {};
        }
    }

    for (auto& stage : tableCache_) {
        for (TableCache& cache : stage) {
            cache.valid = false;
        }
    }

    for (CbvTableCache& cache : cbvTableCache_) {
        cache.valid = false;
    }

    samplerTables_.Clear();

    onlineExhaustedLogged_ = false;
    bufferStates_.Clear();
    platform::MemoryZero(constants_, sizeof(constants_));
    stencilReference_ = 0;
}

namespace {

// 텍스처가 attachment 하나(mip 1, slice 1, 3D면 깊이 1)로 전부 덮이는지다. 그러면 패스의 attachment
// clear가 자원 전체를 초기화한다(placed 획득의 Discard 생략, GX12).
bool IsSingleSubresource(const TextureRecord& record) noexcept {
    return record.mipLevels == 1 && record.slices == 1 &&
           (record.dimension != TextureDimension::Texture3D || record.depth == 1);
}

} // namespace

void D3D12Device::StartPass(const PassDesc& pass) noexcept {
    // attachment 전이다(GX5): offscreen 대상은 추적한 상태에서, 스왑체인 백버퍼는 present에서
    // 렌더 타깃으로 바꾼다. 깊이는 DepthAttachmentState(기본은 DepthWrite, 읽기 전용이면 DepthRead
    // — 그래프가 쓰기 구간에 합친 읽기 전용 사용은 DEPTH_WRITE 그대로)다.
    for (uint32 index = 0; index < target_.colorCount; ++index) {
        TextureRecord* color = textures_.Find(target_.colors[index].slot);
        if (color != nullptr) {
            // placed 텍스처의 attachment 획득은 attachment 전이 전에 한다(GX12, placed가 아니면
            // 무시한다).
            if (pass.colors[index].acquire && !color->heap.IsNull()) {
                AcquireTexture(*color, target_.colors[index].slot,
                               pass.colors[index].load == LoadAction::Clear &&
                                   IsSingleSubresource(*color));
            }

            // attachment의 subresource 하나만 바꾼다(텍스처 GX2 C부).
            TrackTransition(*color, target_.colors[index].slot,
                            AttachmentSubresource(color->dimension, target_.colorMips[index],
                                                  target_.colorSlices[index]),
                            D3D12_RESOURCE_STATE_RENDER_TARGET);
        } else if (index == 0 && target_.resource != nullptr) {
            const D3D12_RESOURCE_BARRIER toTarget = TransitionBarrier(
                target_.resource, target_.restState, D3D12_RESOURCE_STATE_RENDER_TARGET);
            list_->ResourceBarrier(1, &toTarget);
        }
    }

    TextureRecord* depth = textures_.Find(target_.depth.slot);
    if (depth != nullptr) {
        if (pass.depth.acquire && !depth->heap.IsNull()) {
            const bool stencil = GetPixelFormatInfo(depth->format).stencilBits != 0;
            AcquireTexture(*depth, target_.depth.slot,
                           !target_.depthReadOnly && pass.depth.depthLoad == LoadAction::Clear &&
                               (!stencil || pass.depth.stencilLoad == LoadAction::Clear) &&
                               IsSingleSubresource(*depth));
        }

        TrackTransition(
            *depth, target_.depth.slot,
            AttachmentSubresource(depth->dimension, target_.depthMip, target_.depthSlice),
            StatesFor(target_.depthState));
    }

    list_->OMSetRenderTargets(target_.colorCount, target_.colorCount != 0 ? target_.rtvs : nullptr,
                              FALSE, depth != nullptr ? &target_.dsv : nullptr);
    for (uint32 index = 0; index < target_.colorCount; ++index) {
        if (pass.colors[index].load == LoadAction::Clear) {
            // swap chain 패스는 텍스처 기록이 없다(정수 형식이 아니다).
            const TextureRecord* attached = textures_.Find(pass.colors[index].texture.slot);
            const ClearColor clear =
                ResolveClearColor(attached != nullptr ? attached->format : PixelFormat::Unknown,
                                  pass.colors[index].clear);
            const float color[4] = {clear.r, clear.g, clear.b, clear.a};
            list_->ClearRenderTargetView(target_.rtvs[index], color, 0, nullptr);
        }
    }

    if (depth != nullptr && !target_.depthReadOnly) {
        D3D12_CLEAR_FLAGS flags = static_cast<D3D12_CLEAR_FLAGS>(0);
        if (pass.depth.depthLoad == LoadAction::Clear) {
            flags |= D3D12_CLEAR_FLAG_DEPTH;
        }

        if (pass.depth.stencilLoad == LoadAction::Clear &&
            GetPixelFormatInfo(depth->format).stencilBits != 0) {
            flags |= D3D12_CLEAR_FLAG_STENCIL;
        }

        if (flags != 0) {
            list_->ClearDepthStencilView(target_.dsv, flags, pass.depth.clearDepth,
                                         pass.depth.clearStencil, 0, nullptr);
        }
    }

    if (target_.width != 0) {
        D3D12_VIEWPORT viewport = {};
        viewport.Width = static_cast<float>(target_.width);
        viewport.Height = static_cast<float>(target_.height);
        viewport.MaxDepth = 1.0f;
        const D3D12_RECT scissor = {0, 0, static_cast<LONG>(target_.width),
                                    static_cast<LONG>(target_.height)};
        list_->RSSetViewports(1, &viewport);
        list_->RSSetScissorRects(1, &scissor);
    }

    // root signature·table은 그리기·dispatch 직전에 묶인 파이프라인 것으로 건다(ApplyRootBindings).
    appliedGraphicsRoot_ = nullptr;
    appliedComputeRoot_ = nullptr;
    ID3D12DescriptorHeap* heaps[] = {online_.Get(), onlineSamplers_.Get()};
    list_->SetDescriptorHeaps(2, heaps);
    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list_->OMSetStencilRef(0);
}

void D3D12Device::SetPipeline(PipelineHandle handle) noexcept {
    platform::LockGuard lock(gate_);
    const PipelineRecord* record = pipelines_.Find(handle.slot);
    if (record == nullptr) {
        boundPipeline_ = {};
        return;
    }

    // compute 기록은 compute 파이프라인만 받는다(RG4).
    if (computeRecording_ && !record->compute) {
        boundPipeline_ = {};
        ++ignoredDraws_;
        return;
    }

    list_->SetPipelineState(record->state.Get());
    boundPipeline_ = handle.slot;
    if (record->compute) {
        return;
    }

    list_->IASetPrimitiveTopology(record->topology);
    // 이미 묶인 정점 버퍼를 새 파이프라인의 stride로 다시 묶는다.
    for (uint32 stream = 0; stream < MaxVertexStreams; ++stream) {
        if (!boundVertex_[stream].buffer.IsNull()) {
            ApplyVertexBuffer(stream);
        }
    }
}

void D3D12Device::SetVertexBuffers(uint32 firstStream,
                                   Span<const VertexBufferBinding> buffers) noexcept {
    platform::LockGuard lock(gate_);
    for (usize index = 0; index < buffers.Size(); ++index) {
        const usize stream = firstStream + index;
        if (stream >= MaxVertexStreams) {
            return;
        }

        boundVertex_[stream] = {buffers[index].buffer, buffers[index].offset};
        ApplyVertexBuffer(static_cast<uint32>(stream));
    }
}

void D3D12Device::SetIndexBuffer(BufferHandle buffer, IndexFormat format, uint64 offset) noexcept {
    platform::LockGuard lock(gate_);
    boundIndex_ = {buffer, format, offset};
    const BufferRecord* record = buffers_.Find(buffer.slot);
    if (record == nullptr || offset >= record->size) {
        return;
    }

    D3D12_INDEX_BUFFER_VIEW view = {};
    view.BufferLocation = record->address + offset;
    view.SizeInBytes = static_cast<UINT>(record->size - offset);
    view.Format = format == IndexFormat::UInt16 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
    if (computeRecording_) {
        ++ignoredDraws_;
        return;
    }

    list_->IASetIndexBuffer(&view);
}

void D3D12Device::SetTexture(ShaderStage stage, uint32 slot, TextureHandle handle) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 stageIndex = ConstantBufferStageIndex(stage);
    if (stageIndex >= ConstantBufferStageCount || slot >= MaxResourceSlots) {
        return;
    }

    TextureRecord* record = textures_.Find(handle.slot);
    SlotHandle bound = handle.slot;
    if (record == nullptr || !record->hasSrv || record->writable) {
        record = textures_.Find(white_.slot);
        bound = white_.slot;
        ++nullTextureBindings_;
    }

    if (record == nullptr) {
        return;
    }

    // view는 자원 상태를 원 텍스처 기록이 추적한다(원 텍스처는 view가 남아 있는 동안 표에 남는다,
    // Retire 참고).
    TextureRecord* owner = record;
    SlotHandle ownerSlot = bound;
    if (record->view) {
        ownerSlot = record->source;
        owner = textures_.Find(ownerSlot);
    }

    // 명시 전이 없이 셰이더 읽기 상태가 아닌 텍스처를 읽으면 암묵 전이로 메운다(GX5. 렌더 그래프를
    // 거치지 않는 그리기용이다). view는 자기 mip·slice 범위만 본다(텍스처 GX2 A부). 읽기 상태는
    // 묶인 파이프라인 종류를 따른다: compute는 NON_PIXEL(SrvCompute), 그 밖은
    // PIXEL(SrvGraphics)이다. 그래서 compute 파이프라인을 먼저 묶어야 그래프가 낸 SrvCompute를 다시
    // 바꾸지 않는다(RG1 남은 것 B부).
    const PipelineRecord* pipeline = pipelines_.Find(boundPipeline_);
    const D3D12_RESOURCE_STATES readState = pipeline != nullptr && pipeline->compute
                                                ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                                                : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    const ResolvedSubresourceRange& range = record->viewRange;
    bool readable = true;
    for (uint32 slice = range.firstSlice;
         owner != nullptr && slice < range.firstSlice + range.sliceCount; ++slice) {
        for (uint32 mip = range.firstMip; mip < range.firstMip + range.mipCount; ++mip) {
            readable = readable && (owner->current.At(mip, slice) & readState) != 0;
        }
    }

    if (owner != nullptr && !readable && recording_) {
        TrackTransition(*owner, ownerSlot, range, ShaderReadStates);
    }

    // table은 그리기·dispatch 직전에 건다(ApplyRootBindings).
    boundTextures_[stageIndex][slot] = bound;
}

void D3D12Device::ClearTexture(ShaderStage stage, uint32 slot) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 stageIndex = ConstantBufferStageIndex(stage);
    if (stageIndex >= ConstantBufferStageCount || slot >= MaxResourceSlots) {
        return;
    }

    // 기록 시작 때와 같은 빈 칸이다(그리기 때 흰 텍스처로 풀고 세지 않는다).
    boundTextures_[stageIndex][slot] = {};
}

Result<void> D3D12Device::SetSampler(ShaderStage stage, uint32 slot,
                                     const SamplerDesc* sampler) noexcept {
    platform::LockGuard lock(gate_);
    const uint32 stageIndex = ConstantBufferStageIndex(stage);
    if (!recording_ || stageIndex >= ConstantBufferStageCount || slot >= MaxResourceSlots ||
        (sampler != nullptr && !IsValidSamplerDesc(*sampler))) {
        return FailCode<void>(ErrorCode::InvalidArgument,
                              "SetSampler needs a recording, a stage and slot in range and a valid "
                              "sampler description");
    }

    if (sampler == nullptr) {
        boundSamplers_[stageIndex][slot] = NoBoundSampler;
        return Result<void>::Success();
    }

    auto made = SamplerFor(*sampler);
    if (!made) {
        return FailCode<void>(made.Error(), "the sampler cache of the device is full");
    }

    boundSamplers_[stageIndex][slot] = made.Value();
    return Result<void>::Success();
}

Result<void> D3D12Device::SetDrawConstants(Span<const uint8> bytes) noexcept {
    platform::LockGuard lock(gate_);
    const PipelineRecord* pipeline = recording_ ? pipelines_.Find(boundPipeline_) : nullptr;
    if (pipeline == nullptr || bytes.Size() != pipeline->drawConstantBytes) {
        return RejectDrawConstantSize(pipeline != nullptr, bytes.Size(),
                                      pipeline != nullptr ? pipeline->drawConstantBytes : 0u);
    }

    if (bytes.Size() == 0) {
        return Result<void>::Success();
    }

    // 값은 그리기·dispatch 직전에 root 상수로 올린다(ApplyRootBindings).
    platform::MemoryCopy(constants_, bytes.Data(), bytes.Size());
    return Result<void>::Success();
}

void D3D12Device::SetBufferView(uint32 slot, BufferViewHandle handle) noexcept {
    platform::LockGuard lock(gate_);
    if (slot >= MaxDrawBufferViews) {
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
}

// 파이프라인이 읽는 버퍼 view slot이 모두 맞는 view로 채워졌는지다(DrawBufferSlotsSatisfied).
bool D3D12Device::BufferViewsBound() const noexcept {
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

void D3D12Device::Draw(uint32 vertexCount, uint32 instanceCount, uint32 firstVertex) noexcept {
    platform::LockGuard lock(gate_);
    if (!PrepareDraw(false)) {
        ++ignoredDraws_;
        return;
    }

    // base instance는 0으로 고정한다(RenderBase 10.4절).
    list_->DrawInstanced(vertexCount, instanceCount, firstVertex, 0);
}

void D3D12Device::DrawIndexed(uint32 indexCount, uint32 instanceCount, uint32 firstIndex) noexcept {
    platform::LockGuard lock(gate_);
    if (!PrepareDraw(true)) {
        ++ignoredDraws_;
        return;
    }

    // base vertex·base instance는 0으로 고정한다.
    list_->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, 0, 0);
}

Result<void> D3D12Device::CopyPassTarget(TextureHandle destination) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureRecord* record = textures_.Find(destination.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 패스 대상은 2D mip 0 attachment여야 한다(자원 전체 복사, 텍스처 GX2 C부).
    const TextureRecord* passTexture = textures_.Find(target_.texture.slot);
    const bool wholeTarget =
        passTexture == nullptr ||
        (passTexture->dimension == TextureDimension::Texture2D && passTexture->mipLevels == 1);
    if (target_.resource == nullptr || !record->renderTarget || record->sampleCount > 1 ||
        target_.sampleCount > 1 || !wholeTarget || record->mipLevels != 1 ||
        record->dimension != TextureDimension::Texture2D || destination == target_.texture ||
        record->width != target_.width || record->height != target_.height ||
        record->format != target_.format) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 백버퍼(R8G8B8A8_UNORM)와 RenderTarget(R8G8B8A8_UNORM_SRGB)은 같은 typeless 묶음이라
    // CopyResource가 byte를 그대로 옮긴다. 원본(패스 대상)과 복사 대상은 지금(기록 중) 추적
    // 상태에서 바꿨다가 되돌린다(상태 중립). 이미 복사 상태면 barrier를 내지 않는다.
    const TextureRecord* source = textures_.Find(target_.texture.slot);
    const D3D12_RESOURCE_STATES sourceState =
        source != nullptr ? source->current[0] : D3D12_RESOURCE_STATE_RENDER_TARGET;
    const D3D12_RESOURCE_STATES resting = record->current[0];
    D3D12_RESOURCE_BARRIER toCopy[2] = {};
    D3D12_RESOURCE_BARRIER back[2] = {};
    uint32 count = 0;
    if (sourceState != D3D12_RESOURCE_STATE_COPY_SOURCE) {
        toCopy[count] = TransitionSubresource(target_.resource, 0, sourceState,
                                              D3D12_RESOURCE_STATE_COPY_SOURCE);
        back[count] = TransitionSubresource(target_.resource, 0, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                            sourceState);
        ++count;
    }

    if (resting != D3D12_RESOURCE_STATE_COPY_DEST) {
        toCopy[count] = TransitionSubresource(record->resource.Get(), 0, resting,
                                              D3D12_RESOURCE_STATE_COPY_DEST);
        back[count] = TransitionSubresource(record->resource.Get(), 0,
                                            D3D12_RESOURCE_STATE_COPY_DEST, resting);
        ++count;
    }

    if (count != 0) {
        list_->ResourceBarrier(count, toCopy);
    }

    list_->CopyResource(record->resource.Get(), target_.resource);
    if (count != 0) {
        list_->ResourceBarrier(count, back);
    }

    return Result<void>::Success();
}

// 명시 전이를 resource barrier로 낮춘다(GX5, Device.h Transition 주석).
void D3D12Device::Transition(Span<const ResourceTransition> transitions) noexcept {
    platform::LockGuard lock(gate_);
    TransitionLocked(transitions);
}

SplitTransition D3D12Device::BeginTransitions(Span<const ResourceTransition> transitions) noexcept {
    platform::LockGuard lock(gate_);
    if (!recording_) {
        return {};
    }

    return splits_.Begin(transitions);
}

void D3D12Device::EndTransitions(SplitTransition split,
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
        auto failed = Fail("split transition ended with a list different from its begin");
        (void)failed;
    }

    TransitionLocked(transitions);
}

void D3D12Device::TransitionLocked(Span<const ResourceTransition> transitions) noexcept {
    if (!recording_) {
        return;
    }

    for (const ResourceTransition& transition : transitions) {
        if (!CanCombineAccess(transition.after)) {
            ++ignoredDraws_;
            continue;
        }

        if (!transition.buffer.IsNull()) {
            LowerBufferTransition(transition);
            continue;
        }

        if (HasAnyAccess(transition.after, AccelerationStructureAccessMask)) {
            ++ignoredDraws_;
            continue;
        }

        // view의 전이는 자원 상태를 추적하는 원 텍스처 기록에 낸다.
        SlotHandle slot = transition.texture.slot;
        TextureRecord* record = textures_.Find(slot);
        if (record != nullptr && record->view) {
            slot = record->source;
            record = textures_.Find(slot);
        }

        const ResolvedSubresourceRange range =
            record == nullptr
                ? ResolvedSubresourceRange{}
                : ResolveSubresourceRange(transition.range, record->mipLevels, record->slices);
        if (range.IsEmpty()) {
            ++ignoredDraws_;
            continue;
        }

        // 내용 버림은 지금 낮출 것이 없다(aliasing 획득은 다음 사용의 전이가 한다, GX12).
        if (transition.after == ResourceAccess::Discard) {
            continue;
        }

        // placed 텍스처의 aliasing 획득이다(GX12, placed가 아니면 무시한다). 그 뒤 추적한
        // 상태에서 after로 바꾼다.
        const bool acquire = transition.acquire && !record->heap.IsNull();
        if (acquire) {
            CheckAcquireBefore(transition);
            AcquireTexture(*record, slot);
        } else if (validation_ && transition.before != ResourceAccess::Unknown &&
                   transition.before != ResourceAccess::Discard) {
            const D3D12_RESOURCE_STATES declared = StatesFor(transition.before);
            bool matched = true;
            for (uint32 slice = range.firstSlice;
                 matched && slice < range.firstSlice + range.sliceCount; ++slice) {
                for (uint32 mip = range.firstMip; mip < range.firstMip + range.mipCount; ++mip) {
                    if (record->current.At(mip, slice) != declared) {
                        matched = false;
                        break;
                    }
                }
            }

            if (!matched) {
                ++validationErrors_;
                auto failed = Fail("transition before-state differs from the tracked state");
                (void)failed;
            }
        }

        // compute 기록은 compute queue 상태 사이 전이만 낸다(RG4, Device.h CommandContext 주석).
        if (computeRecording_ &&
            (!IsComputeQueueAccess(transition.before) || !IsComputeQueueAccess(transition.after))) {
            ++ignoredDraws_;
            continue;
        }

        const D3D12_RESOURCE_STATES after = StatesFor(transition.after);
        const bool uav = HasAnyAccess(transition.after, UavAccessMask);
        TrackTransition(*record, slot, range, after, uav);
    }
}

// 버퍼 전이다. 기록 중 추적 상태(RequireBufferState)로 COMMON 암묵 승격·읽기 누적·barrier를 고르고,
// UAV → UAV는 UAV barrier다(GX5).
void D3D12Device::LowerBufferTransition(const ResourceTransition& transition) noexcept {
    const BufferRecord* record = buffers_.Find(transition.buffer.slot);
    if (record == nullptr || !IsBufferAccessAllowed(record->desc.usage, transition.after)) {
        ++ignoredDraws_;
        return;
    }

    // 가속 구조 저장소는 상태가 하나다. 앞선 빌드를 기다리고, 쓰려면 앞선 추적도 기다린다.
    if (HasAnyBufferUsage(record->desc.usage, BufferUsage::AccelerationStructure)) {
        if (HasAnyAccess(transition.after, ResourceAccess::AccelerationStructureWrite)) {
            SyncAccelerationStructuresForBuild();
        } else if (buildsUnsynced_) {
            AwaitAccelerationStructures();
        }

        return;
    }

    // placed 버퍼의 aliasing 획득이다(GX12, placed가 아니면 무시한다). 버퍼는 초기화가 필요 없다.
    if (transition.acquire && !record->heap.IsNull()) {
        CheckAcquireBefore(transition);
        AcquireBuffer(*record, transition.buffer.slot);
    }

    RequireBufferState(record->resource.Get(), StatesFor(transition.after));
}

// 기록 중 프레임에서 텍스처 subresource 범위(mip × slice)를 after로 바꾼다(잠금 안). 바뀌는
// subresource만 barrier를 내고, 전체 범위가 같은 상태에서 바뀌면 한 barrier(ALL_SUBRESOURCES)로
// 낸다. uavOrder면 이미 같은 UAV 상태인 범위에 UAV barrier를 낸다. barrier는 묶음 칸이 차면 나눠
// 낸다(배열 slice 수에 상한이 없다).
// 패스 끝에 MSAA 색 attachment를 resolve 대상에 박스 평균으로 resolve한다(ColorAttachment::
// resolveTarget, 결정 R17). 원본은 RESOLVE_SOURCE, 대상은 RESOLVE_DEST로 바꿔 resolve하고 대상은
// 셰이더 읽기 상태로 둔다(잠금 안).
void D3D12Device::ResolveAttachments() noexcept {
    for (uint32 index = 0; index < target_.colorCount; ++index) {
        if (target_.resolves[index].IsNull()) {
            continue;
        }

        TextureRecord* source = textures_.Find(target_.colors[index].slot);
        TextureRecord* target = textures_.Find(target_.resolves[index].slot);
        if (source == nullptr || target == nullptr) {
            continue;
        }

        // MSAA 원본은 mip 1이라 그 attachment 층(2D는 0)이 subresource이고, 대상은 resolve
        // mip·slice 하나다.
        const uint32 sourceSlice = target_.colorSlices[index];
        const ResolvedSubresourceRange whole = {0, 1, sourceSlice, 1};
        const ResolvedSubresourceRange destination = AttachmentSubresource(
            target->dimension, target_.resolveMips[index], target_.resolveSlices[index]);
        TrackTransition(*source, target_.colors[index].slot, whole,
                        D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        TrackTransition(*target, target_.resolves[index].slot, destination,
                        D3D12_RESOURCE_STATE_RESOLVE_DEST);
        list_->ResolveSubresource(
            target->resource.Get(),
            d3d12::SubresourceIndex(destination.firstMip, destination.firstSlice, 0,
                                    target->mipLevels, target->slices),
            source->resource.Get(), d3d12::SubresourceIndex(0, sourceSlice, 0, 1, source->slices),
            d3d12::MappingOf(source->format).rtv);
        // 패스 뒤 상태 계약: 원본은 attachment 상태로 되돌리고 대상은
        // RESOLVE_DEST(ResolveDestination)로 둔다(RenderBase 8절 RG1 남은 것 설계 2).
        TrackTransition(*source, target_.colors[index].slot, whole,
                        D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
}

void D3D12Device::TrackTransition(TextureRecord& record, SlotHandle slot,
                                  const ResolvedSubresourceRange& range,
                                  D3D12_RESOURCE_STATES after, bool uavOrder) noexcept {
    // compute 기록: 픽셀 셰이더 읽기 비트를 빼고, compute queue가 받지 않는 상태 사이 전이(암묵
    // 전이 포함)는 내지 않는다(RG4).
    if (computeRecording_) {
        bool allowed = AdaptForQueue(after);
        for (uint32 slice = range.firstSlice;
             allowed && slice < range.firstSlice + range.sliceCount; ++slice) {
            for (uint32 mip = range.firstMip; mip < range.firstMip + range.mipCount; ++mip) {
                D3D12_RESOURCE_STATES before = record.current.At(mip, slice);
                allowed =
                    allowed && AdaptForQueue(before) && before == record.current.At(mip, slice);
            }
        }

        if (!allowed) {
            ++ignoredDraws_;
            return;
        }
    }

    const D3D12_RESOURCE_STATES firstState = record.current.At(range.firstMip, range.firstSlice);
    bool uniform = range.mipCount == record.mipLevels && range.sliceCount == record.slices;
    for (uint32 index = 0; index < record.current.Count() && uniform; ++index) {
        uniform = record.current[index] == firstState;
    }

    constexpr uint32 MaxPlanes = 2;
    constexpr uint32 BatchCapacity = 32;
    D3D12_RESOURCE_BARRIER barriers[BatchCapacity] = {};
    uint32 used = 0;
    // 상태가 그대로인 subresource가 있는지다(UAV면 전이가 앞 쓰기를 기다려 주지 않는다).
    bool unchanged = uniform && firstState == after;
    auto flush = [&]() noexcept {
        if (used != 0) {
            list_->ResourceBarrier(used, barriers);
            used = 0;
        }
    };
    if (uniform) {
        if (firstState != after) {
            barriers[used++] = TransitionBarrier(record.resource.Get(), firstState, after);
        }
    } else {
        for (uint32 slice = range.firstSlice; slice < range.firstSlice + range.sliceCount;
             ++slice) {
            for (uint32 mip = range.firstMip; mip < range.firstMip + range.mipCount; ++mip) {
                const D3D12_RESOURCE_STATES before = record.current.At(mip, slice);
                unchanged = unchanged || before == after;
                for (uint32 plane = 0; plane < record.devicePlanes && plane < MaxPlanes; ++plane) {
                    if (before == after) {
                        continue;
                    }

                    if (used == BatchCapacity) {
                        flush();
                    }

                    barriers[used++] = TransitionSubresource(
                        record.resource.Get(),
                        d3d12::SubresourceIndex(mip, slice, plane, record.mipLevels, record.slices),
                        before, after);
                }
            }
        }
    }

    if (unchanged && uavOrder) {
        if (used == BatchCapacity) {
            flush();
        }

        barriers[used++] = UavBarrier(record.resource.Get());
    }

    flush();
    for (uint32 slice = range.firstSlice; slice < range.firstSlice + range.sliceCount; ++slice) {
        for (uint32 mip = range.firstMip; mip < range.firstMip + range.mipCount; ++mip) {
            record.current.At(mip, slice) = after;
        }
    }

    if (!record.touched) {
        record.touched = true;
        if (!touchedTextures_.TryPushBack(slot)) {
            touchedOverflow_ = true;
        }
    }
}

// 프레임 기록을 끝낸다(잠금 안). 제출했으면 바뀐 상태를 committed로 삼고, 제출하지 못했으면
// current를 committed로 되돌린다.
void D3D12Device::SettleTracking(bool executed) noexcept {
    auto settle = [executed](TextureRecord& record) noexcept {
        if (executed) {
            record.committed.CopyFrom(record.current);
        } else {
            record.current.CopyFrom(record.committed);
        }

        record.touched = false;
    };
    if (touchedOverflow_) {
        for (TextureRecord& record : textures_) {
            if (record.touched) {
                settle(record);
            }
        }
    } else {
        for (const SlotHandle slot : touchedTextures_) {
            TextureRecord* record = textures_.Find(slot);
            if (record != nullptr) {
                settle(*record);
            }
        }
    }

    touchedTextures_.Clear();
    touchedOverflow_ = false;
    // 제출하지 못한 기록의 aliasing barrier는 GPU가 보지 못했다. 활성 추적을 믿을 수 없으므로 모든
    // placed 구간을 비활성으로 돌려 다음 획득이 barrier를 다시 내게 한다(GX12).
    if (!executed && placedActivated_) {
        for (TransientHeapRecord& heap : heaps_) {
            for (PlacedRange& range : heap.ranges) {
                range.active = false;
            }
        }
    }

    placedActivated_ = false;
}

} // namespace rocks::graphics::d3d12
