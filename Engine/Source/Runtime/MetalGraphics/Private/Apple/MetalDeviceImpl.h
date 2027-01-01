#pragma once

#include <Graphics/ShaderBindings.h>

#include "MetalCommon.h"
#include "MetalPixelFormats.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Text/String.h>
#include <Graphics/CountedDeviceMemory.h>
#include <Graphics/DeviceOwnership.h>
#include <Graphics/FenceTimeline.h>
#include <Graphics/GraphicsLog.h>
#include <Graphics/PipelineCompileState.h>
#include <Graphics/SplitTransitionTracker.h>
#include <Graphics/StagingPool.h>
#include <Graphics/SubstituteTextures.h>
#include <Graphics/UploadRing.h>
#include <MetalGraphics/MetalDevice.h>
#include <Platform/Sync.h>

#include <dispatch/dispatch.h>

// 실패한 command buffer가 남기는 장치 손실 표지다(완료 처리기가 세우고 장치·fence 관찰자가
// 읽는다). event 값만으로는 뒤에 제출한 command buffer의 신호가 손실 값을 덮을 수 있어 따로 둔다.
// 완료 처리기는 장치보다 오래 살 수 있으므로 참조 계수 객체다(block이 retain한다).
@interface RocksMetalLossFlag : NSObject {
@public
    rocks::uint32 lost;
}
@end

