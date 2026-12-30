#include "MetalDeviceImpl.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <GraphicsTypes/CookSampling.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/Simulator.h>

@implementation RocksMetalLossFlag
@end

namespace rocks::graphics {

namespace metal {

namespace {

// Metal feature set 표(Apple7, macOS)의 값이다. 셰이더 형식 METAL_SM5의 상한(상수 버퍼 12, 텍스처
// 128, 샘플러 16, 구조화 16, storage image 8)과 같다. 실제 배정은 buffer 인덱스 상한(VS·PS 21,
// CS 30)을 워커가 따로 본다.
constexpr uint32 StageConstantBuffers = 12;
constexpr uint32 StageSampledTextures = 128;
constexpr uint32 StageSamplers = 16;
constexpr uint32 StageStorageBuffers = 16;
constexpr uint32 StageStorageImages = 8;
constexpr uint32 MaxTexture2D = 16384;
constexpr uint32 MaxTexture3D = 2048;
constexpr uint32 MaxArrayLayers = 2048;
constexpr uint32 MaxAnisotropy = 16;
constexpr uint32 MaxTextureBufferElements = 1u << 27;
// 상수 address space 버퍼 offset 정렬이다(macOS 규칙, Apple silicon은 더 작아도 된다).
constexpr uint32 ConstantOffsetAlignment = 256;
constexpr uint32 InterStageVectors = 16;

} // namespace

bool WaitEventValue(id<MTLSharedEvent> event, MTLSharedEventListener* listener,
                    dispatch_semaphore_t semaphore, RocksMetalLossFlag* loss,
                    uint64 value) noexcept {
    uint64 signaled = [event signaledValue];
    if (signaled < value) {
        [event notifyListener:listener
                      atValue:value
                        block:^(id<MTLSharedEvent>, uint64_t) {
                          dispatch_semaphore_signal(semaphore);
                        }];
        dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER);
        signaled = [event signaledValue];
    }