// Metal 장치 구현의 선언이다. 정의는 기능별 파일에 나눈다(D3D11 backend와 같은 나눔).
// - MetalDevice.mm: 생성·장치 능력·장치 정보·fence·소유권·회수
// - MetalResources.mm: 스왑체인·버퍼·버퍼 view·텍스처·view·셰이더·파이프라인·샘플러·상수
// 버퍼·Retire
// - MetalFrame.mm: 프레임·패스 시작과 제출, 기록(CommandContext)
// - MetalNative.mm: 외부 SDK(MetalFX)의 native 접근
// - MetalUpload.mm: 업로드 기록·ring·staging·readback·WaitIdle
namespace rocks::graphics::metal {

struct BufferRecord {
    ObjRef<id<MTLBuffer>> buffer;
    uint64 size = 0;
    BufferDesc desc;
    // Private 저장소다(MetalDevice::shaderBuffersPrivate_). CPU가 contents를 볼 수 없어 읽기는
    // blit이다.
    bool privateStorage = false;
    CountedDeviceMemory counted;
};

// 버퍼 view(GX2)다. 구조화·raw view는 버퍼 구간(buffer, offset, bytes), typed view는 버퍼 위의
// texture buffer(texture)다. 둘 다 버퍼 참조를 쥐므로 버퍼를 먼저 놓아도 산다.
struct BufferViewRecord {
    ObjRef<id<MTLBuffer>> buffer;
    ObjRef<id<MTLTexture>> texture;
    uint64 offset = 0;
    uint64 bytes = 0;
    PixelFormat format = PixelFormat::Unknown;
    BufferViewKind kind = BufferViewKind::Typed;
    ViewAccess access = ViewAccess::Read;
    PixelShaderType shaderType = PixelShaderType::None;
    // 구조화 view의 원소 byte다(셰이더 선언 stride와 대조한다).
    uint32 stride = 0;
};

struct TextureRecord {
    // 텍스처(view면 원 텍스처의 MTLTexture view)다.
    ObjRef<id<MTLTexture>> texture;
    // 셰이더가 읽는 swizzle view다. Metal은 RenderTarget·ShaderWrite 텍스처에 swizzle을 둘 수
    // 없으므로 그런 텍스처의 swizzle은 이 view가 진다(D3D12처럼 읽기에만 적용). 없으면 texture를
    // 읽는다.
    ObjRef<id<MTLTexture>> sampleView;
    // 이 텍스처가 차지하는 장치 메모리다(view면 비어 있다).
    CountedDeviceMemory counted;
    TextureDimension dimension = TextureDimension::Texture2D;
    uint32 width = 0;
    uint32 height = 0;
    // 3D 깊이다(다른 차원은 1).
    uint32 depth = 1;
    uint32 mipLevels = 1;
    // subresource slice 수(TextureSliceCount)다.
    uint32 slices = 1;
    // view(CreateTextureView)면 view가 읽는 형식, 아니면 텍스처 형식이다.
    PixelFormat format = PixelFormat::Unknown;
    bool renderTarget = false;
    bool depthTarget = false;
    TextureUsage usage = TextureUsage::Sampled;
    uint32 sampleCount = 1;
    // 다른 텍스처의 자원을 공유하는 view다. 업로드·readback·그리기 대상이 될 수 없다.
    bool view = false;
    // view면 원 텍스처의 기록이다(원 텍스처의 샘플러를 바꿀 때 따라간다, SetTextureSampler). 자원은
    // view가 스스로 붙들므로 원 텍스처를 먼저 Retire해 stale이어도 된다.
    SlotHandle source;
    // 셰이더가 읽을 수 있다(형식이 Sampled). 아니면 SetTexture는 대체 텍스처로 대신한다.
    bool sampled = false;
    // 쓰기 view(ViewAccess::ReadWrite)다.
    bool writable = false;
    // 샘플러 캐시의 객체다(장치 수명 동안 산다).
    id<MTLSamplerState> sampler = nil;
    // 요청 샘플러다(maxAnisotropy 0 그대로 — 장치 기본 이방성이 바뀌면 sampler를 다시 푼다,
    // Docs/Design/Renderer 33장).
    SamplerDesc requestedSampler{};
    bool comparison = false;
};

// 기록에서 되찾은 텍스처 설정이다(공용 검사에 넘긴다 — 용도와 샘플러는 넣지 않는다).
inline TextureDesc DescribeRecord(const TextureRecord& record) noexcept {
    TextureDesc desc;
    desc.dimension = record.dimension;
    desc.width = record.width;
    desc.height = record.height;
    desc.depth = record.depth;
    desc.arraySize = TextureArraySizeFromSlices(record.dimension, record.slices);
    desc.format = record.format;
    desc.mipLevels = record.mipLevels;
    desc.sampleCount = record.sampleCount;
    return desc;
}

// mip level의 깊이 면 수다(3D만 1보다 크다).
inline uint32 MipDepth(const TextureRecord& record, uint32 level) noexcept {
    return record.dimension == TextureDimension::Texture3D ? MipExtent(record.depth, level) : 1u;
}

// mip level 하나의 데이터 byte다(모든 slice·깊이 면, TextureMipBytes와 같은 값).
inline uint64 MipBytes(const TextureRecord& record, uint32 level) noexcept {
    return PixelFormatImageBytes(record.format, MipExtent(record.width, level),
                                 MipExtent(record.height, level)) *
           MipDepth(record, level) * record.slices;
}

// 셰이더 크기 side table이 없음을 나타내는 값이다.
inline constexpr uint32 NoSizeIndex = NumericLimits<uint32>::Max();

struct PipelineRecord {
    // 고정 slot 표(셰이더 layout의 Metal 인덱스)다.
    PipelineSlots slots;
    ObjRef<id<MTLRenderPipelineState>> state;
    // compute 파이프라인 상태와 셰이더의 스레드 그룹 크기(ShaderMetalCodeHeader)다.
    ObjRef<id<MTLComputePipelineState>> computeState;
    MTLSize threads = {0, 0, 0};
    bool compute = false;
    // compute가 쓰는 버퍼 view slot과 쓰기 텍스처 slot 마스크다.
    DrawBufferSlots writeSlots;
    uint32 writeTextures = 0;
    // 스왑체인 패스용 변형이다(색 0이 RGBA8UnormSrgb·RGBA8Unorm인 파이프라인을 BGRA8Unorm_sRGB·
    // BGRA8Unorm으로, 처음 쓸 때 만든다). descriptor는 그 변형을 만들 원본이다.
    ObjRef<id<MTLRenderPipelineState>> swapState;
    ObjRef<MTLRenderPipelineDescriptor*> descriptor;
    ObjRef<id<MTLDepthStencilState>> depthStencil;
    MTLPrimitiveType primitive = MTLPrimitiveTypeTriangle;
    MTLCullMode cull = MTLCullModeNone;
    MTLTriangleFillMode fill = MTLTriangleFillModeFill;
    float depthBias = 0.0f;
    float depthBiasSlope = 0.0f;
    float depthBiasClamp = 0.0f;
    bool depthClamp = false;
    // stream별 stride와 배치가 선언한 stream mask다.
    uint32 strides[MaxVertexStreams] = {};
    uint32 streamMask = 0;
    DrawBufferSlots bufferSlots;
    uint32 drawConstantBytes = 0;
    // 단계(VS·PS·CS, ConstantBufferStageIndex)마다 셰이더 버퍼 크기 side table의 buffer
    // 인덱스다(없으면 NoSizeIndex).
    uint32 sizeIndex[3] = {NoSizeIndex, NoSizeIndex, NoSizeIndex};
    bool writesDepthStencil = false;
    // 표본 수(PipelineDesc::sampleCount)다. draw는 pass attachment 표본 수와 같아야 한다(다르면
    // 무시 — IgnoredDraws).
    uint32 sampleCount = 1;
    // 스왑체인 패스 변형의 색 0 형식이다(Invalid면 변형이 없다).
    MTLPixelFormat swapFormat = MTLPixelFormatInvalid;
};

// 창 view의 CAMetalLayer다. drawable은 BeginFrame이 처음 얻어 present할 때까지 쥔다.
struct SwapChainRecord {
    ObjRef<CAMetalLayer*> layer;
    // 창 view(NSView*·UIView*)다. 메인 스레드에서 놓는다.
    ObjRef<NSObject*> view;
    ObjRef<id<CAMetalDrawable>> drawable;
    // drawable 텍스처의 BGRA8Unorm view다(SwapChainEncoding::Raw 패스가 처음 쓸 때 만든다).
    ObjRef<id<MTLTexture>> rawView;
    uint32 width = 0;
    uint32 height = 0;
    bool vsync = true;
    SwapChainColorSpace colorSpace = SwapChainColorSpace::Srgb;
    // drawable을 얻지 못한 상태다(BeginFrame은 DependencyFailed).
    bool broken = false;
    // present하지 않은 기록이 이 drawable에 그렸다. load Load는 이때만 받는다.
    bool frameOpen = false;
};

// 상수 버퍼 handle 하나다(RenderBase 9.11절). Shared 버퍼이고 갱신은 늘 새 버퍼로 옮긴다(rename).
struct ConstantBufferRecord {
    ObjRef<id<MTLBuffer>> buffer;
    ConstantBufferLifetime lifetime = ConstantBufferLifetime::SingleFrame;
    uint32 bytes = 0;
};

// 비동기 readback 하나다. fence가 끝나면 staging 버퍼(빈틈 없는 행)에 있다.
struct ReadbackRecord {
    ObjRef<id<MTLBuffer>> staging;
    uint64 fenceValue = 0;
    uint32 width = 0;
    uint32 height = 0;
    uint32 bytesPerPixel = 0;
};

// fence 완료 뒤에 놓을 Objective-C 객체들이다.
struct Retired {
    ObjRef<id> objects[MaxRetiredObjects];
    CountedDeviceMemory counted;
    uint64 fenceValue = 0;
    // 아직 실행하지 않은 업로드 기록이 이 자원을 쓸 수 있다.
    bool uploadPending = false;
    // 기록 중인(아직 제출하지 않은) 프레임이 쓸 수 있다.
    bool pending = false;
};

// ring에 자리가 없어 따로 잡은 업로드 원본 버퍼와, ring을 키우며 놓은 옛 버퍼다. 그 업로드 묶음의
// fence 뒤에 놓는다.
struct DedicatedUpload {
    ObjRef<id<MTLBuffer>> buffer;
    uint64 fenceValue = 0;
    bool uploadPending = true;
};

// 소유 스레드의 다음 제출이 업로드 command buffer의 blit으로 실행할 명령 하나다. 객체는 자원 표·
// 회수 항목(uploadPending)·ring·staging pool이 실행 때까지 살려 둔다.
struct UploadOp {
    enum class Kind : uint8 {
        // buffer[bufferOffset, + size) → target[targetOffset]
        BufferToBuffer,
        // buffer(bufferOffset, bytesPerRow, bytesPerImage) → texture(slice, level, origin, extent)
        BufferToTexture,
        // texture(slice, level, extent) → buffer(bufferOffset, bytesPerRow, bytesPerImage)
        TextureToBuffer,
        // target[targetOffset, + size)를 0으로 채운다
        BufferZero,
        // texture(sourceSlice 0부터, level부터) → targetTexture(targetLevel부터), 모든 slice와
        // mipCount개의 mip
        TextureToTexture
    };

    Kind kind = Kind::BufferToBuffer;
    id<MTLBuffer> buffer = nil;
    uint64 bufferOffset = 0;
    uint64 bytesPerRow = 0;
    uint64 bytesPerImage = 0;
    id<MTLBuffer> target = nil;
    uint64 targetOffset = 0;
    uint64 size = 0;
    id<MTLTexture> texture = nil;
    uint32 slice = 0;
    uint32 level = 0;
    MTLSize extent = {1, 1, 1};
    // BufferToTexture의 대상 원점이거나 TextureToBuffer의 원본 원점이다(mip 전체는 0 — 사각형
    // 갱신과 3D의 깊이 면 하나를 읽는 readback만 쓴다).
    MTLOrigin origin = {0, 0, 0};
    MTLBlitOption options = MTLBlitOptionNone;
    // TextureToTexture의 대상과 구간이다.
    id<MTLTexture> targetTexture = nil;
    uint32 targetLevel = 0;
    uint32 sliceCount = 1;
    uint32 mipCount = 1;
};

// 스트리밍 staging 메모리(Shared MTLBuffer)를 만들고 없앤다(StagingPool의 backend).
class SharedStagingSource final : public StagingSource {
public:
    Result<StagingMemory> CreateStaging(uint64 bytes) noexcept override;
    void DestroyStaging(const StagingMemory& memory) noexcept override;

    id<MTLDevice> device = nil;
};

// fence 관찰 스레드가 제출 하나의 완료를 기다리는 경계다(MTLSharedEvent 알림과 semaphore).
// 장치가 손실되면 event 값이 LostFenceValue가 되어 대기가 풀리고 loss 표지가 선다.
class EventWaitSource final : public FenceWaitSource {
public:
    bool WaitSubmission(uint64 value, void* token) noexcept override;

    id<MTLSharedEvent> event = nil;
    MTLSharedEventListener* listener = nil;
    dispatch_semaphore_t semaphore = nullptr;
    RocksMetalLossFlag* loss = nil;
};

// event가 value에 닿을 때까지 기다린다(semaphore는 호출자 전용). 손실(event 손실 값 또는 loss
// 표지)이면 false다.
bool WaitEventValue(id<MTLSharedEvent> event, MTLSharedEventListener* listener,
                    dispatch_semaphore_t semaphore, RocksMetalLossFlag* loss,
                    uint64 value) noexcept;

class MetalDevice final : public Device, private CommandContext {
public:
    explicit MetalDevice(Allocator& allocator) noexcept;
    ~MetalDevice() override;

    // 장치를 만든다. 실패하면 FillReport가 원인을 옮긴다.
    Result<void> Initialize(const DeviceDesc& desc) noexcept;

    void FillReport(ErrorCode code, DeviceCreateReport& report) const noexcept;

    // --- Device ---