    return signaled != LostFenceValue &&
           (loss == nil || platform::AtomicLoad<platform::MemoryOrder::Acquire>(&loss->lost) == 0);
}

bool EventWaitSource::WaitSubmission(uint64 value, void* token) noexcept {
    (void)token;
    return WaitEventValue(event, listener, semaphore, loss, value);
}

MetalDevice::MetalDevice(Allocator& allocator) noexcept
    : allocator_(allocator), adapterName_(allocator), lastError_(allocator), buffers_(allocator),
      textures_(allocator), pipelines_(allocator), swapChains_(allocator), readbacks_(allocator),
      bufferViews_(allocator), constantBuffers_(allocator), retired_(allocator),
      dedicated_(allocator), uploadOps_(allocator),
      timeline_(allocator, NewDeviceEpoch(), QueueKind::Graphics), ring_(allocator),
      splits_(allocator), shaders_(allocator) {
}

MetalDevice::~MetalDevice() {
    // 장치는 소유 스레드(또는 소유자가 없을 때 아무 스레드)에서 파괴한다.
    if (!ownership_.IsOwner() && !ownership_.Acquire()) {
        platform::Fatal("graphics device destroyed while another thread owns it");
    }

    if (queue_ && event_) {
        auto idle = WaitIdle();
        (void)idle;
    }

    // 모든 제출이 끝났거나 장치가 손실되어 관찰 스레드가 곧 빠져나온다.
    timeline_.StopWatcher();
    timeline_.Close();
    if (staging_) {
        staging_->Clear();
    }

    renderEncoder_.Reset();
    blitEncoder_.Reset();
    frameCommands_.Reset();
    passDescriptor_.Reset();
    uploadOps_.Clear();
    readbacks_.Clear();
    retired_.Clear();
    dedicated_.Clear();
    swapChains_.Clear();
    textures_.Clear();
    pipelines_.Clear();
    bufferViews_.Clear();
    buffers_.Clear();
    constantBuffers_.Clear();
    for (SamplerEntry& entry : samplers_) {
        entry.state.Reset();
    }

    ringBuffer_.Reset();
    ringData_ = nullptr;
    if (ownerSemaphore_ != nullptr) {
        dispatch_release(ownerSemaphore_);
    }

    if (watcherSemaphore_ != nullptr) {
        dispatch_release(watcherSemaphore_);
    }
}

Result<void> MetalDevice::Initialize(const DeviceDesc& desc) noexcept {
    @autoreleasepool {
        device_ = ObjRef<id<MTLDevice>>::Adopt(MTLCreateSystemDefaultDevice());
        if (!device_) {
            auto failed = Fail("MTLCreateSystemDefaultDevice returned no Metal device");
            (void)failed;
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const char* name = [[device_.Get() name] UTF8String];
        auto named = adapterName_.TryAssign(StringView(name != nullptr ? name : ""));
        (void)named;

        // Apple silicon GPU(Apple7 이상 — Mac, A14 이상 iOS 기기, ND8)만 받는다. CookSampling
        // Metal·Mac 보장과 Private 텍스처 업로드 규칙이 그 family를 전제로 한다. iOS 시뮬레이터
        // GPU는 Apple2·Common1만 알리므로(호스트 Apple silicon GPU 위의 번역 층이다 —
        // Docs/Design/IosPlatform.ko.md 7.1절 R1) 시뮬레이터에서는 Apple2를 하한으로 본다.
        const bool simulator = platform::RunsInSimulator();
        shaderBuffersPrivate_ = simulator;
        const MTLGPUFamily minimumFamily = simulator ? MTLGPUFamilyApple2 : MTLGPUFamilyApple7;
        const char* const minimumFamilyText =
            simulator ? "the Metal device is not in the Apple2 GPU family (iOS simulator)"
                      : "the Metal device is not in the Apple7 GPU family (Apple silicon)";
        if (![device_.Get() supportsFamily:minimumFamily]) {
            auto failed = Fail(minimumFamilyText);
            (void)failed;
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // Metal API 검증은 프로세스 환경(MTL_DEBUG_LAYER)으로만 켠다. 켜졌는지만 공개한다.
        const char* debugLayer = getenv("MTL_DEBUG_LAYER");
        validation_ = desc.enableValidation && debugLayer != nullptr && debugLayer[0] == '1';

        queue_ = ObjRef<id<MTLCommandQueue>>::Adopt([device_.Get() newCommandQueue]);
        event_ = ObjRef<id<MTLSharedEvent>>::Adopt([device_.Get() newSharedEvent]);
        listener_ = ObjRef<MTLSharedEventListener*>::Adopt([[MTLSharedEventListener alloc] init]);
        loss_ = ObjRef<RocksMetalLossFlag*>::Adopt([[RocksMetalLossFlag alloc] init]);
        ownerSemaphore_ = dispatch_semaphore_create(0);
        watcherSemaphore_ = dispatch_semaphore_create(0);
        if (!queue_ || !event_ || !listener_ || !loss_ || ownerSemaphore_ == nullptr ||
            watcherSemaphore_ == nullptr) {
            return Fail("Metal command queue or shared event creation failed");
        }

        fenceSource_.event = event_.Get();
        fenceSource_.listener = listener_.Get();
        fenceSource_.semaphore = watcherSemaphore_;
        fenceSource_.loss = loss_.Get();
        auto watching = timeline_.StartWatcher(fenceSource_, "MetalFence");
        if (!watching) {
            return Fail("fence watcher thread creation failed");
        }

        QueryCaps();
        for (uint32 number = 0; number <= MaxPixelFormatNumber; ++number) {
            const PixelFormat format = static_cast<PixelFormat>(number);
            PixelFormatCaps formatCaps = QueryFormatCaps(device_.Get(), format);
            sampleCounts_[number] = QuerySampleCounts(device_.Get(), format, formatCaps);
            if (sampleCounts_[number] > SampleCountBit(1)) {
                formatCaps = formatCaps | PixelFormatCaps::Multisample;
            }

            formatCaps_[number] = formatCaps;
        }

        // 쿠킹 보장 샘플링(Docs/Design/PixelFormat 7.1절): 빠진 능력이 있으면 대응표의 오류이므로
        // 장치를 받지 않는다.
        const PixelFormat missing = FindMissingCookSampling(
            Backend::Metal, HostGraphicsPlatform(), Span<const PixelFormatCaps>(formatCaps_));
        if (missing != PixelFormat::Unknown) {
            char detail[sizeof(DeviceCreateReport{}.detail)];
            WriteCookSamplingRejection(Span<char>(detail), Backend::Metal, HostGraphicsPlatform(),
                                       missing);
            auto failed = Fail(detail);
            (void)failed;
            failureTruncated_ =
                CopyTruncated(failureStage_, sizeof(failureStage_), "CookSamplingGuarantee");
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // 업로드 ring(GX8): Shared 버퍼 하나를 나눠 쓴다.
        const uint64 ringBytes =
            desc.uploadRingBytes != 0 ? desc.uploadRingBytes : DefaultUploadRingBytes;
        auto ringReset = ring_.Reset(ringBytes);
        if (!ringReset) {
            return ringReset;
        }

        ringBuffer_ = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
            newBufferWithLength:static_cast<NSUInteger>(ringBytes)
                        options:MTLResourceStorageModeShared]);
        if (!ringBuffer_) {
            return Fail("newBufferWithLength (upload ring)");
        }

        ringData_ = static_cast<uint8*>([ringBuffer_.Get() contents]);
        stagingSource_.device = device_.Get();
        const uint64 stagingBudget =
            desc.stagingBudgetBytes != 0 ? desc.stagingBudgetBytes : DefaultStagingBudgetBytes;
        auto pool =
            UniquePtr<StagingPool>::TryMake(allocator_, allocator_, stagingSource_, stagingBudget);
        if (!pool) {
            return Result<void>::Failure(pool.Error());
        }

        staging_ = Move(pool.Value());

        // 텍스처를 묶지 않은 그리기가 쓸 1x1 흰색 텍스처다.
        const uint8 white[4] = {255, 255, 255, 255};
        TextureDesc whiteDesc;
        whiteDesc.width = 1;
        whiteDesc.height = 1;
        whiteDesc.format = PixelFormat::RGBA8Unorm;
        auto whiteTexture = CreateTexture(whiteDesc, Span<const uint8>(white, 4));
        if (!whiteTexture) {
            return Result<void>::Failure(whiteTexture.Error());
        }

        white_ = whiteTexture.Value();
        return Result<void>::Success();
    }
}

void MetalDevice::QueryCaps() noexcept {
    id<MTLDevice> device = device_.Get();
    DeviceCaps caps;
    StageResourceLimits stage;
    stage.constantBuffers = StageConstantBuffers;
    stage.sampledTextures = StageSampledTextures;
    stage.samplers = StageSamplers;
    stage.storageBuffers = StageStorageBuffers;
    stage.storageImages = 0;
    stage.uniformVectors = NotApplicableLimit;
    DeviceLimits& limits = caps.limits;
    limits.vertex = stage;
    limits.pixel = stage;
    // compute 한도는 형식 값이다(storage image는 compute만).
    limits.compute = stage;
    limits.compute.storageImages = StageStorageImages;
    limits.pipelineSampledTextures = stage.sampledTextures * 2;
    limits.pipelineSamplers = stage.samplers * 2;
    limits.pipelineStorageBuffers = stage.storageBuffers * 2;
    limits.pipelineStorageImages = StageStorageImages;
    limits.perStageResources = NotApplicableLimit;
    limits.pipelineUavs = StageStorageBuffers + StageStorageImages;
    limits.boundDescriptorSets = NotApplicableLimit;
    limits.colorAttachments = MaxColorTargets;
    limits.viewports = 1;
    limits.constantBufferBytes = 65536;
    limits.rootConstantBytes = RootConstantContractBytes;
    limits.constantBufferOffsetAlignment = ConstantOffsetAlignment;
    limits.storageBufferOffsetAlignment = 16;
    uint32 texelAlignment = 16;
    const MTLPixelFormat probes[] = {MTLPixelFormatR8Unorm, MTLPixelFormatRGBA8Unorm,
                                     MTLPixelFormatRGBA16Float, MTLPixelFormatRGBA32Float};
    for (const MTLPixelFormat probe : probes) {
        const NSUInteger alignment = [device minimumTextureBufferAlignmentForPixelFormat:probe];
        if (alignment > texelAlignment) {
            texelAlignment = static_cast<uint32>(alignment);
        }
    }

    limits.texelBufferOffsetAlignment = texelAlignment;
    limits.texelBufferElements = MaxTextureBufferElements;
    limits.bufferBytes = [device maxBufferLength];
    limits.storageBufferBytes = limits.bufferBytes;
    limits.vertexAttributes = MaxVertexAttributes;
    limits.vertexStreams = MaxVertexStreams;
    limits.interStageVectors = InterStageVectors;
    const MTLSize threads = [device maxThreadsPerThreadgroup];
    for (uint32& count : limits.computeGroupCount) {
        count = 65535;
    }

    limits.computeGroupSize[0] = static_cast<uint32>(threads.width);
    limits.computeGroupSize[1] = static_cast<uint32>(threads.height);
    limits.computeGroupSize[2] = static_cast<uint32>(threads.depth);
    limits.computeGroupInvocations = static_cast<uint32>(threads.width);
    limits.computeSharedMemoryBytes = static_cast<uint32>([device maxThreadgroupMemoryLength]);
    limits.textureSize2D = MaxTexture2D;
    limits.textureSize3D = MaxTexture3D;
    limits.textureSizeCube = MaxTexture2D;
    limits.textureArrayLayers = MaxArrayLayers;
    limits.samplerAnisotropy = MaxAnisotropy;

    DeviceFeatures& features = caps.features;
    // dispatch 그룹 크기는 Metal 코드 머리(ShaderMetalCodeHeader)에서 읽는다.
    features.computeShaders = true;
    features.depthClamp = true;
    // wireframe 채우기(setTriangleFillMode — Renderer 42.5c절 RN6c)다.
    features.wireframeFill = true;
    features.depthBiasClamp = true;
    features.alphaToCoverage = true;
    features.sampleRateShading = true;
    // dual-source 블렌드(MTLBlendFactorSource1*, [[color(0), index(1)]])는 Metal core다.
    features.dualSourceBlend = true;
    features.independentBlend = true;
    features.vertexViewportLayerOutput = true;
    features.atomic64 = false;
    features.indirectFirstInstance = true;
    features.multiDrawIndirect = false;
    // cube 배열은 Apple4 이상·Mac2다(Metal feature set 표). 기기 하한 Apple7은 늘 있고, Apple2만
    // 알리는 iOS 시뮬레이터 GPU에는 없다.
    features.textureCubeArray =
        [device supportsFamily:MTLGPUFamilyApple4] || [device supportsFamily:MTLGPUFamilyMac2];
    // 블록 형식으로 바로 옮기는 blit은 없지만 버퍼를 거쳐 된다(CopyTextureRegion).
    features.textureRegionCopyReinterpret = true;
    features.textureViewSwizzle = true;
    features.textureViewRanges = true;
    features.anisotropicPointFilter = true;
    features.srgbPairView = true;
    features.vertexStores = false;
    features.pixelStores = false;
    features.hdrOutput = false;
    features.nativeInterop = true;
    features.resourceBindingTier = 0;
    features.shaderModel = 50;
    features.shaderDeviceRequirements = 0;
    caps_ = caps;
}

void MetalDevice::FillReport(ErrorCode code, DeviceCreateReport& report) const noexcept {
    report = DeviceCreateReport{};
    report.code = code;
    report.nativeCode = failureCode_;
    const bool stageCut = CopyTruncated(report.stage, sizeof(report.stage), failureStage_);
    const bool detailCut = CopyTruncated(report.detail, sizeof(report.detail), lastError_.CStr());
    report.truncated = failureTruncated_ || stageCut || detailCut;
}

DeviceInfo MetalDevice::Info() const noexcept {
    DeviceInfo info;
    info.backend = Backend::Metal;
    info.adapterName = adapterName_.View();
    info.deviceEpoch = timeline_.DeviceEpoch();
    // Metal 자원 생성은 스레드 안전하고 갱신은 내부 잠금 아래 업로드 기록에 쌓인다.
    info.concurrentResourceCreation = true;
    info.validationEnabled = validation_;
    info.software = false;
    info.timestamps = false;
    info.timestampFrequency = 0;
    info.timestampDisjointDetection = false;
    info.clockCalibration = false;
    // command buffer debug group(Xcode GPU capture)이다.
    info.debugMarkers = true;
    info.apiVersion = 0;
    return info;
}

const DeviceCaps& MetalDevice::Caps() const noexcept {
    return caps_;
}

uint32 MetalDevice::GetPixelFormatSampleCounts(PixelFormat format) const noexcept {
    const uint32 number = PixelFormatNumber(format);
    return number <= MaxPixelFormatNumber ? sampleCounts_[number] : 0;
}

PixelFormatCaps MetalDevice::FormatCaps(PixelFormat format) const noexcept {
    const uint32 number = PixelFormatNumber(format);
    return number <= MaxPixelFormatNumber ? formatCaps_[number] : PixelFormatCaps::None;
}

PixelFormatCaps MetalDevice::GetPixelFormatCaps(PixelFormat format) const noexcept {
    return FormatCaps(format);
}

// compute queue가 없다(DeviceFeatures::asyncCompute 거짓).
GpuFencePoint MetalDevice::LastSubmittedFence(QueueKind queue) const noexcept {
    return queue == QueueKind::Graphics ? timeline_.LastSubmitted() : GpuFencePoint{};
}

Result<void> MetalDevice::QueueWait(QueueKind queue, GpuFencePoint point) noexcept {
    return SingleQueueWait(timeline_, queue, point);
}

Result<bool> MetalDevice::IsFenceComplete(GpuFencePoint point) const noexcept {
    return timeline_.IsComplete(point);
}

Result<platform::WaitResult> MetalDevice::WaitFence(GpuFencePoint point,
                                                    uint32 timeoutMs) noexcept {
    return timeline_.Wait(point, timeoutMs);
}

Result<void> MetalDevice::NotifyFence(GpuFencePoint point, FenceCallback callback,
                                      void* context) noexcept {
    return timeline_.Notify(point, callback, context);
}

bool MetalDevice::IsLost() const noexcept {
    return timeline_.IsLost();
}

bool MetalDevice::IsOwnerThread() const noexcept {
    return ownership_.IsOwner();
}

Result<void> MetalDevice::ReleaseOwnership() noexcept {
    if (!ownership_.IsOwner()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (recording_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return ownership_.Release();
}

Result<void> MetalDevice::AcquireOwnership() noexcept {
    return ownership_.Acquire();
}

uint64 MetalDevice::RejectedCalls() const noexcept {
    return ownership_.Rejected();
}

StringView MetalDevice::LastError() const noexcept {
    return lastError_.View();
}

uint64 MetalDevice::IgnoredDraws() const noexcept {
    return ignoredDraws_;
}

uint64 MetalDevice::NullTextureBindings() const noexcept {
    return nullTextureBindings_;
}

Result<void> MetalDevice::SetDefaultMaxAnisotropy(uint32 maxAnisotropy) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    if (recording_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const uint32 value = ClampDeviceMaxAnisotropy(maxAnisotropy, caps_.limits.samplerAnisotropy);
    const uint32 previous =
        ClampDeviceMaxAnisotropy(defaultMaxAnisotropy_, caps_.limits.samplerAnisotropy);
    if (value == previous) {
        defaultMaxAnisotropy_ = value;
        return Result<void>::Success();
    }

    // 0으로 만든 이방성 텍스처·view의 샘플러를 다시 푼다(UE RefreshSamplerStates). 먼저 새 값의
    // 샘플러를 모두 찾거나 만들고, 하나라도 실패하면 값을 되돌려 어떤 기록도 바꾸지 않는다(그사이
    // 만든 칸은 캐시에 남아도 해가 없다). 옛 샘플러도 캐시에 남아 이미 기록한 명령이 그대로
    // 유효하다.
    defaultMaxAnisotropy_ = value;
    for (const TextureRecord& record : textures_) {
        if (!UsesDefaultMaxAnisotropy(record.requestedSampler)) {
            continue;
        }

        if (auto sampler = SamplerFor(record.requestedSampler); !sampler) {
            defaultMaxAnisotropy_ = previous;
            return Result<void>::Failure(sampler.Error());
        }
    }

    for (TextureRecord& record : textures_) {
        if (UsesDefaultMaxAnisotropy(record.requestedSampler)) {
            // 위에서 모두 찾았으므로 캐시 적중이다.
            auto sampler = SamplerFor(record.requestedSampler);
            ROCKS_ASSERT(sampler.IsOk());
            record.sampler = sampler.Value();
        }
    }

    return Result<void>::Success();
}

Result<void> MetalDevice::SetTextureSampler(TextureHandle handle,
                                            const SamplerDesc& requested) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return owner;
    }

    platform::LockGuard lock(gate_);
    TextureRecord* texture = textures_.Find(handle.slot);
    if (texture == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (recording_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (texture->view || !IsValidSamplerDesc(requested) ||
        requested.comparison != texture->comparison) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 옛 샘플러는 캐시에 남아 이미 기록한 명령이 그대로 유효하다.
    auto sampler = SamplerFor(requested);
    if (!sampler) {
        return Result<void>::Failure(sampler.Error());
    }

    texture->sampler = sampler.Value();
    texture->requestedSampler = requested;
    for (TextureRecord& record : textures_) {
        if (record.view && record.source == handle.slot) {
            record.sampler = sampler.Value();
            record.requestedSampler = requested;
        }
    }

    return Result<void>::Success();
}

uint32 MetalDevice::DefaultMaxAnisotropy() const noexcept {
    platform::LockGuard lock(gate_);
    return ClampDeviceMaxAnisotropy(defaultMaxAnisotropy_, caps_.limits.samplerAnisotropy);
}

uint64 MetalDevice::ValidationErrorCount() const noexcept {
    return validationErrors_;
}

usize MetalDevice::PendingRetireCount() const noexcept {
    platform::LockGuard lock(gate_);
    return retired_.Size();
}

DeviceMemoryUsage MetalDevice::QueryMemoryUsage() const noexcept {
    return memoryCounter_.Usage();
}

uint64 MetalDevice::QueryMemoryBudget() const noexcept {
    // 이 크기를 넘지 않으면 성능이 떨어지지 않는다고 Metal이 알려 주는 working set 상한이다.
    return static_cast<uint64>([device_.Get() recommendedMaxWorkingSetSize]);
}

uint64 MetalDevice::PresentCount() const noexcept {
    platform::LockGuard lock(gate_);
    return presents_;
}

void MetalDevice::ReclaimCompleted() noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    ProcessRetired();
}

// GPU timestamp는 아직 없다(DeviceInfo::timestamps 거짓 — MTLCounterSampleBuffer 연결은 후속).
usize MetalDevice::CollectTimestamps(Span<TimestampSample> out) noexcept {
    (void)out;
    return 0;
}

Result<ClockCalibration> MetalDevice::CalibrateClocks(QueueKind queue) noexcept {
    (void)queue;
    return Result<ClockCalibration>::Failure(ErrorCode::Unsupported);
}

Result<void> MetalDevice::Fail(const char* stage, NSError* error) noexcept {
    Diagnostic message;
    message.Text(stage);
    if (error != nil) {
        message.Text(" failed: ").Text([[error localizedDescription] UTF8String]);
        failureCode_ = static_cast<int64>([error code]);
    } else {
        message.Text(" failed");
        failureCode_ = 0;
    }

    auto assigned = lastError_.TryAssign(StringView(message.CStr(), message.Length()));
    (void)assigned;
    failureTruncated_ = CopyTruncated(failureStage_, sizeof(failureStage_), stage);
    // 실패는 호출자가 결과·LastError로 받아 결정하는 쪽이 기록한다(LoggingSystem 13절).
    return Result<void>::Failure(timeline_.IsLost() ? ErrorCode::Destroyed
                                                    : ErrorCode::DependencyFailed);
}

Result<void> MetalDevice::Fail(const char* message) noexcept {
    auto assigned = lastError_.TryAssign(StringView(message, platform::CStringLength(message)));
    (void)assigned;
    failureTruncated_ = CopyTruncated(failureStage_, sizeof(failureStage_), message);
    failureCode_ = 0;
    return Result<void>::Failure(timeline_.IsLost() ? ErrorCode::Destroyed
                                                    : ErrorCode::DependencyFailed);
}

Result<void> MetalDevice::Reject(const Diagnostic& message) noexcept {
    auto assigned = lastError_.TryAssign(StringView(message.CStr(), message.Length()));
    (void)assigned;
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> MetalDevice::RejectDrawConstantSize(bool pipelineBound, usize bytes,
                                                 uint32 drawConstantBytes) noexcept {
    Diagnostic message;
    if (!pipelineBound) {
        message.Text("SetDrawConstants needs a pipeline bound while recording");
    } else {
        message.Text("SetDrawConstants got ")
            .Number(bytes > NumericLimits<uint32>::Max() ? NumericLimits<uint32>::Max()
                                                         : static_cast<uint32>(bytes))
            .Text(" bytes but the bound pipeline declares drawConstantBytes ")
            .Number(drawConstantBytes);
    }

    return Reject(message);
}

Result<uint64> MetalDevice::CommitCommands(id<MTLCommandBuffer> commands) noexcept {
    if (timeline_.IsLost()) {
        return Result<uint64>::Failure(ErrorCode::Destroyed);
    }

    const uint64 value = fenceValue_ + 1;
    [commands encodeSignalEvent:event_.Get() value:value];
    // 실패한 command buffer는 장치 손실로 본다. 손실 표지를 세우고 event를 최대 값으로 올려
    // 기다리는 쪽을 깨운다. 뒤에 제출한 command buffer의 신호가 event 값을 덮어도 표지는 남는다
    // (완료 처리기는 장치보다 오래 살 수 있으므로 event와 표지만 붙든다 — MRC block은 캡처한
    // 객체를 retain한다).
    id<MTLSharedEvent> event = event_.Get();
    RocksMetalLossFlag* loss = loss_.Get();
    [commands addCompletedHandler:^(id<MTLCommandBuffer> buffer) {
      if ([buffer status] == MTLCommandBufferStatusError) {
          NSError* error = [buffer error];
          const char* reason = error != nil ? [[error localizedDescription] UTF8String] : "";
          Log::Error(LogGraphicsMetal, "Metal command buffer failed: {Reason}",
                     StringView(reason != nullptr ? reason : ""));
          platform::AtomicStore<platform::MemoryOrder::Release>(&loss->lost, 1u);
          [event setSignaledValue:LostFenceValue];
      }
    }];
    [commands commit];
    fenceValue_ = value;
    timeline_.Submitted(value, nullptr);
    return Result<uint64>::Success(value);
}

uint64 MetalDevice::CompletedFence() noexcept {
    const uint64 completed = [event_.Get() signaledValue];
    if (completed == LostFenceValue ||
        platform::AtomicLoad<platform::MemoryOrder::Acquire>(&loss_.Get()->lost) != 0) {
        timeline_.MarkLost();
        if (platform::AtomicExchange<platform::MemoryOrder::AcquireRelease>(&lossLogged_, 1u) ==
            0) {
            Log::Error(LogGraphicsMetal,
                       "Metal device {Adapter} lost after a failed command buffer; every later "
                       "call fails",
                       adapterName_.View());
        }

        return LostFenceValue;
    }

    timeline_.Publish(completed);
    return completed;
}

Result<void> MetalDevice::WaitFenceOwner(uint64 value) noexcept {
    (void)WaitEventValue(event_.Get(), listener_.Get(), ownerSemaphore_, loss_.Get(), value);
    (void)CompletedFence();
    if (timeline_.IsLost()) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return Result<void>::Success();
}

void MetalDevice::RetireObjects(ObjRef<id> (&objects)[MaxRetiredObjects],
                                CountedDeviceMemory&& counted) noexcept {
    Retired entry;
    entry.counted = Move(counted);
    entry.counted.BeginRetiring();
    for (usize index = 0; index < MaxRetiredObjects; ++index) {
        entry.objects[index] = Move(objects[index]);
    }

    // 제출된 작업은 모두 signal 뒤에 있으므로 마지막 signal 값이 끝나면 더 쓰지 않는다. 기록 중이면
    // 아직 제출하지 않은 프레임이 쓸 수 있으므로 그 프레임의 signal 값을 EndFrame에서 정한다.
    entry.fenceValue = fenceValue_;
    entry.pending = recording_;
    entry.uploadPending = uploadOps_.Size() != 0;
    auto pushed = retired_.TryPushBack(Move(entry));
    if (!pushed) {
        platform::Fatal("Metal retire list capacity invariant violated");
    }
}

void MetalDevice::KeepUntilDestruction(ObjRef<id>&& object) noexcept {
    Retired entry;
    entry.fenceValue = RetainUntilDestructionFence;
    entry.objects[0] = Move(object);
    auto pushed = retired_.TryPushBack(Move(entry));
    if (!pushed) {
        // 기록할 공간조차 없으면 해제하지 않고 버린다(GPU가 읽는 중일 수 있는 메모리를 놓는
        // 것보다 낫다).
        (void)entry.objects[0].Detach();
    }
}

Result<void> MetalDevice::ReserveRetireCapacity(usize extra) noexcept {
    const usize live = buffers_.Size() + bufferViews_.Size() + textures_.Size() +
                       pipelines_.Size() + readbacks_.Size() + swapChains_.Size() +
                       constantBuffers_.Size();
    return retired_.TryEnsureCapacity(retired_.Size() + live + extra);
}

void MetalDevice::AssignPendingRetires(uint64 value) noexcept {
    for (Retired& entry : retired_) {
        if (entry.pending) {
            entry.pending = false;
            entry.fenceValue = value;
        }
    }
}

void MetalDevice::AssignPendingUploads(uint64 value) noexcept {
    for (Retired& entry : retired_) {
        if (entry.uploadPending) {
            entry.uploadPending = false;
            entry.fenceValue = value > entry.fenceValue ? value : entry.fenceValue;
        }
    }

    for (DedicatedUpload& upload : dedicated_) {
        if (upload.uploadPending) {
            upload.uploadPending = false;
            upload.fenceValue = value;
        }
    }
}

void MetalDevice::ProcessRetired() noexcept {
    const uint64 completed = CompletedFence();
    ring_.Reclaim(completed);
    staging_->Reclaim(completed);
    for (usize index = retired_.Size(); index > 0; --index) {
        const Retired& entry = retired_[index - 1];
        if (entry.pending || entry.uploadPending || entry.fenceValue > completed) {
            continue;
        }

        auto removed = retired_.TryRemoveAtSwap(index - 1);
        (void)removed;
    }

    for (usize index = dedicated_.Size(); index > 0; --index) {
        const DedicatedUpload& upload = dedicated_[index - 1];
        if (upload.uploadPending || upload.fenceValue > completed) {
            continue;
        }

        auto removed = dedicated_.TryRemoveAtSwap(index - 1);
        (void)removed;
    }
}

Result<StagingMemory> SharedStagingSource::CreateStaging(uint64 bytes) noexcept {
    id<MTLBuffer> buffer = [device newBufferWithLength:static_cast<NSUInteger>(bytes)
                                               options:MTLResourceStorageModeShared];
    if (buffer == nil) {
        return Result<StagingMemory>::Failure(ErrorCode::OutOfMemory);
    }

    StagingMemory staging;
    // +1 참조를 StagingMemory가 쥐고 DestroyStaging이 놓는다.
    staging.resource = buffer;
    staging.data = static_cast<uint8*>([buffer contents]);
    staging.size = bytes;
    return Result<StagingMemory>::Success(staging);
}

void SharedStagingSource::DestroyStaging(const StagingMemory& memory) noexcept {
    id<MTLBuffer> buffer = static_cast<id<MTLBuffer>>(memory.resource);
    [buffer release];
}

} // namespace metal

Result<UniquePtr<Device>> CreateMetalDevice(Allocator& allocator, const DeviceDesc& desc,
                                            DeviceCreateReport* report) noexcept {
    auto created = UniquePtr<metal::MetalDevice>::TryMake(allocator, allocator);
    if (!created) {
        if (report != nullptr) {
            *report = DeviceCreateReport{};
            report->code = created.Error();
        }

        return Result<UniquePtr<Device>>::Failure(created.Error());
    }

    auto initialized = created.Value()->Initialize(desc);
    if (!initialized) {
        if (report != nullptr) {
            created.Value()->FillReport(initialized.Error(), *report);
        }

        return Result<UniquePtr<Device>>::Failure(initialized.Error());
    }

    if (report != nullptr) {
        *report = DeviceCreateReport{};
    }

    const DeviceInfo info = created.Value()->Info();
    Log::Info(LogGraphicsMetal, "Created {Backend} device on {Adapter} (validation {Validation})",
              BackendName(info.backend), info.adapterName, info.validationEnabled);
    return Result<UniquePtr<Device>>::Success(UniquePtr<Device>(Move(created.Value())));
}

} // namespace rocks::graphics