    Result<NativeDevice> GetNativeDevice() const noexcept override;
    DeviceInfo Info() const noexcept override;
    const DeviceCaps& Caps() const noexcept override;
    uint32 GetPixelFormatSampleCounts(PixelFormat format) const noexcept override;
    Result<BufferViewHandle> CreateBufferView(BufferHandle buffer,
                                              const BufferViewDesc& desc) noexcept override;
    Result<void> ReadBuffer(BufferHandle buffer, uint64 offset, Span<uint8> out) noexcept override;
    Result<SwapChainHandle> CreateSwapChain(const SwapChainDesc& desc) noexcept override;
    Result<void> ResizeSwapChain(SwapChainHandle swapChain, uint32 width,
                                 uint32 height) noexcept override;
    Result<void> SetSwapChainColorSpace(SwapChainHandle swapChain,
                                        SwapChainColorSpace colorSpace) noexcept override;
    Result<SwapChainDisplay> QuerySwapChainDisplay(SwapChainHandle swapChain) noexcept override;
    Result<BufferHandle> CreateBuffer(const BufferDesc& desc,
                                      Span<const uint8> initial) noexcept override;
    Result<BufferHandle> CreateZeroedBuffer(const BufferDesc& desc) noexcept override;
    Result<TextureHandle> CreateTexture(const TextureDesc& desc,
                                        Span<const uint8> pixels) noexcept override;
    Result<PipelineHandle> CreatePipeline(const PipelineDesc& desc) noexcept override;
    Result<PipelineHandle> CreateComputePipeline(const ComputePipelineDesc& desc) noexcept override;
    PixelFormatCaps GetPixelFormatCaps(PixelFormat format) const noexcept override;
    Result<TextureHandle> CreateTextureView(TextureHandle texture,
                                            const TextureViewDesc& desc) noexcept override;
    Result<TextureSubresources>
    GetTextureSubresources(TextureHandle texture) const noexcept override;
    Result<TextureViewInfo> GetTextureViewInfo(TextureHandle texture) noexcept override;
    Result<BufferViewInfo> GetBufferViewInfo(BufferViewHandle view) noexcept override;
    Result<void> ReadTexture(TextureHandle texture, uint32 mipLevel, uint32 plane,
                             Span<uint8> out) noexcept override;
    using Device::BeginFrame;
    Result<CommandContext*> BeginFrame(const SwapChainPassDesc& desc) noexcept override;
    Result<CommandContext*> BeginPass(const PassDesc& pass) noexcept override;
    Result<GpuFencePoint> EndFrame() noexcept override;
    Result<void> ReadPixels(TextureHandle target, Span<uint8> out) noexcept override;
    void Retire(BufferHandle buffer) noexcept override;
    void Retire(BufferViewHandle view) noexcept override;
    Result<ConstantBufferHandle> CreateConstantBuffer(ConstantBufferLifetime lifetime,
                                                      Span<const uint8> contents) noexcept override;
    Result<void> UpdateConstantBuffer(ConstantBufferHandle buffer,
                                      Span<const uint8> contents) noexcept override;
    void Retire(ConstantBufferHandle buffer) noexcept override;
    void Retire(TextureHandle texture) noexcept override;
    void Retire(PipelineHandle pipeline) noexcept override;
    Result<ShaderHandle> CreateShader(const ShaderCodeDesc& desc) noexcept override;
    void Retire(ShaderHandle shader) noexcept override;
    void Retire(SwapChainHandle swapChain) noexcept override;
    void ReclaimCompleted() noexcept override;
    Result<void> WaitIdle() noexcept override;
    Result<void> UpdateBuffer(BufferHandle buffer, uint64 offset,
                              Span<const uint8> data) noexcept override;
    Result<void> UpdateTexture(TextureHandle texture, uint32 mipLevel,
                               Span<const uint8> pixels) noexcept override;
    Result<void> UpdateTextureRegion(TextureHandle texture, uint32 mipLevel,
                                     const TextureRegion2D& region, uint64 sourceRowPitch,
                                     Span<const uint8> pixels) noexcept override;
    Result<void> ClearRenderTexture(TextureHandle texture,
                                    const ClearColor& color) noexcept override;
    Result<GpuFencePoint> SubmitUploads() noexcept override;
    UploadStats UploadStatistics() const noexcept override;
    Result<StagingBuffer> AcquireStaging(uint64 bytes) noexcept override;
    Result<void> CopyTextureMips(TextureHandle destination, uint32 destinationMip,
                                 TextureHandle source, uint32 sourceMip,
                                 uint32 mipCount) noexcept override;
    Result<void> UploadBufferFromBuffer(BufferHandle destination, uint64 destinationOffset,
                                        BufferHandle source, uint64 sourceOffset,
                                        uint64 size) noexcept override;
    Result<void> UploadTextureFromStaging(TextureHandle texture, uint32 mipLevel,
                                          StagingHandle staging, uint64 offset) noexcept override;
    Result<void> UploadBufferFromStaging(BufferHandle buffer, uint64 destinationOffset,
                                         StagingHandle staging, uint64 sourceOffset,
                                         uint64 size) noexcept override;
    void ReleaseStaging(StagingHandle staging) noexcept override;
    StagingStats StagingStatistics() const noexcept override;
    Result<ReadbackRequest> RequestReadback(TextureHandle target, uint32 mipLevel,
                                            uint32 layer) noexcept override;
    Result<bool> TryReadback(ReadbackHandle readback, Span<uint8> out) noexcept override;
    void ReleaseReadback(ReadbackHandle readback) noexcept override;
    usize CollectTimestamps(Span<TimestampSample> out) noexcept override;
    Result<ClockCalibration>
    CalibrateClocks(QueueKind queue = QueueKind::Graphics) noexcept override;
    GpuFencePoint LastSubmittedFence(QueueKind queue = QueueKind::Graphics) const noexcept override;
    Result<void> QueueWait(QueueKind queue, GpuFencePoint point) noexcept override;
    Result<bool> IsFenceComplete(GpuFencePoint point) const noexcept override;
    Result<platform::WaitResult> WaitFence(GpuFencePoint point, uint32 timeoutMs) noexcept override;
    Result<void> NotifyFence(GpuFencePoint point, FenceCallback callback,
                             void* context) noexcept override;
    bool IsLost() const noexcept override;
    bool IsOwnerThread() const noexcept override;
    Result<void> ReleaseOwnership() noexcept override;
    Result<void> AcquireOwnership() noexcept override;
    uint64 RejectedCalls() const noexcept override;
    StringView LastError() const noexcept override;
    uint64 IgnoredDraws() const noexcept override;
    uint64 NullTextureBindings() const noexcept override;
    Result<void> SetDefaultMaxAnisotropy(uint32 maxAnisotropy) noexcept override;
    Result<void> SetTextureSampler(TextureHandle texture,
                                   const SamplerDesc& sampler) noexcept override;
    uint32 DefaultMaxAnisotropy() const noexcept override;
    uint64 ValidationErrorCount() const noexcept override;
    usize PendingRetireCount() const noexcept override;
    Result<uint64> TextureAllocationBytes(const TextureDesc& desc) const noexcept override;
    DeviceMemoryUsage QueryMemoryUsage() const noexcept override;
    uint64 QueryMemoryBudget() const noexcept override;
    uint64 PresentCount() const noexcept override;

private:
    // 기록 대상(drawable 또는 BeginPass attachment)이다.
    struct Target {
        uint32 width = 0;
        uint32 height = 0;
        uint32 colorCount = 0;
        uint32 sampleCount = 1;
        // 색 0의 형식이다(스왑체인은 SwapChainPassFormat으로 공개한다 — CopyPassTarget 대조).
        PixelFormat format = PixelFormat::Unknown;
        // 스왑체인 drawable 패스다(Srgb 색 공간이면 색 0이 BGRA8Unorm_sRGB, Raw면 BGRA8Unorm).
        bool swapChain = false;
        // offscreen 패스의 색 0 텍스처다(스왑체인 패스는 null).
        TextureHandle texture;
        TextureHandle colors[MaxColorTargets];
        TextureHandle depth;
        bool depthReadOnly = false;
        bool hasStencil = false;
    };

    // 기록 중 묶인 정점·index 버퍼다.
    struct BoundVertexBuffer {
        BufferHandle buffer;
        uint64 offset = 0;
    };

    struct BoundIndexBuffer {
        BufferHandle buffer;
        IndexFormat format = IndexFormat::UInt16;
        uint64 offset = 0;
    };

    struct SamplerEntry {
        SamplerDesc desc;
        ObjRef<id<MTLSamplerState>> state;
    };

    // 업로드 원본 공간이다(ring 구간이거나 전용 버퍼). buffer[offset]이 data다.
    struct UploadSpace {
        uint8* data = nullptr;
        id<MTLBuffer> buffer = nil;
        uint64 offset = 0;
    };

    // (단계, slot)에 묶인 상수다. handle이 아니면 data(SetConstantData) — 4 KiB 이하는 CPU 사본
    // inlineConstants_, 넘으면 buffer다.
    struct BoundConstant {
        SlotHandle handle;
        bool data = false;
        uint32 bytes = 0;
        id<MTLBuffer> buffer = nil;
    };

    // --- CommandContext(MetalFrame.mm) ---

    void SetPipeline(PipelineHandle pipeline) noexcept override;
    void SetVertexBuffers(uint32 firstStream,
                          Span<const VertexBufferBinding> buffers) noexcept override;
    void SetIndexBuffer(BufferHandle buffer, IndexFormat format, uint64 offset) noexcept override;
    void SetTexture(ShaderStage stage, uint32 slot, TextureHandle texture) noexcept override;
    void ClearTexture(ShaderStage stage, uint32 slot) noexcept override;
    Result<void> SetSampler(ShaderStage stage, uint32 slot,
                            const SamplerDesc* sampler) noexcept override;
    void SetBufferView(uint32 slot, BufferViewHandle view) noexcept override;
    Result<void> SetDrawConstants(Span<const uint8> bytes) noexcept override;
    void SetConstantBuffer(ShaderStage stage, uint32 slot,
                           ConstantBufferHandle buffer) noexcept override;
    Result<void> SetConstantData(ShaderStage stage, uint32 slot,
                                 Span<const uint8> bytes) noexcept override;
    void Draw(uint32 vertexCount, uint32 instanceCount, uint32 firstVertex) noexcept override;
    void DrawIndexed(uint32 indexCount, uint32 instanceCount, uint32 firstIndex) noexcept override;
    void DrawIndirect(BufferHandle arguments, uint64 offset) noexcept override;
    void DrawIndexedIndirect(BufferHandle arguments, uint64 offset) noexcept override;
    void Dispatch(uint32 groupCountX, uint32 groupCountY, uint32 groupCountZ) noexcept override;
    void DispatchIndirect(BufferHandle arguments, uint64 offset) noexcept override;
    void SetWritableBufferView(uint32 slot, BufferViewHandle view) noexcept override;
    void SetWritableTexture(uint32 slot, TextureHandle view) noexcept override;
    void SetViewport(const Viewport& viewport) noexcept override;
    void SetScissor(const ScissorRect& scissor) noexcept override;
    void SetStencilReference(uint32 reference) noexcept override;
    Result<void> CopyBuffer(BufferHandle destination, uint64 destinationOffset, BufferHandle source,
                            uint64 sourceOffset, uint64 size) noexcept override;
    Result<void> CopyTexture(TextureHandle destination, TextureHandle source) noexcept override;
    Result<void> CopyTextureRegion(TextureHandle destination, TextureHandle source,
                                   const TextureCopyRegion& region) noexcept override;
    Result<void> ClearWritableBufferView(BufferViewHandle view, uint32 value) noexcept override;
    Result<void> CopyPassTarget(TextureHandle destination) noexcept override;
    void Transition(Span<const ResourceTransition> transitions) noexcept override;
    SplitTransition BeginTransitions(Span<const ResourceTransition> transitions) noexcept override;
    void EndTransitions(SplitTransition split,
                        Span<const ResourceTransition> transitions) noexcept override;
    Result<uint64> WriteTimestamp() noexcept override;
    void PushMarker(StringView name) noexcept override;
    void PopMarker() noexcept override;
    // native 접근이다(MetalNative.mm).
    Result<NativeTexture> GetNativeTexture(TextureHandle texture) noexcept override;
    Result<NativeCommands> BeginNativeCommands() noexcept override;
    void EndNativeCommands() noexcept override;

    // --- 기록 도우미(MetalFrame.mm) ---

    // 기록을 연다: command buffer와 패스 descriptor를 만들고 attachment가 있으면 render encoder를
    // 연다(clear가 그때 실행된다).
    Result<void> BeginRecording(const Target& target, MTLRenderPassDescriptor* pass) noexcept;
    // render encoder가 없으면 연다(blit 뒤에는 Load로 다시 연다). 못 열면 nil이다.
    id<MTLRenderCommandEncoder> RenderEncoder() noexcept;
    // 열린 render encoder를 닫고 blit encoder를 연다.
    id<MTLBlitCommandEncoder> BlitEncoder() noexcept;
    // 열린 encoder를 모두 닫는다.
    void EndEncoders() noexcept;
    // compute encoder다(render·blit encoder를 닫고 연다).
    id<MTLComputeCommandEncoder> ComputeEncoder() noexcept;
    // 그리기 직전 조건을 보고 모든 상태를 encoder에 건다. 그릴 수 없으면 nil이다.
    id<MTLRenderCommandEncoder> PrepareDraw(bool indexed) noexcept;
    // dispatch 직전 조건을 보고 compute 상태를 건다. 할 수 없으면 nil이다.
    id<MTLComputeCommandEncoder> PrepareDispatch() noexcept;
    // 파이프라인이 읽는 상수 버퍼를 binder(render·compute encoder 감쌈, MetalFrame.mm)로 건다.
    // 하나라도 없거나 작으면 거짓이다.
    template <class Binder>
    bool ApplyConstants(const Binder& binder, const PipelineRecord& pipeline) noexcept;
    // 파이프라인 slot 표대로 텍스처·샘플러·버퍼 view·쓰기 자원과 크기 side table을 건다. 공유
    // 샘플러에 준 값이 없거나 쓰기 자원이 없으면 거짓이다.
    template <class Binder>
    bool ApplySlots(const Binder& binder, const PipelineRecord& pipeline) noexcept;
    // 지금 패스에 맞는 파이프라인 상태다(스왑체인 패스면 BGRA 변형).
    id<MTLRenderPipelineState> PipelineStateFor(PipelineRecord& pipeline) noexcept;
    // 텍스처 자리 binding에 묶인 텍스처다. 묶이지 않았거나 없어졌으면 그 자리의 모양과 값의 종류에
    // 맞는 대체 텍스처이고, 대체가 없는 모양이면 null이다(그리기를 무시한다).
    const TextureRecord* BoundTexture(uint32 stage,
                                      const PipelineSlotBinding& binding) const noexcept;
    // 짝 텍스처의 자리 pair에서 샘플러를 읽을 텍스처다. 묶이지 않았으면 대체 텍스처다.
    const TextureRecord* SamplerTexture(uint32 stage, uint32 pair) const noexcept;
    // 셰이더가 읽을 수 있는 묶인 텍스처다. 없으면 null이다.
    const TextureRecord* ReadableTexture(uint32 stage, uint32 slot) const noexcept;
    bool StreamsBound() const noexcept;
    bool BufferViewsBound() const noexcept;
    // 간접 인자 버퍼(Indirect 용도, offset 4 byte 배수, 범위 안)다. 아니면 nil이다.
    id<MTLBuffer> IndirectArguments(BufferHandle arguments, uint64 offset, uint64 bytes) noexcept;

    // --- 생성(MetalDevice.mm) ---

    void QueryCaps() noexcept;

    // --- 진단 ---

    // 진단 문자열에 단계와 NSError를 남기고 실패를 돌려준다. 장치가 손실되었으면 Destroyed다.
    Result<void> Fail(const char* stage, NSError* error) noexcept;
    Result<void> Fail(const char* message) noexcept;

    template <class T>
    Result<T> FailWith(const char* stage, NSError* error) noexcept {
        auto failed = Fail(stage, error);
        return Result<T>::Failure(failed.Error());
    }

    template <class T>
    Result<T> FailWith(const char* message) noexcept {
        auto failed = Fail(message);
        return Result<T>::Failure(failed.Error());
    }

    // 지금 실패 문구를 적을 곳이다. 문맥이 걸린 파이프라인 만들기면 그 호출의 문구고, 아니면
    // lastError_다.
    String& ErrorText() noexcept {
        return compiles_.ErrorText(lastError_);
    }

    // 잘못된 인자를 남기고 InvalidArgument를 돌려준다.
    Result<void> Reject(const Diagnostic& message) noexcept;
    Result<void> RejectDrawConstantSize(bool pipelineBound, usize bytes,
                                        uint32 drawConstantBytes) noexcept;

    template <class T>
    Result<T> UnsupportedFormat(PixelFormat format) noexcept {
        Diagnostic message;
        message.Text("pixel format ")
            .Text(PixelFormatName(format))
            .Text(" is not supported for this use by the Metal device");
        auto assigned = ErrorText().TryAssign(StringView(message.CStr(), message.Length()));
        (void)assigned;
        return Result<T>::Failure(ErrorCode::Unsupported);
    }

    PixelFormatCaps FormatCaps(PixelFormat format) const noexcept;

    // --- fence(MetalDevice.mm) ---

    // commands 끝에 다음 fence 값을 신호하고 commit한다(완료 처리기를 붙인다).
    Result<uint64> CommitCommands(id<MTLCommandBuffer> commands) noexcept;
    // 소유 스레드가 value 완료를 직접 기다린다.
    Result<void> WaitFenceOwner(uint64 value) noexcept;
    // GPU 완료 값이다. 손실이면 LostFenceValue다.
    uint64 CompletedFence() noexcept;

    // --- 회수(MetalDevice.mm) ---

    void RetireObjects(ObjRef<id> (&objects)[MaxRetiredObjects],
                       CountedDeviceMemory&& counted) noexcept;

    template <class... T>
    void Defer(ObjRef<T>&&... objects) noexcept {
        DeferCounted(CountedDeviceMemory(), Move(objects)...);
    }

    // 장치 메모리를 세는 자원을 넘긴다. 객체를 실제로 놓을 때 counted도 빠진다.
    template <typename... T>
    void DeferCounted(CountedDeviceMemory&& counted, ObjRef<T>&&... objects) noexcept {
        static_assert(sizeof...(T) <= MaxRetiredObjects, "too many objects for one retire entry");
        ObjRef<id> list[MaxRetiredObjects];
        usize index = 0;
        ((list[index++] = ObjRef<id>::Adopt(objects.Detach())), ...);
        RetireObjects(list, Move(counted));
    }

    void KeepUntilDestruction(ObjRef<id>&& object) noexcept;
    Result<void> ReserveRetireCapacity(usize extra) noexcept;
    void AssignPendingRetires(uint64 value) noexcept;
    void AssignPendingUploads(uint64 value) noexcept;
    void ProcessRetired() noexcept;

    // --- 자원(MetalResources.mm) ---

    Result<id<MTLSamplerState>> SamplerFor(const SamplerDesc& desc) noexcept;
    Result<TextureHandle> CreateWritableTextureView(TextureHandle texture,
                                                    const TextureRecord& source, PixelFormat format,
                                                    const ResolvedSubresourceRange& range,
                                                    TextureDimension dimension) noexcept;
    // layer의 drawable 크기를 맞춘다(메인 스레드).
    void ConfigureLayer(SwapChainRecord& record) noexcept;

    // --- 업로드(MetalUpload.mm) ---

    // 업로드 ring을 size byte가 들어갈 때까지 두 배씩 키운다(잠금 안). 옛 버퍼는 그것을 읽는
    // 업로드의 fence 뒤에 놓는다. 상한에 닿았거나, size가 상한보다 크거나, 메모리를 얻지 못하면
    // false이고 ring은 그대로다.
    bool GrowUploadRing(uint64 size) noexcept;
    Result<UploadSpace> StageUpload(uint64 size) noexcept;
    Result<void> PushUpload(const UploadOp& op) noexcept;
    void DropPendingWithoutRecords() noexcept;
    // CreateBuffer와 CreateZeroedBuffer의 본체다. zeroed면 initial은 비어 있다.
    Result<BufferHandle> CreateBufferWith(const BufferDesc& desc, Span<const uint8> initial,
                                          bool zeroed) noexcept;
    // 새 버퍼 전체를 0으로 채우는 blit을 쌓는다(잠금 안).
    Result<void> RecordBufferZero(id<MTLBuffer> target, uint64 size) noexcept;
    Result<void> RecordBufferUpload(id<MTLBuffer> target, uint64 offset,
                                    Span<const uint8> data) noexcept;
    // mip 하나(모든 slice·깊이 면, TextureDesc 초기 픽셀 배치)를 slice·plane마다 blit으로 올리는
    // 기록을 쌓는다(잠금 안). source[offset]이 pixels다.
    Result<void> RecordTextureUpload(const TextureRecord& record, uint32 mipLevel,
                                     id<MTLBuffer> source, uint64 offset) noexcept;
    // subresource(mip, slice) 하나의 plane 하나를 staging으로 복사해 읽는다(잠금 안, 소유 스레드).
    Result<void> ReadSubresource(const TextureRecord& record, uint32 mipLevel, uint32 slice,
                                 uint32 plane, Span<uint8> out) noexcept;
    Result<uint64> FlushUploadsLocked() noexcept;
    Result<void> WaitIdleLocked() noexcept;
    id<MTLRenderPipelineState> CopyPipelineFor(MTLPixelFormat format) noexcept;
    id<MTLLibrary> UtilityLibrary() noexcept;
    id<MTLComputePipelineState> FillPipeline() noexcept;
    Result<ReadbackRequest> RequestReadbackLocked(TextureHandle target, uint32 mipLevel,
                                                  uint32 layer) noexcept;
    Result<bool> TryReadbackLocked(ReadbackHandle handle, Span<uint8> out) noexcept;
    void ReleaseReadbackLocked(ReadbackHandle handle) noexcept;

    Allocator& allocator_;
    String adapterName_;
    String lastError_;
    // 만든 자원이 차지하는 장치 메모리다(QueryMemoryUsage). 자원 기록들이 가리키므로 표보다 먼저
    // 선언한다.
    DeviceMemoryCounter memoryCounter_;
    SlotArray<BufferRecord> buffers_;
    SlotArray<TextureRecord> textures_;
    SlotArray<PipelineRecord> pipelines_;
    SlotArray<SwapChainRecord> swapChains_;
    SlotArray<ReadbackRecord> readbacks_;
    SlotArray<BufferViewRecord> bufferViews_;
    SlotArray<ConstantBufferRecord> constantBuffers_;
    Array<Retired> retired_;
    Array<DedicatedUpload> dedicated_;
    Array<UploadOp> uploadOps_;
    SamplerEntry samplers_[SamplerCapacity];
    PixelFormatCaps formatCaps_[MaxPixelFormatNumber + 1] = {};
    uint32 sampleCounts_[MaxPixelFormatNumber + 1] = {};
    DeviceCaps caps_;
    // 셰이더 view를 만들 수 있는 버퍼를 Private로 만든다. iOS 시뮬레이터는 버퍼 위 linear
    // texture(typed view)를 Private 버퍼에만 만들어서, 초기 데이터·읽기를 blit으로 옮긴다
    // (Docs/Design/IosPlatform.ko.md 7.1절). 장치 생성 때 platform::RunsInSimulator()로 정한다.
    bool shaderBuffersPrivate_ = false;
    uint32 samplerCount_ = 0;
    ObjRef<id<MTLDevice>> device_;
    ObjRef<id<MTLCommandQueue>> queue_;
    ObjRef<id<MTLSharedEvent>> event_;
    ObjRef<RocksMetalLossFlag*> loss_;
    ObjRef<MTLSharedEventListener*> listener_;
    dispatch_semaphore_t ownerSemaphore_ = nullptr;
    dispatch_semaphore_t watcherSemaphore_ = nullptr;
    // 마지막으로 신호한 fence 값이다.
    uint64 fenceValue_ = 0;
    // 지금 기록의 command buffer·패스 descriptor·열린 encoder다.
    ObjRef<id<MTLCommandBuffer>> frameCommands_;
    ObjRef<MTLRenderPassDescriptor*> passDescriptor_;
    ObjRef<id<MTLRenderCommandEncoder>> renderEncoder_;
    ObjRef<id<MTLBlitCommandEncoder>> blitEncoder_;
    ObjRef<id<MTLComputeCommandEncoder>> computeEncoder_;
    // 이 기록에서 render encoder를 연 적이 있다(다시 열 때는 Load로 연다).
    bool renderOpened_ = false;
    // 스왑체인 패스 대상 복사(CopyPassTarget)의 그리기 파이프라인이다. drawable(BGRA8)과 대상
    // 텍스처(RGBA8) 형식이 달라 blit으로 옮길 수 없으므로 전체 화면 삼각형이 읽어 쓴다. 대상
    // 형식별로 처음 쓸 때 만든다.
    struct CopyPipeline {
        MTLPixelFormat format = MTLPixelFormatInvalid;
        ObjRef<id<MTLRenderPipelineState>> state;
    };
    static constexpr uint32 CopyPipelineCapacity = 4;
    // 장치 내부 셰이더 라이브러리와 32 bit 채우기 kernel(ClearWritableBufferView)이다.
    ObjRef<id<MTLLibrary>> utilityLibrary_;
    ObjRef<id<MTLComputePipelineState>> fillPipeline_;
    CopyPipeline copyPipelines_[CopyPipelineCapacity];
    uint32 copyPipelineCount_ = 0;
    // 그리기별 상수의 CPU 사본이다(기록 시작 때 0).
    alignas(16) uint8 constantValues_[MaxDrawConstantBytes] = {};
    // SetConstantData 사본(4 KiB 이하)이다.
    alignas(16) uint8
        inlineConstants_[ConstantBufferStageCount][MaxConstantBufferSlots][MaxInlineBytes] = {};
    BoundConstant boundConstants_[ConstantBufferStageCount][MaxConstantBufferSlots] = {};
    Target target_;
    SwapChainHandle presentTarget_;
    bool presentOnEnd_ = false;
    uint64 presents_ = 0;
    SubstituteTextures substitutes_;
    SlotHandle boundPipeline_;
    BoundVertexBuffer boundVertex_[MaxVertexStreams];
    BoundIndexBuffer boundIndex_;
    BufferViewHandle boundViews_[MaxDrawBufferViews];
    // compute 쓰기 slot이다(버퍼와 텍스처가 같은 번호 공간 — 나중에 묶은 하나만 남는다).
    BufferViewHandle boundWriteViews_[MaxDrawBufferViews];
    TextureHandle boundWriteTextures_[MaxDrawBufferViews];
    SlotHandle boundTextures_[ConstantBufferStageCount][MaxResourceSlots] = {};
    id<MTLSamplerState> boundSamplers_[ConstantBufferStageCount][MaxResourceSlots] = {};
    uint32 stencilReference_ = 0;
    MTLViewport viewport_ = {};
    MTLScissorRect scissor_ = {};
    uint64 ignoredDraws_ = 0;
    uint64 nullTextureBindings_ = 0;
    uint64 validationErrors_ = 0;
    uint32 markerDepth_ = 0;
    // 장치 손실을 이미 남겼는지다(원자 변수).
    uint32 lossLogged_ = 0;
    EventWaitSource fenceSource_;
    FenceTimeline timeline_;
    DeviceOwnership ownership_;
    // 장치 내부 잠금이다(자원 표·업로드 기록·회수 목록). fence API는 잡지 않는다.
    mutable platform::Mutex gate_;
    // 파이프라인을 만드는 동안의 상태다(gate_가 지킨다).
    PipelineCompileState compiles_;
    UploadRingAllocator ring_;
    ObjRef<id<MTLBuffer>> ringBuffer_;
    uint8* ringData_ = nullptr;
    uint64 dedicatedUploads_ = 0;
    SharedStagingSource stagingSource_;
    UniquePtr<StagingPool> staging_;
    SplitTransitionTracker splits_;
    DeviceShaderTable shaders_;
    bool recording_ = false;
    // 외부 기록이 열려 있다(BeginNativeCommands).
    bool nativeOpen_ = false;
    // 장치 기본 이방성이다(SetDefaultMaxAnisotropy — 1–16·장치 한도로 자른 값, gate_ 아래).
    uint32 defaultMaxAnisotropy_ = DefaultDeviceMaxAnisotropy;
    bool validation_ = false;
    char failureStage_[48] = {};
    int64 failureCode_ = 0;
    bool failureTruncated_ = false;
};

} // namespace rocks::graphics::metal
