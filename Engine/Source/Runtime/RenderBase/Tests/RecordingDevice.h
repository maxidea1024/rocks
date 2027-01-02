#pragma once

#include <Core/Containers/Array.h>
#include <Graphics/CountedDeviceMemory.h>
#include <Graphics/Device.h>
#include <Graphics/DeviceMemoryCounter.h>
#include <Graphics/DeviceOwnership.h>
#include <Graphics/FenceTimeline.h>
#include <Graphics/PipelineCompileContext.h>
#include <Graphics/SplitTransitionTracker.h>
#include <Graphics/SubresourceStates.h>
#include <Graphics/StagingPool.h>
#include <Graphics/TimestampRing.h>
#include <Platform/Thread.h>

namespace rocks::render::testing {

// 기록 backend다(Docs/Design/RenderBase 5.7절 "기록 backend 대조"). 장치 호출을 순서대로
// 기록하고 GPU 완료를 시험이 정한다(HoldCompletions). 렌더 lane의 인라인·lane 모드 결과 비교, slot
// 대기, 장치 손실 주입, 소유권 이관 중 표면 작업 시험에 쓴다.
//
// 기록 대상은 상태를 바꾸는 호출(생성·Begin·그리기·제출·Retire·스왑체인)이다.
// 회수(ReclaimCompleted가 실제로 지운 수)·소유권 이관은 fence 완료 시점에 따라 위치가 달라지므로
// 기록 열에 넣지 않고 계수로 센다.
class RecordingDevice final : public graphics::Device, private graphics::CommandContext {
public:
    enum class Op : uint8 {
        CreateSwapChain,
        ResizeSwapChain,
        // value는 SwapChainColorSpace 번호다. 거부된 호출과 같은 값은 넣지 않는다.
        SetSwapChainColorSpace,
        CreateBuffer,
        CreateTexture,
        CreatePipeline,
        // 스왑체인 기록 시작이다. value는 SwapChainPassValue(load, present)다.
        BeginFrame,
        BeginOffscreen,
        SetPipeline,
        SetVertexBuffers,
        SetIndexBuffer,
        // value는 ResourceValue(단계, slot, 묶은 텍스처가 유효하면 1)다.
        SetTexture,
        // value는 ResourceValue(단계, slot, 0)다. 범위 밖 호출은 넣지 않는다.
        ClearTexture,
        // value는 ResourceValue(단계, slot, 준 값이 있으면 1 + 필터 번호, 지우면 0)다. 거부된
        // 호출은 넣지 않는다.
        SetSampler,
        // value는 받은 byte 수(위 32 bit)와 첫 float × 255(아래 32 bit)다. 거부된 호출은 넣지
        // 않는다.
        SetDrawConstants,
        Draw,
        DrawIndexed,
        CopyPassTarget,
        EndFrame,
        RetireBuffer,
        RetireTexture,
        RetirePipeline,
        RetireSwapChain,
        WaitIdle,
        UpdateBuffer,
        UpdateTexture,
        // value는 (mip << 32) | 원본 byte다. 사각형은 LastTextureRegion()이다.
        UpdateTextureRegion,
        // 색은 LastRenderTextureClear()다.
        ClearRenderTexture,
        // 값은 LastTextureSampler()다.
        SetTextureSampler,
        UploadFromStaging,
        // value는 MipCopies()의 순번이다.
        CopyTextureMips,
        // value는 BufferUploadCopies()의 순번이다.
        UploadBufferFromBuffer,
        RequestReadback,
        WriteTimestamp,
        PushMarker,
        PopMarker,
        // value는 TransitionLog의 순번이다.
        Transition,
        // 분리 전이 begin·end다. value는 짝 번호다(전이마다의 내용은 TransitionLog).
        BeginTransitions,
        EndTransitions,
        // 텍스처 view 생성이다. value는 (첫 mip << ViewOpMipShift) | mip 수다.
        CreateTextureView,
        // value는 묶은 view의 첫 mip이다(모르는 view면 NumericLimits<uint32>::Max()).
        SetWritableTexture,
        // async compute 기록 시작(PassDesc::queue = AsyncCompute)과 제출이다. EndCompute의 value는
        // compute queue fence 값이다.
        BeginCompute,
        EndCompute,
        // Device::QueueWait다. value는 QueueWaitValue(queue, point)다.
        QueueWait,
        // transient heap·placed 자원(GX12)이다. CreatePlaced의 value는 heap 안 offset, Acquire의
        // value는 획득한 자원의 slot 번호(버퍼면 AcquireBufferBit을 더한다)다.
        CreateTransientHeap,
        CreatePlaced,
        Acquire,
        // compute(GX3·GX4, Docs/Design/RenderBase 4.4절 "GX3·GX4 compute 연결 설계")다.
        // CreateComputePipeline의 value는 그리기별 상수 byte 수다.
        CreateComputePipeline,
        // value는 (ReadWrite면 1 << 32) | 종류(BufferViewKind)다.
        CreateBufferView,
        RetireBufferView,
        // value는 (slot << 1) | (묶은 view가 유효하면 1)이다.
        SetBufferView,
        SetWritableBufferView,
        // value는 DispatchValue(x, y, z)다.
        Dispatch,
        // value는 인자 offset이다.
        DispatchIndirect,
        // 상수 버퍼(Docs/Design/RenderBase 9.11절 GX6)다. Create의 value는 (수명 << 32) | byte 수,
        // Update의 value는 새 내용의 첫 32 bit, Set의 value는 ConstantValue(단계, slot, 묶은 내용의
        // 첫 32 bit — 빈 slot이면 UnboundConstantWord)다.
        CreateConstantBuffer,
        UpdateConstantBuffer,
        RetireConstantBuffer,
        SetConstantBuffer,
        SetConstantData,
        // 가속 구조 빌드다. value는 StructureBuilds의 순번이다(하위 빌드는 하나마다 넣는다).
        BuildAccelerationStructure,
        // 텍스처 일부 복사다. value는 TextureRegionCopies의 순번이다. 거부된 호출은 넣지 않는다.
        CopyTextureRegion,
        // present한 스왑체인 기록의 present다(EndFrame 바로 뒤). value는 스왑체인 slot 번호다.
        Present
    };

    // Op::BeginFrame의 value다: 아래 bit가 present, 그 위가 load 동작 번호(graphics::LoadAction),
    // bit 8이 Raw encoding이다.
    static constexpr uint64 SwapChainPassValue(
        graphics::LoadAction load, bool present,
        graphics::SwapChainEncoding encoding = graphics::SwapChainEncoding::Srgb) noexcept {
        return (static_cast<uint64>(encoding) << 8) | (static_cast<uint64>(load) << 1) |
               (present ? 1u : 0u);
    }

    // SwapChainPassValue로 적은 value의 load 동작과 encoding이다. 시험은 bit 자리를 직접 다루지
    // 않는다.
    static constexpr graphics::LoadAction SwapChainPassLoad(uint64 value) noexcept {
        return static_cast<graphics::LoadAction>((value & 0xFF) >> 1);
    }

    static constexpr graphics::SwapChainEncoding SwapChainPassEncoding(uint64 value) noexcept {
        return static_cast<graphics::SwapChainEncoding>(value >> 8);
    }

    // Op::SetConstantBuffer·SetConstantData의 value다.
    static constexpr uint64 ConstantValue(graphics::ShaderStage stage, uint32 slot,
                                          uint32 word) noexcept {
        return (static_cast<uint64>(stage) << 40) | (static_cast<uint64>(slot) << 32) | word;
    }

    // Op::SetTexture·SetSampler의 value다.
    static constexpr uint64 ResourceValue(graphics::ShaderStage stage, uint32 slot,
                                          uint32 word) noexcept {
        return (static_cast<uint64>(stage) << 40) | (static_cast<uint64>(slot) << 32) | word;
    }

    // 빈 slot을 묶은 SetConstantBuffer의 내용 칸이다.
    static constexpr uint32 UnboundConstantWord = 0xFFFF'FFFFu;

    // Op::Dispatch value다(축마다 21 bit).
    static constexpr uint64 DispatchValue(uint32 x, uint32 y, uint32 z) noexcept {
        return (static_cast<uint64>(x) << 42) | (static_cast<uint64>(y) << 21) | z;
    }

    // Op::Acquire value에서 버퍼 표시 bit다.
    static constexpr uint64 AcquireBufferBit = 1ull << 32;
    // 기록 장치 placed 자원의 정렬(byte)이다.
    static constexpr uint64 TransientAlignment = 256;

    // Op::QueueWait의 value다: 기다리는 queue가 AsyncCompute면 맨 위 bit, 아래는 기다릴 지점의
    // 값이다.
    static constexpr uint64 QueueWaitComputeBit = 1ull << 63;

    static constexpr uint64 QueueWaitValue(graphics::QueueKind queue, uint64 pointValue) noexcept {
        return pointValue | (queue == graphics::QueueKind::AsyncCompute ? QueueWaitComputeBit : 0);
    }

    // 기록한 전이의 단계다. Full은 Transition, Begin·End는 분리 전이의 두 끝이다.
    enum class TransitionPhase : uint8 {
        Full,
        Begin,
        End
    };

    // 기록한 가속 구조 빌드 하나다(Op::BuildAccelerationStructure). 규칙은 검사하지 않는다.
    struct StructureBuild {
        bool topLevel = false;
        bool update = false;
        graphics::BufferViewHandle destination;
        graphics::BufferHandle scratch;
        uint64 scratchOffset = 0;
        // 하위 빌드의 구획 수와 삼각형 합이다.
        uint32 geometryCount = 0;
        uint32 triangleCount = 0;
        // 상위 빌드의 인스턴스 수다.
        uint32 instanceCount = 0;

        bool operator==(const StructureBuild&) const noexcept = default;
    };

    // 기록한 명시 전이 하나다(Op::Transition). texture가 false면 버퍼다. index는 handle의 slot
    // 번호다.
    struct TransitionCall {
        bool texture = true;
        uint32 index = 0;
        graphics::SubresourceRange range;
        graphics::ResourceAccess before = graphics::ResourceAccess::Unknown;
        graphics::ResourceAccess after = graphics::ResourceAccess::Unknown;
        TransitionPhase phase = TransitionPhase::Full;
        // 분리 전이의 짝 번호다(Full은 0).
        uint32 split = 0;

        bool operator==(const TransitionCall&) const noexcept = default;
    };

    // Op::CreateTextureView 값에서 첫 mip의 bit 위치다.
    static constexpr uint32 ViewOpMipShift = 16;

    // 기록 장치가 추적하는 텍스처 mip 수 상한이다(Graphics 텍스처 mip 상한과 같다).
    static constexpr uint32 MaxTrackedMips = 16;

    struct Call {
        Op op = Op::WaitIdle;
        uint64 value = 0;

        bool operator==(const Call&) const noexcept = default;
    };

    static constexpr usize MaxCalls = 1024;
    // compute 그룹 수 기본 한도(축별, D3D12 D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION)다.
    static constexpr uint32 DefaultComputeGroupLimit = 65535;

    explicit RecordingDevice(Allocator& allocator) noexcept;
    ~RecordingDevice() override;

    // true면 EndFrame의 GPU 완료를 시험이 Complete로 게시할 때까지 미룬다. false면 제출 즉시
    // 완료다.
    void HoldCompletions(bool hold) noexcept;

    // value까지의 제출을 끝낸다(부른 스레드에서 fence 통지가 불린다). 어느 스레드에서나 부를 수
    // 있다. CompleteCompute는 compute queue의 제출이다.
    void Complete(uint64 value) noexcept;
    void CompleteCompute(uint64 value) noexcept;

    // compute queue(DeviceFeatures::asyncCompute·efficientAsyncCompute)를 공개한다(RenderBase 8절
    // RG4). 기본은 없음이다. 장치를 쓰기 전에 부른다.
    //
    // compute queue 검사(결정적 경쟁 검출): 텍스처·버퍼마다 마지막으로 접근한 (queue, 그 기록의
    // fence 값)을 기억하고, 다른 queue가 그 자원에 접근할 때 그 queue가 QueueWait로 앞 접근의
    // 제출을 기다리지 않았으면 검증 오류다. async compute 기록의 그리기와 compute 상태 밖 전이도
    // 검증 오류다(실제 장치는 무시한다).
    void SetAsyncCompute(bool available, bool efficient = true) noexcept;

    // transient heap(DeviceFeatures::transientHeaps)을 공개한다(RenderBase 8절 GX12). 기본은
    // 없음이다. 장치를 쓰기 전에 부른다.
    //
    // alias 겹침 검출: placed 자원마다 (heap, 구간, 활성)을 두고, 획득(ResourceTransition::acquire,
    // attachment acquire)이 그 자원을 활성으로, 같은 heap에서 구간이 겹치는 다른 자원을 비활성으로
    // 바꾼다. 비활성 placed 자원을 쓰면(전이·묶기·attachment·복사) 검증 오류다. 처음 만든 placed
    // 자원도 획득 전에는 비활성이다.
    void SetTransientHeaps(bool available) noexcept;

    // 장치 메모리(TextureStreaming 5.10.1절)다. unit이 0(기본)이면 할당 크기를 답하지 못하는
    // 장치이고(D3D11·OpenGL ES처럼), 아니면 텍스처를 unit의 배수로 올려 답한다. 쓰는 메모리는 늘
    // 센다. 장치를 쓰기 전에 부른다.
    void SetAllocationUnit(uint64 unit) noexcept {
        allocationUnit_ = unit;
    }
    // QueryMemoryBudget이 줄 값이다. 기본은 0(모름)이다. 게임 lane에서만 부른다.
    void SetMemoryBudget(uint64 bytes) noexcept {
        memoryBudget_ = bytes;
    }
    // TextureAllocationBytes와 QueryMemoryBudget을 부른 수다.
    uint64 AllocationQueries() const noexcept {
        return allocationQueries_;
    }
    uint64 BudgetQueries() const noexcept {
        return budgetQueries_;
    }
    Result<uint64>
    TextureAllocationBytes(const graphics::TextureDesc& desc) const noexcept override;
    graphics::DeviceMemoryUsage QueryMemoryUsage() const noexcept override;
    uint64 QueryMemoryBudget() const noexcept override;

    // compute queue에 제출한 마지막 값이다.
    uint64 SubmittedCompute() const noexcept;

    // 지금까지 제출한 모든 제출을 끝낸다.
    void CompleteAll() noexcept;

    // 장치 손실을 주입한다.
    void InjectLost() noexcept;

    // 다음 AcquireOwnership이 OpenAcquire까지 막히게 한다(소유권 이관 중 작업 시험).
    void GateAcquire() noexcept;
    void OpenAcquire() noexcept;

    uint64 Submitted() const noexcept;

    Span<const Call> Calls() const noexcept {
        return Span<const Call>(calls_, callCount_);
    }

    // UpdateBuffer 호출마다의 기록이다(Renderer 22.7절 개정 25 — 버퍼·offset·byte 수·내용 CRC32).
    // 호출 열의 Op::UpdateBuffer 값(끝 byte)은 그대로다.
    struct BufferUpdateCall {
        graphics::BufferHandle buffer;
        uint64 offset = 0;
        uint64 bytes = 0;
        uint32 crc = 0;
    };

    Span<const BufferUpdateCall> BufferUpdates() const noexcept {
        return bufferUpdates_.View();
    }

    // CopyTextureRegion 호출 하나다.
    struct TextureRegionCopy {
        graphics::TextureHandle destination;
        graphics::TextureHandle source;
        graphics::TextureCopyRegion region;
    };

    Span<const TextureRegionCopy> TextureRegionCopies() const noexcept {
        return textureRegionCopies_.View();
    }

    // 가속 구조 빌드 기록이다.
    Span<const StructureBuild> StructureBuilds() const noexcept {
        return structureBuilds_.View();
    }

    // CreateBufferView가 받은 desc다(성공한 것을 부른 순서로).
    Span<const graphics::BufferViewDesc> BufferViewLog() const noexcept {
        return bufferViewLog_.View();
    }

    // 명시 전이 기록이다(GX5). 전이마다 하나다.
    Span<const TransitionCall> TransitionLog() const noexcept {
        return transitions_.View();
    }

    // 장치가 추적한 텍스처 mip의 접근 상태다(시험이 최종 상태를 단언한다). 모르는 handle은
    // Unknown이다.
    //
    // 분리 전이(D3D12와 같은 규칙): begin은 짝만 열고, end가 before 대조와 상태 변경을 한다. 짝
    // 검사: 모르는·이미 끝난 짝의 end는 IgnoredDraws, begin과 다른 목록의 end·끝나지 않은
    // 짝(EndFrame)·열린 짝의 subresource를 건드리는 Transition·begin은 검증 오류다.
    //
    // 추적 규칙(D3D12 backend와 같다): 만든 텍스처는 SrvGraphics, 만든 버퍼는 VertexOrIndex에서
    // 시작한다. BeginPass(BeginOffscreen 포함)는 attachment subresource를 RenderTarget·깊이
    // DepthAttachmentState(DepthWrite·DepthRead·둘 다)로 바꾼다(attachment 전이, 기록은
    // Op::BeginOffscreen). EndFrame은
    // 상태를 바꾸지 않는다. Transition은 before가 Unknown이 아니면 추적 상태와 같은지
    // 검사하고(다르면 검증 오류) after로 바꾼다. SetTexture는 SrvGraphics가 아닌 텍스처를 묶으면
    // 검증 오류다(이 장치는 암묵 전이를 하지 않는다).
    graphics::ResourceAccess TextureAccess(graphics::TextureHandle texture, uint32 mip = 0,
                                           uint32 slice = 0) const noexcept;
    graphics::ResourceAccess BufferAccess(graphics::BufferHandle buffer) const noexcept;

    uint64 Reclaimed() const noexcept {
        return reclaimed_;
    }

    uint64 OwnershipTransfers() const noexcept {
        return ownershipTransfers_;
    }

    // ResizeSwapChain이 실패한 수다(소유권 이관 중 거부 0 확인).
    uint64 FailedResizes() const noexcept {
        return failedResizes_;
    }

    // 표시 queue를 따로 둘 수 있는 장치로 보이게 한다(DeviceFeatures::pacedPresent). 처음에는
    // 아니다.
    void SetPacedPresent(bool available) noexcept;

    // PresentPaced가 받은 요청이다(성공한 것만, 부른 차례). gate는 이미 돌려준 뒤다.
    Span<const graphics::PacedPresentDesc> PacedPresents() const noexcept {
        return pacedPresents_.View();
    }

    // None이 아니면 다음 PresentPaced 하나가 이 오류로 실패한다.
    void FailNextPacedPresent(ErrorCode error) noexcept {
        pacedPresentError_ = error;
    }

    // 표시 텍스처를 빌린 채인가다. stale handle은 거짓이다.
    bool IsPacedFrameAcquired(graphics::SwapChainHandle swapChain) const noexcept;

    // 마지막 SetPresentInputTime의 값이다.
    uint64 PresentInputTime() const noexcept {
        return presentInputTime_;
    }

    // QuerySwapChainDisplay가 돌려줄 화면과, 창이 HDR 색 공간을 받는지를 정한다. 처음에는 SDR
    // 화면이고 받지 않는다. display.hdr과 acceptsHdr이 다르면 화면은 HDR인데 스왑체인이 거절하는
    // 경우다.
    void SetDisplay(const graphics::SwapChainDisplay& display, bool acceptsHdr) noexcept {
        display_ = display;
        acceptsHdr_ = acceptsHdr;
    }

    // None이 아니면 QuerySwapChainDisplay가 이 오류로 실패한다(창이 화면 밖이면 NotFound).
    void SetDisplayQueryError(ErrorCode error) noexcept {
        displayQueryError_ = error;
    }

    // QuerySwapChainDisplay를 부른 횟수다(실패 포함).
    uint64 DisplayQueries() const noexcept {
        return displayQueries_;
    }

    // 스왑체인의 색 공간이다. stale handle은 Srgb다.
    graphics::SwapChainColorSpace
    SwapChainColorSpaceOf(graphics::SwapChainHandle swapChain) const noexcept;

    // false면 timestamp·clock calibration을 지원하지 않는 장치로 공개한다(GLES 확장 없음과 같은
    // "없음" 공개 시험). 기본은 true다. 장치를 쓰기 전에 부른다.
    void SetTimestampsSupported(bool supported) noexcept {
        timestampsSupported_ = supported;
    }

    // CalibrateClocks가 돌려줄 쌍을 고정한다(gpuFrequency 0이면 고정을 푼다). GPU 구간 변환을
    // 정확히 단언하는 시험이 쓴다.
    void SetCalibration(const graphics::ClockCalibration& calibration) noexcept {
        fixedCalibration_ = calibration;
    }

    // CalibrateClocks가 성공한 횟수다.
    uint64 Calibrations() const noexcept {
        return calibrations_;
    }

    // 기록 backend의 timestamp 주파수(초당 tick)다. WriteTimestamp마다 TimestampTickStep씩 증가한
    // tick을 낸다.
    static constexpr uint64 TimestampFrequency = 1000000000;
    static constexpr uint64 TimestampTickStep = 100;
    // 기본 calibration 쌍의 오차 반경(ns)이다(기록 장치는 쌍을 한 번에 읽는다고 가정한다).
    static constexpr uint64 CalibrationUncertaintyNanoseconds = 250;

    // --- Device ---
    graphics::DeviceInfo Info() const noexcept override;
    const graphics::DeviceCaps& Caps() const noexcept override;
    uint32 GetPixelFormatSampleCounts(graphics::PixelFormat format) const noexcept override;
    graphics::PixelFormatCaps
    GetPixelFormatCaps(graphics::PixelFormat format) const noexcept override;
    Result<graphics::PipelineHandle>
    CreateComputePipeline(const graphics::ComputePipelineDesc& desc) noexcept override;
    Result<graphics::BufferViewHandle>
    CreateBufferView(graphics::BufferHandle buffer,
                     const graphics::BufferViewDesc& desc) noexcept override;
    Result<void> ReadBuffer(graphics::BufferHandle buffer, uint64 offset,
                            Span<uint8> out) noexcept override;
    Result<graphics::SwapChainHandle>
    CreateSwapChain(const graphics::SwapChainDesc& desc) noexcept override;
    Result<void> ResizeSwapChain(graphics::SwapChainHandle swapChain, uint32 width,
                                 uint32 height) noexcept override;
    Result<void> SetSwapChainColorSpace(graphics::SwapChainHandle swapChain,
                                        graphics::SwapChainColorSpace colorSpace) noexcept override;
    Result<graphics::SwapChainDisplay>
    QuerySwapChainDisplay(graphics::SwapChainHandle swapChain) noexcept override;
    Result<void> SetSwapChainPresentMode(graphics::SwapChainHandle swapChain,
                                         graphics::SwapChainPresentMode mode) noexcept override;
    Result<graphics::PacedFrame>
    AcquirePacedFrame(graphics::SwapChainHandle swapChain) noexcept override;
    Result<void> PresentPaced(graphics::SwapChainHandle swapChain,
                              const graphics::PacedPresentDesc& desc) noexcept override;
    Result<void> ReleasePacedFrame(graphics::SwapChainHandle swapChain) noexcept override;
    Result<void> SetPresentInputTime(graphics::SwapChainHandle swapChain,
                                     uint64 inputTime) noexcept override;
    Result<graphics::BufferHandle> CreateBuffer(const graphics::BufferDesc& desc,
                                                Span<const uint8> initial) noexcept override;
    // CreateBuffer와 같이 기록하고 ZeroedBufferCount를 올린다.
    Result<graphics::BufferHandle>
    CreateZeroedBuffer(const graphics::BufferDesc& desc) noexcept override;
    Result<graphics::TextureSubresources>
    GetTextureSubresources(graphics::TextureHandle texture) const noexcept override;
    Result<graphics::TextureViewInfo>
    GetTextureViewInfo(graphics::TextureHandle texture) noexcept override;
    Result<graphics::BufferViewInfo>
    GetBufferViewInfo(graphics::BufferViewHandle view) noexcept override;
    Result<graphics::TextureHandle> CreateTexture(const graphics::TextureDesc& desc,
                                                  Span<const uint8> pixels) noexcept override;
    Result<graphics::TransientHeapHandle>
    CreateTransientHeap(const graphics::TransientHeapDesc& desc) noexcept override;
    void RetireTransientHeap(graphics::TransientHeapHandle heap) noexcept override;
    Result<graphics::TransientPlacement>
    GetTexturePlacement(const graphics::TextureDesc& desc) const noexcept override;
    Result<graphics::TransientPlacement>
    GetBufferPlacement(const graphics::BufferDesc& desc) const noexcept override;
    Result<graphics::TextureHandle>
    CreatePlacedTexture(graphics::TransientHeapHandle heap, uint64 offset,
                        const graphics::TextureDesc& desc) noexcept override;
    Result<graphics::BufferHandle>
    CreatePlacedBuffer(graphics::TransientHeapHandle heap, uint64 offset,
                       const graphics::BufferDesc& desc) noexcept override;
    // 범위·access 규칙만 본다(ResolveTextureViewRange, 차원은 2D·2D 배열로 본다). 형식은 보지
    // 않는다.
    Result<graphics::TextureHandle>
    CreateTextureView(graphics::TextureHandle texture,
                      const graphics::TextureViewDesc& desc) noexcept override;
    Result<graphics::PipelineHandle>
    CreatePipeline(const graphics::PipelineDesc& desc) noexcept override;
    // 어느 스레드에서나 부를 수 있다(셰이더 집합의 첫 사용 생성 경쟁 시험). 호출을 기록하지 않고
    // CreatedShaders·RetiredShaders로 센다.
    Result<graphics::ShaderHandle>
    CreateShader(const graphics::ShaderCodeDesc& desc) noexcept override;
    using graphics::Device::BeginFrame;
    // 스왑체인마다 그리는 중인 프레임(present하지 않은 기록)을 추적하고 load Load는 그때만 받는다
    // (실제 backend와 같은 규칙). SetBeginFrameFailure로 실패를 주입한다.
    Result<graphics::CommandContext*>
    BeginFrame(const graphics::SwapChainPassDesc& desc) noexcept override;
    Result<graphics::CommandContext*> BeginPass(const graphics::PassDesc& pass) noexcept override;
    Result<graphics::GpuFencePoint> EndFrame() noexcept override;
    Result<void> ReadPixels(graphics::TextureHandle target, Span<uint8> out) noexcept override;
    void Retire(graphics::BufferHandle buffer) noexcept override;
    void Retire(graphics::BufferViewHandle view) noexcept override;
    Result<graphics::ConstantBufferHandle>
    CreateConstantBuffer(graphics::ConstantBufferLifetime lifetime,
                         Span<const uint8> contents) noexcept override;
    Result<void> UpdateConstantBuffer(graphics::ConstantBufferHandle buffer,
                                      Span<const uint8> contents) noexcept override;
    void Retire(graphics::ConstantBufferHandle buffer) noexcept override;

    // 살아 있는 상수 버퍼 수다(시험).
    usize LiveConstantBuffers() const noexcept {
        return constantBuffers_.Size();
    }

    void Retire(graphics::TextureHandle texture) noexcept override;
    void Retire(graphics::PipelineHandle pipeline) noexcept override;
    void Retire(graphics::ShaderHandle shader) noexcept override;
    void Retire(graphics::SwapChainHandle swapChain) noexcept override;
    void ReclaimCompleted() noexcept override;
    // 다음 ReclaimCompleted가 거둔 직후 value까지의 제출을 끝낸다. 회수하는 도중에 끝난 fence를
    // 흉내 낸다. 장치 소유 스레드가 회수하지 않는 동안 부른다.
    void CompleteAfterNextReclaim(uint64 value) noexcept {
        completeAfterReclaim_ = value;
    }

    Result<void> WaitIdle() noexcept override;
    Result<void> UpdateBuffer(graphics::BufferHandle buffer, uint64 offset,
                              Span<const uint8> data) noexcept override;
    Result<void> UpdateTexture(graphics::TextureHandle texture, uint32 mipLevel,
                               Span<const uint8> pixels) noexcept override;
    Result<void> UpdateTextureRegion(graphics::TextureHandle texture, uint32 mipLevel,
                                     const graphics::TextureRegion2D& region, uint64 sourceRowPitch,
                                     Span<const uint8> pixels) noexcept override;
    Result<void> ClearRenderTexture(graphics::TextureHandle texture,
                                    const graphics::ClearColor& color) noexcept override;
    Result<void> SetTextureSampler(graphics::TextureHandle texture,
                                   const graphics::SamplerDesc& sampler) noexcept override;
    Result<graphics::GpuFencePoint> SubmitUploads() noexcept override;
    graphics::UploadStats UploadStatistics() const noexcept override;
    Result<graphics::StagingBuffer> AcquireStaging(uint64 bytes) noexcept override;
    Result<void> CopyTextureMips(graphics::TextureHandle destination, uint32 destinationMip,
                                 graphics::TextureHandle source, uint32 sourceMip,
                                 uint32 mipCount) noexcept override;
    Result<void> UploadTextureFromStaging(graphics::TextureHandle texture, uint32 mipLevel,
                                          graphics::StagingHandle staging,
                                          uint64 offset) noexcept override;
    Result<void> UploadBufferFromStaging(graphics::BufferHandle buffer, uint64 destinationOffset,
                                         graphics::StagingHandle staging, uint64 sourceOffset,
                                         uint64 size) noexcept override;
    Result<void> UploadBufferFromBuffer(graphics::BufferHandle destination,
                                        uint64 destinationOffset, graphics::BufferHandle source,
                                        uint64 sourceOffset, uint64 size) noexcept override;
    void ReleaseStaging(graphics::StagingHandle staging) noexcept override;
    graphics::StagingStats StagingStatistics() const noexcept override;
    Result<graphics::ReadbackRequest> RequestReadback(graphics::TextureHandle target,
                                                      uint32 mipLevel,
                                                      uint32 layer) noexcept override;
    Result<bool> TryReadback(graphics::ReadbackHandle readback, Span<uint8> out) noexcept override;
    void ReleaseReadback(graphics::ReadbackHandle readback) noexcept override;
    usize CollectTimestamps(Span<graphics::TimestampSample> out) noexcept override;
    Result<graphics::ClockCalibration>
    CalibrateClocks(graphics::QueueKind queue = graphics::QueueKind::Graphics) noexcept override;

    // 받아들인 UploadBufferFromBuffer 하나다(부른 순서). updatesBefore는 그 앞에 받은 UpdateBuffer
    // 수다(복사와 갱신의 순서를 본다).
    struct BufferUploadCopy {
        graphics::BufferHandle destination;
        uint64 destinationOffset = 0;
        graphics::BufferHandle source;
        uint64 sourceOffset = 0;
        uint64 size = 0;
        usize updatesBefore = 0;
    };

    Span<const BufferUploadCopy> BufferUploadCopies() const noexcept {
        return bufferUploadCopies_.View();
    }

    // CreateZeroedBuffer로 만든 버퍼 수다.
    uint32 ZeroedBufferCount() const noexcept {
        return zeroedBuffers_;
    }

    // None이 아니면 UploadBufferFromBuffer가 이 오류로 실패한다.
    void SetBufferUploadCopyError(ErrorCode error) noexcept {
        bufferCopyError_ = error;
    }

    // 받아들인 CopyTextureMips 하나다(부른 순서).
    struct MipCopy {
        graphics::TextureHandle destination;
        uint32 destinationMip = 0;
        graphics::TextureHandle source;
        uint32 sourceMip = 0;
        uint32 mipCount = 0;
    };

    Span<const MipCopy> MipCopies() const noexcept {
        return mipCopies_.View();
    }

    // 받아들인 UploadTextureFromStaging 하나다(부른 순서). 첫 byte와 마지막 byte로 무엇을 올렸는지
    // 확인한다.
    struct StagingUpload {
        graphics::TextureHandle texture;
        uint32 mipLevel = 0;
        uint64 offset = 0;
        uint64 size = 0;
        uint8 firstByte = 0;
        uint8 lastByte = 0;
        // 올린 byte의 CRC-32다. HashedUploadBytes보다 크면 0이다(큰 시험이 느려지지 않게).
        uint32 crc = 0;
    };

    static constexpr uint64 HashedUploadBytes = 65536;

    Span<const StagingUpload> StagingUploads() const noexcept {
        return stagingUploads_.View();
    }

    // 살아 있는(Retire하지 않은) 텍스처의 설정이다. 모르는 handle은 null이다.
    const graphics::TextureDesc* TextureDescOf(graphics::TextureHandle texture) const noexcept {
        const TextureState* state = textures_.Find(texture.slot);
        return state != nullptr ? &state->desc : nullptr;
    }

    // 살아 있는 텍스처와 view의 수다(누수 시험).
    usize LiveTextures() const noexcept {
        return textures_.Size();
    }

    // 마지막 RequestReadback의 mip과 layer다(시험이 lane 전달을 확인한다).
    uint32 LastReadbackMip() const noexcept {
        return lastReadbackMip_;
    }

    uint32 LastReadbackLayer() const noexcept {
        return lastReadbackLayer_;
    }

    // 살아 있는(놓지 않은) readback 수다.
    usize LiveReadbacks() const noexcept {
        return readbacks_.Size();
    }

    // 마지막 UpdateTextureRegion의 사각형과 원본 행 간격이다(시험이 lane 전달을 확인한다).
    graphics::TextureRegion2D LastTextureRegion() const noexcept {
        return lastRegion_;
    }

    uint64 LastTextureRegionPitch() const noexcept {
        return lastRegionPitch_;
    }

    // 그 호출이 받은 원본 byte다(보관하지 못했으면 빈 목록).
    Span<const uint8> LastTextureRegionPixels() const noexcept {
        return lastRegionPixels_.View();
    }

    // 마지막 ClearRenderTexture의 색이다.
    graphics::ClearColor LastRenderTextureClear() const noexcept {
        return lastClear_;
    }

    // 마지막 SetTextureSampler의 값이다.
    const graphics::SamplerDesc& LastTextureSampler() const noexcept {
        return lastSampler_;
    }

    // 마지막으로 성공한 CreateTexture의 설정이다.
    const graphics::TextureDesc& LastTextureDesc() const noexcept {
        return lastTextureDesc_;
    }

    // readback이 돌려줄 byte 값이다(시험이 결과를 알아본다).
    void SetReadbackFill(uint8 value) noexcept {
        readbackFill_ = value;
    }

    // None이 아니면 RequestReadback이 이 오류로 실패한다(장치 손실 경로 시험).
    void SetReadbackError(ErrorCode error) noexcept {
        readbackError_ = error;
    }

    // None이 아니면 TryReadback이 이 오류로 실패한다(GPU를 기다리는 동안의 장치 손실).
    void SetReadbackWaitError(ErrorCode error) noexcept {
        readbackWaitError_ = error;
    }

    graphics::GpuFencePoint LastSubmittedFence(
        graphics::QueueKind queue = graphics::QueueKind::Graphics) const noexcept override;
    Result<void> QueueWait(graphics::QueueKind queue,
                           graphics::GpuFencePoint point) noexcept override;
    Result<bool> IsFenceComplete(graphics::GpuFencePoint point) const noexcept override;
    Result<platform::WaitResult> WaitFence(graphics::GpuFencePoint point,
                                           uint32 timeoutMs) noexcept override;
    Result<void> NotifyFence(graphics::GpuFencePoint point, graphics::FenceCallback callback,
                             void* context) noexcept override;
    bool IsLost() const noexcept override;
    bool IsOwnerThread() const noexcept override;
    Result<void> ReleaseOwnership() noexcept override;
    Result<void> AcquireOwnership() noexcept override;
    uint64 RejectedCalls() const noexcept override;
    StringView LastError() const noexcept override;
    uint64 IgnoredDraws() const noexcept override;
    uint64 NullTextureBindings() const noexcept override;
    // 기록 중이면 Busy다(실제 장치와 같은 계약). 값은 한도 16으로 자른다.
    Result<void> SetDefaultMaxAnisotropy(uint32 maxAnisotropy) noexcept override;
    uint32 DefaultMaxAnisotropy() const noexcept override;

    // (stage, slot)에 마지막으로 성공한 SetSampler의 desc다(null로 지웠거나 준 적 없으면 기본
    // desc). 넘긴 값을 그대로 보관해 묶음이 desc를 바꾸지 않는지 본다. 범위 밖은 기본 desc다.
    graphics::SamplerDesc SamplerDescAt(graphics::ShaderStage stage, uint32 slot) const noexcept;
    uint64 ValidationErrorCount() const noexcept override;
    usize PendingRetireCount() const noexcept override;
    uint64 PresentCount() const noexcept override;

    // 성공한 BeginFrame이 succeeding번 나온 뒤의 BeginFrame이 error로 실패하게 한다(한 번, 스왑체인
    // acquire 실패 경로 시험). error가 None이면 끈다. 장치를 쓰기 전에 부른다.
    void SetBeginFrameFailure(uint32 succeeding, ErrorCode error) noexcept {
        beginFrameSuccesses_ = succeeding;
        beginFrameError_ = error;
    }

    // 성공한 SetDrawConstants가 succeeding번 나온 뒤의 하나가 OutOfMemory로 실패하게 한다(업로드
    // 공간이 모자란 장치).
    void SetDrawConstantFailure(uint32 succeeding) noexcept {
        drawConstantSuccesses_ = succeeding;
        failsDrawConstants_ = true;
    }

    // 파이프라인 만들기를 실패하게 한다. 기본 오류는 실제 backend가 셰이더를 거부할 때의
    // DependencyFailed다.
    void SetPipelineFailure(bool fails, ErrorCode error = ErrorCode::DependencyFailed) noexcept {
        platform::LockGuard lock(pipelineGate_);
        pipelineError_ = fails ? error : ErrorCode::None;
    }

    // 파이프라인 만들기의 능력이다(DeviceInfo::pipelineCompile, 기본 Concurrent). 장치를 쓰기 전에
    // 부른다.
    void SetPipelineCompileMode(graphics::PipelineCompileMode mode) noexcept {
        pipelineCompileMode_ = mode;
    }

    // 문맥을 걸고 만든 파이프라인이 SetPipelineFailure로 실패했을 때 문맥의 error에 적는 문구다.
    static constexpr StringView RefusedPipelineText = "the recording device refused the pipeline";

    // 다음 파이프라인 만들기 하나가 entered를 알린 뒤 open이 열릴 때까지 멈춘다. 드라이버가 만드는
    // 도중에 다른 스레드가 하는 일을 정해진 순서로 시험한다. 두 이벤트는 그 호출이 끝날 때까지
    // 산다.
    void HoldNextPipeline(platform::ManualResetEvent& entered,
                          platform::ManualResetEvent& open) noexcept {
        platform::LockGuard lock(pipelineGate_);
        pipelineEntered_ = &entered;
        pipelineOpen_ = &open;
    }

    // HoldNextPipeline으로 멈춘 호출의 스레드 우선순위다. 멈출 때, 다시 갈 때, 드라이버에서
    // 돌아온 뒤(end 다음)의 차례다. 그 호출이 끝난 뒤에 읽는다.
    struct HeldPriorities {
        platform::ThreadPriority entered = platform::ThreadPriority::Highest;
        platform::ThreadPriority released = platform::ThreadPriority::Highest;
        platform::ThreadPriority returned = platform::ThreadPriority::Highest;
    };

    HeldPriorities LastHeldPriorities() const noexcept {
        platform::LockGuard lock(pipelineGate_);
        return heldPriorities_;
    }

    // CreateShader가 실제 backend처럼 InvalidArgument로 거절하게 한다. 문맥이 걸려 있으면
    // RefusedShaderText를 적는다.
    void SetShaderFailure(bool fails) noexcept {
        platform::LockGuard lock(shaderGate_);
        failsShaders_ = fails;
    }

    static constexpr StringView RefusedShaderText = "the recording device refused the shader";

    // 장치 셰이더를 놓을 때마다 잠금 밖에서 부른다(null이면 끈다). 집합을 회수하는 도중을 본다.
    void SetShaderRetireHook(void (*hook)(void* context) noexcept, void* context) noexcept {
        shaderRetireHook_ = hook;
        shaderRetireContext_ = context;
    }

    // CreateShader를 arrivals번째 호출이 들어올 때까지 붙잡는다(명시 gate — 경쟁하는 생성이 모두
    // 장치 생성까지 간 뒤에 게시하게 한다). 0이면 끈다.
    void HoldShaderCreation(uint32 arrivals) noexcept;
    // 만든·Retire한 장치 셰이더 수와 지금 살아 있는 수다.
    uint64 CreatedShaders() const noexcept;
    uint64 RetiredShaders() const noexcept;
    usize LiveShaders() const noexcept;
    // 마지막으로 만든 파이프라인의 VS handle이다.
    graphics::ShaderHandle LastPipelineVertexShader() const noexcept {
        return lastVertexShader_;
    }

    // 마지막으로 만든 compute 파이프라인의 CS handle이다.
    graphics::ShaderHandle LastPipelineComputeShader() const noexcept {
        return lastComputeShader_;
    }

    // 장치 compute 한도(DeviceLimits::computeGroupCount)를 바꾼다(그룹 수 검사 시험). 장치를 쓰기
    // 전에 부른다.
    void SetComputeGroupLimit(uint32 x, uint32 y, uint32 z) noexcept {
        caps_.limits.computeGroupCount[0] = x;
        caps_.limits.computeGroupCount[1] = y;
        caps_.limits.computeGroupCount[2] = z;
    }

    // 장치 능력을 바꾼다(쿠킹 형식 선택의 한도·장치 요구 시험). 장치를 쓰기 전에 고친다.
    graphics::DeviceCaps& MutableCaps() noexcept {
        return caps_;
    }

    // 모든 형식의 능력(GetPixelFormatCaps)을 caps로 둔다(쿠킹 텍스처 업로드 시험 — 기본은 None).
    // 장치를 쓰기 전에 부른다.
    void SetPixelFormatCaps(graphics::PixelFormatCaps caps) noexcept {
        pixelFormatCaps_ = caps;
    }

    // format 하나의 능력만 caps로 덮는다(형식 대체 선택 시험 — 예: D24UnormS8Uint만 깊이 불가).
    // 덮는 형식은 하나이고 다시 부르면 바꾼다. 장치를 쓰기 전에 부른다.
    void OverridePixelFormatCaps(graphics::PixelFormat format,
                                 graphics::PixelFormatCaps caps) noexcept {
        overrideFormat_ = format;
        overrideCaps_ = caps;
    }

    // None이 아니면 CreateTexture가 이 오류로 실패한다(장치 생성 실패 경로 시험). 장치를 쓰기 전에
    // 부른다.
    void SetCreateTextureError(ErrorCode error) noexcept {
        createTextureError_ = error;
    }

    // 스트리밍 텍스처를 모두 합쳐 bytes까지만 만든다. 넘으면 OutOfMemory다. 놓았지만 아직 해제하지
    // 않은 것도 센다. 0이면 끝이 없다.
    void SetStreamedCapacity(uint64 bytes) noexcept {
        streamedCapacity_ = bytes;
    }

    // 호출을 Calls에 적을지다. 적을 수 있는 수(MaxCalls)보다 많이 도는 시험이 끈다.
    void SetRecordsCalls(bool records) noexcept {
        recordsCalls_ = records;
    }

    // 버퍼 복사와 지우기가 성공한 것으로 할지다. 내용은 바꾸지 않는다. 기본은 Unsupported라서 이
    // 명령을 부르는 줄 모르던 시험이 알아차린다. 그래프 전체를 도는 시험이 켠다.
    void SetAcceptsBufferCommands(bool accepts) noexcept {
        acceptsBufferCommands_ = accepts;
    }

    // 다음 CreateTexture 하나가 entered를 알린 뒤 open이 열릴 때까지 멈춘다. 렌더 lane의 작업이
    // 도는 도중에 다른 스레드가 하는 일을 정해진 순서로 시험한다. 장치를 쓰는 작업이 없을 때
    // 부른다. 두 이벤트는 그 호출이 끝날 때까지 산다.
    void HoldNextCreateTexture(platform::ManualResetEvent& entered,
                               platform::ManualResetEvent& open) noexcept {
        createTextureEntered_ = &entered;
        createTextureOpen_ = &open;
    }

    // None이 아니면 UploadTextureFromStaging·CopyTextureMips가 이 오류로 실패하고 아무것도 쌓지
    // 않는다(텍스처를 채우다 실패하는 경로 시험). 장치를 쓰기 전에 부른다.
    void SetStagingUploadError(ErrorCode error) noexcept {
        stagingUploadError_ = error;
    }

    // None이 아니면 AcquireStaging이 새 staging을 만들 때 이 오류로 실패한다(메모리 부족 시험).
    void SetCreateStagingError(ErrorCode error) noexcept {
        stagingSource_.createError = error;
    }

    void SetCopyTextureMipsError(ErrorCode error) noexcept {
        copyTextureMipsError_ = error;
    }

    // None이 아니면 ClearRenderTexture가 이 오류로 실패한다(처음 내용을 지우지 못하는 경로 시험).
    void SetClearRenderTextureError(ErrorCode error) noexcept {
        clearRenderTextureError_ = error;
    }

    // None이 아니면 CreateBuffer가 이 오류로 실패한다(버퍼 생성 실패 경로 시험).
    void SetCreateBufferError(ErrorCode error) noexcept {
        createBufferError_ = error;
    }

    // 살아 있는 버퍼 view 수다(그래프가 view를 모두 Retire했는지).
    usize LiveBufferViews() const noexcept {
        return bufferViews_.Size();
    }

    // CreatePipeline 호출 수(실패 포함)다.
    uint64 PipelineCreateCalls() const noexcept {
        platform::LockGuard lock(pipelineGate_);
        return pipelineCreateCalls_;
    }

    // 살아 있는(Retire되지 않은) 파이프라인 수다(교체·닫기가 옛 파이프라인을 모두 Retire했는지).
    usize LivePipelines() const noexcept {
        platform::LockGuard lock(pipelineGate_);
        return pipelines_.Size();
    }

    // 그래픽 파이프라인의 첫 색 대상 형식(desc.colorFormats[0])이다. 모르는 handle(Retire된 것,
    // compute 포함)은 Unknown이다.
    graphics::PixelFormat PipelineColorFormat(graphics::PipelineHandle pipeline) const noexcept {
        platform::LockGuard lock(pipelineGate_);
        for (const PipelineFormat& entry : pipelineFormats_) {
            if (entry.pipeline == pipeline) {
                return entry.format;
            }
        }

        return graphics::PixelFormat::Unknown;
    }

    // SetPipeline으로 묶은 그래픽 파이프라인의 색 대상 형식을 묶은 순서대로 준다(어느 pass가 어느
    // 형식 파이프라인으로 그렸는지 보는 시험).
    Span<const graphics::PixelFormat> BoundPipelineFormats() const noexcept {
        return boundPipelineFormats_.View();
    }

    // CopyPassTarget 대상 텍스처의 형식을 복사한 순서대로 준다(pass 대상과 같은 형식으로 복사하는지
    // 보는 시험).
    Span<const graphics::PixelFormat> CopyPassTargetFormats() const noexcept {
        return copyTargetFormats_.View();
    }

    // 그리기(Draw) 하나가 받은 것이다. 첫 색 대상만 적는다.
    struct DrawInput {
        static constexpr usize MaxConstantBytes = 256;

        graphics::TextureHandle target;
        uint32 slice = 0;
        // 그 pass를 시작할 때 지운 색이다. 지우지 않는 pass면 cleared가 false다.
        bool cleared = false;
        graphics::ClearColor clear{};
        // 그 pass에서 정한 적이 없으면 크기가 0이다.
        graphics::ScissorRect scissor{};
        // 묶인 파이프라인에 마지막으로 준 그리기별 상수의 앞부분이다.
        uint32 constantBytes = 0;
        alignas(16) uint8 constants[MaxConstantBytes] = {};
        // 그 pass에서 픽셀 단계의 앞 칸들에 마지막으로 묶은 텍스처다.
        static constexpr uint32 MaxTextures = 4;
        graphics::TextureHandle textures[MaxTextures] = {};
        // dispatch의 group 수다. 그리기와 간접 dispatch에서는 0이다.
        uint32 groups[3] = {};
    };

    // KeepDrawInputs(true)를 부른 뒤의 그리기들이다(순서대로).
    Span<const DrawInput> DrawInputs() const noexcept {
        return drawInputs_.View();
    }

    // KeepDrawInputs(true)를 부른 뒤의 dispatch(간접이 아닌 것)들이다(순서대로). 상수와 group 수의
    // 칸만 뜻이 있다.
    Span<const DrawInput> DispatchInputs() const noexcept {
        return dispatchInputs_.View();
    }

    // 간접 dispatch 하나다. 인자 버퍼에서 읽는 자리(byte)와, DispatchInputs처럼 상수 칸이 있다.
    struct IndirectDispatchInput {
        DrawInput input;
        uint64 offset = 0;
    };

    // KeepDrawInputs(true)를 부른 뒤의 간접 dispatch들이다(순서대로).
    Span<const IndirectDispatchInput> IndirectDispatchInputs() const noexcept {
        return indirectDispatchInputs_.View();
    }

    void KeepDrawInputs(bool keep) noexcept {
        keepsDrawInputs_ = keep;
    }

    // 그리기(Draw·DrawIndexed) 하나의 깊이·stencil 상태다(Docs/Design/UiToolkit 45.7절 SH-F4 —
    // UI stencil clipping zone 시험). passDepthFormat은 그 pass 깊이 attachment 형식(없거나
    // 스왑체인이면 Unknown), pipelineDepthFormat은 묶인 파이프라인의 desc.depthFormat이다. 둘이
    // 다르면 Vulkan·Metal에서 그 그리기는 잘못이다. stencilReference는 그 pass에서 마지막으로 준
    // SetStencilReference 값이다(pass 시작 때 0 — Vulkan 동적 상태처럼 pass마다 다시 준다).
    struct DrawDepthState {
        graphics::PixelFormat passDepthFormat = graphics::PixelFormat::Unknown;
        graphics::PixelFormat pipelineDepthFormat = graphics::PixelFormat::Unknown;
        bool stencilTest = false;
        graphics::CompareFunction compare = graphics::CompareFunction::Always;
        graphics::StencilOperation passOperation = graphics::StencilOperation::Keep;
        // 첫 색 대상 쓰기 mask가 None이 아니다.
        bool colorWrite = true;
        uint32 stencilReference = 0;
        // 첫 색 대상의 블렌드다.
        graphics::ColorTargetBlend blend;
    };

    // 그리기마다의 깊이·stencil 상태를 그린 순서대로 준다.
    Span<const DrawDepthState> DrawDepthStates() const noexcept {
        return drawDepthStates_.View();
    }

    // pass 시작(BeginPass·BeginFrame) 하나의 깊이·stencil attachment다. 깊이 attachment가 없으면
    // format이 Unknown이다(스왑체인 pass는 언제나 없다).
    struct PassDepthTarget {
        bool swapChain = false;
        graphics::PixelFormat format = graphics::PixelFormat::Unknown;
        graphics::LoadAction stencilLoad = graphics::LoadAction::Clear;
        uint8 clearStencil = 0;
    };

    // 마지막으로 시작한 pass(BeginPass)의 PassDesc::emptyExtent다(렌더 타깃이 있는 pass와 compute·
    // 복사 기록은 0).
    const graphics::PassExtent& LastEmptyExtent() const noexcept {
        return emptyExtent_;
    }

    // pass 시작마다의 깊이 attachment를 시작한 순서대로 준다(compute 기록은 넣지 않는다).
    Span<const PassDepthTarget> PassDepthTargets() const noexcept {
        return passDepthTargets_.View();
    }

private:
    // 회수 대기 하나다: queue마다 마지막 사용 값과, 열린 기록이 그 queue였는지다.
    struct Retired {
        uint64 fenceValue = 0;
        bool pending = false;
        uint64 computeFenceValue = 0;
        bool computePending = false;
        graphics::CountedDeviceMemory counted;
    };

    // placed 자원 하나의 heap 구간과 활성 여부다(slot 번호로 찾는다, heap이 null이면 placed 아님).
    struct PlacedState {
        SlotHandle heap;
        uint64 offset = 0;
        uint64 bytes = 0;
        bool active = false;
    };

    struct HeapState {
        graphics::TransientHeapKind kind = graphics::TransientHeapKind::Buffers;
        uint64 bytes = 0;
        graphics::CountedDeviceMemory counted;
    };

    // 자원 하나를 마지막으로 접근한 기록의 queue와 fence 값이다(0이면 아직 없음).
    struct QueueUse {
        graphics::QueueKind queue = graphics::QueueKind::Graphics;
        uint64 value = 0;
    };

    // 텍스처의 mip 이미지 한 장의 byte다(실제 장치의 readback 크기).
    uint64 ReadbackBytes(graphics::TextureHandle target, uint32 mipLevel) const noexcept;

    struct Readback {
        uint64 fenceValue = 0;
        uint64 bytes = 0;
    };

    // 버퍼 view 하나다(원 버퍼와 접근).
    struct BufferViewState {
        SlotHandle buffer;
        graphics::ViewAccess access = graphics::ViewAccess::Read;
        // GetBufferViewInfo 값이다(종류·typed 값 계열·구조화 원소 byte).
        graphics::BufferViewKind kind = graphics::BufferViewKind::Typed;
        graphics::PixelShaderType shaderType = graphics::PixelShaderType::None;
        uint32 stride = 0;
    };

    // 상수 버퍼 하나다(내용은 첫 32 bit만 기억한다).
    struct ConstantState {
        graphics::ConstantBufferLifetime lifetime = graphics::ConstantBufferLifetime::SingleFrame;
        uint32 bytes = 0;
        uint32 word = 0;
    };

    // view를 묶을 때 원 버퍼 상태가 allowed 가운데 하나인지 본다(아니면 검증 오류). 묶은 view가
    // 유효하면 true다.
    bool CheckBufferView(graphics::BufferViewHandle view, graphics::ViewAccess access,
                         graphics::ResourceAccess allowed) noexcept;

    // subresource(mip × slice)마다 추적한 상태다. view(CreateTextureView)면 상태 표는 비고 원
    // 텍스처와 범위를 가진다.
    struct TextureState {
        graphics::SubresourceStates<graphics::ResourceAccess> states;
        // attachment subresource 계산용 차원이다(3D는 mip 하나가 subresource 하나).
        graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
        // 원 텍스처의 mip 0 크기다.
        uint32 width = 0;
        uint32 height = 0;
        bool view = false;
        SlotHandle source;
        graphics::ResolvedSubresourceRange range;
        graphics::ViewAccess access = graphics::ViewAccess::Read;
        // GetTextureViewInfo 값이다(view는 view 차원·형식, 표본 수·비교 여부는 원 텍스처).
        graphics::PixelFormat format = graphics::PixelFormat::Unknown;
        uint32 sampleCount = 1;
        bool comparison = false;
        // 만든 설정이다(view는 원 텍스처의 것 — CopyTextureMips 규칙 검사).
        graphics::TextureDesc desc;
        // 만든 용도다(view는 None).
        graphics::TextureUsage usage = graphics::TextureUsage::None;
        graphics::CountedDeviceMemory counted;
    };

    // view가 묶이는 원 텍스처 범위의 상태가 모두 allowed 가운데 하나인지 본다(아니면 검증 오류).
    void CheckViewStates(const TextureState& view, graphics::ResourceAccess allowed) noexcept;

    // CPU 메모리 staging이다.
    class CpuStaging final : public graphics::StagingSource {
    public:
        Result<graphics::StagingMemory> CreateStaging(uint64 bytes) noexcept override;
        void DestroyStaging(const graphics::StagingMemory& memory) noexcept override;

        Allocator* allocator = nullptr;
        ErrorCode createError = ErrorCode::None;
    };

    // 기록한 tick을 pool 칸에서 읽는다(GPU 완료 뒤에만 Harvest가 부른다).
    class TickSource final : public graphics::TimestampSource {
    public:
        graphics::TimestampReadState ReadTimestamps(graphics::TimestampRange range,
                                                    uint64* ticks) noexcept override;

        Array<uint64>* pool = nullptr;
    };

    uint64 SubmitInternal() noexcept;

    // 지점 point의 queue 타임라인이다(compute queue가 없으면 compute 지점은 null).
    const graphics::FenceTimeline* TimelineOf(graphics::GpuFencePoint point) const noexcept;

    // 열린 기록이 slot index의 자원에 접근한다(compute queue 경쟁 검사, 위 SetAsyncCompute).
    void TouchResource(Array<QueueUse>& uses, uint32 index) noexcept;
    void TouchTexture(SlotHandle texture) noexcept;
    void TouchBuffer(SlotHandle buffer) noexcept;

    // async compute 기록에서 그리기 계열 호출이 오면 검증 오류를 센다. 그 기록이면 true다.
    bool RejectOnComputeQueue() noexcept;

    // placed 자원 표(textures·buffers의 slot 번호)다. 없는 칸은 placed 아님이다.
    PlacedState* PlacedOf(Array<PlacedState>& table, uint32 index) noexcept;
    // placed 자원을 만들 때 그 칸을 채운다(heap 검사 뒤).
    Result<void> MarkPlaced(Array<PlacedState>& table, uint32 index, SlotHandle heap, uint64 offset,
                            uint64 bytes) noexcept;
    // 획득: 그 자원을 활성으로, 같은 heap의 겹치는 다른 자원을 비활성으로 바꾼다.
    void AcquirePlaced(bool buffer, uint32 index) noexcept;
    // 비활성 placed 자원을 쓰면 검증 오류를 센다.
    void CheckPlacedActive(Array<PlacedState>& table, uint32 index) noexcept;
    // placement 검사(heap·종류·정렬·범위)다.
    Result<void> CheckPlacement(graphics::TransientHeapHandle heap, uint64 offset,
                                const graphics::TransientPlacement& placement) const noexcept;

    // --- CommandContext ---
    void SetPipeline(graphics::PipelineHandle pipeline) noexcept override;
    void SetVertexBuffers(uint32 firstStream,
                          Span<const graphics::VertexBufferBinding> buffers) noexcept override;
    void SetIndexBuffer(graphics::BufferHandle buffer, graphics::IndexFormat format,
                        uint64 offset) noexcept override;
    void SetTexture(graphics::ShaderStage stage, uint32 slot,
                    graphics::TextureHandle texture) noexcept override;
    void ClearTexture(graphics::ShaderStage stage, uint32 slot) noexcept override;
    Result<void> SetSampler(graphics::ShaderStage stage, uint32 slot,
                            const graphics::SamplerDesc* sampler) noexcept override;
    void SetBufferView(uint32 slot, graphics::BufferViewHandle view) noexcept override;
    void SetConstantBuffer(graphics::ShaderStage stage, uint32 slot,
                           graphics::ConstantBufferHandle buffer) noexcept override;
    Result<void> SetConstantData(graphics::ShaderStage stage, uint32 slot,
                                 Span<const uint8> bytes) noexcept override;
    void SetWritableBufferView(uint32 slot, graphics::BufferViewHandle view) noexcept override;
    void SetWritableTexture(uint32 slot, graphics::TextureHandle view) noexcept override;
    void DrawIndirect(graphics::BufferHandle arguments, uint64 offset) noexcept override;
    void DrawIndexedIndirect(graphics::BufferHandle arguments, uint64 offset) noexcept override;
    void Dispatch(uint32 groupCountX, uint32 groupCountY, uint32 groupCountZ) noexcept override;
    void DispatchIndirect(graphics::BufferHandle arguments, uint64 offset) noexcept override;
    void SetViewport(const graphics::Viewport& viewport) noexcept override;
    void SetScissor(const graphics::ScissorRect& scissor) noexcept override;
    void SetStencilReference(uint32 reference) noexcept override;
    Result<void> CopyBuffer(graphics::BufferHandle destination, uint64 destinationOffset,
                            graphics::BufferHandle source, uint64 sourceOffset,
                            uint64 size) noexcept override;
    Result<void> BuildBottomLevels(Span<const graphics::BottomLevelBuild> builds) noexcept override;
    Result<void> BuildTopLevel(const graphics::TopLevelBuild& build) noexcept override;
    Result<void> CopyTexture(graphics::TextureHandle destination,
                             graphics::TextureHandle source) noexcept override;
    Result<void> CopyTextureRegion(graphics::TextureHandle destination,
                                   graphics::TextureHandle source,
                                   const graphics::TextureCopyRegion& region) noexcept override;
    Result<void> ClearWritableBufferView(graphics::BufferViewHandle view,
                                         uint32 value) noexcept override;
    Result<void> SetDrawConstants(Span<const uint8> bytes) noexcept override;
    void Draw(uint32 vertexCount, uint32 instanceCount, uint32 firstVertex) noexcept override;
    void DrawIndexed(uint32 indexCount, uint32 instanceCount, uint32 firstIndex) noexcept override;
    Result<void> CopyPassTarget(graphics::TextureHandle destination) noexcept override;
    // 그리기 하나의 깊이·stencil 상태를 넣는다(DrawDepthStates).
    void NoteDrawDepthState() noexcept;
    bool HasPipeline(graphics::PipelineHandle pipeline) const noexcept;
    // 호출을 세고, 걸어 둔 멈춤과 실패를 따른다.
    Result<void> EnterPipelineCreation(graphics::PipelineCompileContext* compile) noexcept;
    // pass 시작 하나의 깊이 attachment를 넣고 지금 pass 상태를 바꾼다(PassDepthTargets).
    void NotePassDepthTarget(const PassDepthTarget& target) noexcept;
    Result<uint64> WriteTimestamp() noexcept override;
    void PushMarker(StringView name) noexcept override;
    void PopMarker() noexcept override;
    void Transition(Span<const graphics::ResourceTransition> transitions) noexcept override;
    graphics::SplitTransition
    BeginTransitions(Span<const graphics::ResourceTransition> transitions) noexcept override;
    void EndTransitions(graphics::SplitTransition split,
                        Span<const graphics::ResourceTransition> transitions) noexcept override;
    // 전이를 추적 상태에 적용하고 기록한다(Transition·EndTransitions 공용).
    void ApplyTransitions(Span<const graphics::ResourceTransition> transitions,
                          TransitionPhase phase, uint32 split) noexcept;
    // 열린 분리 전이의 subresource와 겹치면 검증 오류를 센다.
    void CheckPendingOverlap(Span<const graphics::ResourceTransition> transitions) noexcept;

    void Record(Op op, uint64 value = 0) noexcept;
    // 검사를 마친 버퍼를 표에 넣고 생성을 기록한다.
    Result<graphics::BufferHandle> AddBuffer(const graphics::BufferDesc& desc) noexcept;
    void CheckDeclared(graphics::ResourceAccess tracked,
                       graphics::ResourceAccess declared) noexcept;
    void Defer(graphics::CountedDeviceMemory counted = {}) noexcept;

    // 자원 기록들이 가리키므로 표보다 먼저 선언한다.
    graphics::DeviceMemoryCounter memoryCounter_;
    uint64 allocationUnit_ = 0;
    uint64 memoryBudget_ = 0;
    // 묻는 함수가 const라 mutable이다. 게임 lane에서만 묻는다.
    mutable uint64 allocationQueries_ = 0;
    mutable uint64 budgetQueries_ = 0;
    graphics::FenceTimeline timeline_;
    graphics::FenceTimeline computeTimeline_;
    // CompleteAfterNextReclaim의 값이다. 0이면 없다.
    uint64 completeAfterReclaim_ = 0;
    graphics::DeviceCaps caps_;
    graphics::PixelFormatCaps pixelFormatCaps_ = graphics::PixelFormatCaps::None;
    graphics::PixelFormat overrideFormat_ = graphics::PixelFormat::Unknown;
    graphics::PixelFormatCaps overrideCaps_ = graphics::PixelFormatCaps::None;
    ErrorCode createTextureError_ = ErrorCode::None;
    uint64 streamedCapacity_ = 0;
    platform::ManualResetEvent* createTextureEntered_ = nullptr;
    platform::ManualResetEvent* createTextureOpen_ = nullptr;
    ErrorCode createBufferError_ = ErrorCode::None;
    ErrorCode bufferCopyError_ = ErrorCode::None;
    uint32 zeroedBuffers_ = 0;
    ErrorCode stagingUploadError_ = ErrorCode::None;
    ErrorCode copyTextureMipsError_ = ErrorCode::None;
    // SetDrawConstants 실패 주입이다(SetDrawConstantFailure).
    uint32 drawConstantSuccesses_ = 0;
    bool failsDrawConstants_ = false;
    // 파이프라인 만들기는 실제 장치처럼 어느 스레드에서나 부를 수 있다. 아래 셋과 pipelines_,
    // pipelineFormats_, pipelineCreateCalls_를 이 잠금이 지킨다.
    mutable platform::Mutex pipelineGate_;
    ErrorCode pipelineError_ = ErrorCode::None;
    graphics::PipelineCompileMode pipelineCompileMode_ = graphics::PipelineCompileMode::Concurrent;
    platform::ManualResetEvent* pipelineEntered_ = nullptr;
    platform::ManualResetEvent* pipelineOpen_ = nullptr;
    HeldPriorities heldPriorities_;
    // BeginFrame 실패 주입이다(SetBeginFrameFailure).
    uint32 beginFrameSuccesses_ = 0;
    ErrorCode beginFrameError_ = ErrorCode::None;
    // 지금 기록의 스왑체인과 EndFrame이 present할지, 낸 present 수다.
    graphics::SwapChainHandle frameSwapChain_;
    bool presentOnEnd_ = false;
    uint64 presents_ = 0;
    uint64 computeFenceValue_ = 0;
    // 지금 기록의 queue다.
    graphics::QueueKind recordingQueue_ = graphics::QueueKind::Graphics;
    // 지금 pass의 색·깊이 attachment다(영역 복사의 규칙).
    graphics::TextureHandle passAttachments_[graphics::MaxColorTargets + 1];
    uint32 passAttachmentCount_ = 0;
    graphics::PassExtent emptyExtent_;
    // queue마다 QueueWait로 기다린 상대 queue 값의 최댓값이다(QueueKind 순번).
    uint64 waited_[2] = {};
    Array<QueueUse> textureUses_;
    Array<QueueUse> bufferUses_;
    SlotArray<HeapState> heaps_;
    Array<PlacedState> placedTextures_;
    Array<PlacedState> placedBuffers_;
    graphics::DeviceOwnership ownership_;
    SlotArray<graphics::ResourceAccess> buffers_;
    // 버퍼 slot 번호마다의 설정이다(구조화 view의 GetBufferViewInfo, 복사 규칙 검사).
    Array<graphics::BufferDesc> bufferDescs_;
    // 버퍼 slot 번호마다 센 메모리다.
    Array<graphics::CountedDeviceMemory> bufferMemory_;
    Allocator& allocator_;
    SlotArray<TextureState> textures_;
    Array<TransitionCall> transitions_;
    Array<StructureBuild> structureBuilds_;
    Array<TextureRegionCopy> textureRegionCopies_;
    Array<BufferUpdateCall> bufferUpdates_;
    Array<BufferUploadCopy> bufferUploadCopies_;
    // 열린 분리 전이 짝과 그 전이다.
    graphics::SplitTransitionTracker splits_;
    struct PendingTransition {
        uint32 split = 0;
        graphics::ResourceTransition transition;
    };
    Array<PendingTransition> pendingSplits_;
    uint64 validationErrors_ = 0;
    uint64 ignoredDraws_ = 0;
    // SetTexture가 묶지 못한 수다(NullTextureBindings).
    uint64 nullTextureBindings_ = 0;
    // 장치 기본 이방성이다(SetDefaultMaxAnisotropy — 한도 16).
    uint32 defaultMaxAnisotropy_ = graphics::DefaultDeviceMaxAnisotropy;
    // SetSampler로 준 값이다(SamplerDescAt).
    graphics::SamplerDesc samplers_[graphics::ConstantBufferStageCount]
                                   [graphics::MaxResourceSlots] = {};
    // 파이프라인마다 선언한 그리기별 상수 byte 수다(SetDrawConstants 크기 검사).
    SlotArray<uint32> pipelines_;
    // 그래픽 파이프라인마다 첫 색 대상 형식이다(PipelineColorFormat).
    struct PipelineFormat {
        graphics::PipelineHandle pipeline;
        graphics::PixelFormat format = graphics::PixelFormat::Unknown;
        // 깊이 형식·깊이 stencil 상태·첫 색 쓰기 여부다(DrawDepthStates).
        graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
        graphics::DepthStencilState depthStencil;
        bool colorWrite = true;
        graphics::ColorTargetBlend blend;
    };

    Array<PipelineFormat> pipelineFormats_;
    // SetPipeline으로 묶은 그래픽 파이프라인의 색 대상 형식 순서다(BoundPipelineFormats).
    Array<graphics::PixelFormat> boundPipelineFormats_;
    // CopyPassTarget 대상 텍스처의 형식 순서다(CopyPassTargetFormats).
    Array<graphics::PixelFormat> copyTargetFormats_;
    // 그리기마다의 깊이·stencil 상태와 pass 시작마다의 깊이 attachment다.
    Array<DrawDepthState> drawDepthStates_;
    Array<DrawInput> drawInputs_;
    Array<DrawInput> dispatchInputs_;
    Array<IndirectDispatchInput> indirectDispatchInputs_;
    // 다음 그리기가 받을 것이다.
    DrawInput drawInput_;
    bool keepsDrawInputs_ = false;
    Array<PassDepthTarget> passDepthTargets_;
    // 지금 pass의 깊이 attachment 형식과 stencil 기준 값이다.
    graphics::PixelFormat passDepthFormat_ = graphics::PixelFormat::Unknown;
    uint32 stencilReference_ = 0;
    // 묶인 파이프라인이다(stale·null이면 SetDrawConstants가 거부한다).
    graphics::PipelineHandle boundPipeline_;
    struct SwapChainState {
        // 그리는 중인 프레임이 있다(SwapChainPassDesc 규칙).
        bool frameOpen = false;
        graphics::SwapChainColorSpace colorSpace = graphics::SwapChainColorSpace::Srgb;
        uint32 width = 0;
        uint32 height = 0;
        graphics::SwapChainPresentMode mode = graphics::SwapChainPresentMode::Direct;
        // Paced일 때의 표시 텍스처다. 실제 장치와 달리 한 쌍뿐이고 표시는 바로 끝난다.
        graphics::PacedFrame pair;
        bool pairAcquired = false;
    };

    // Paced면 표시 텍스처를 지금 크기와 색 공간으로 다시 만든다.
    Result<void> RebuildPacedPair(SwapChainState& state) noexcept;

    SlotArray<SwapChainState> swapChains_;
    Array<graphics::PacedPresentDesc> pacedPresents_;
    ErrorCode pacedPresentError_ = ErrorCode::None;
    uint64 presentInputTime_ = 0;
    graphics::SwapChainDisplay display_;
    bool acceptsHdr_ = false;
    ErrorCode displayQueryError_ = ErrorCode::None;
    uint64 displayQueries_ = 0;
    // 장치 셰이더(단계)다. shaderGate_가 지킨다.
    platform::Mutex shaderGate_;
    SlotArray<uint8> shaders_;
    platform::ManualResetEvent shaderRelease_{true};
    uint32 shaderHold_ = 0;
    bool failsShaders_ = false;
    void (*shaderRetireHook_)(void* context) noexcept = nullptr;
    void* shaderRetireContext_ = nullptr;
    uint32 shaderArrivals_ = 0;
    uint64 createdShaders_ = 0;
    uint64 retiredShaders_ = 0;
    graphics::ShaderHandle lastVertexShader_;
    graphics::ShaderHandle lastComputeShader_;
    SlotArray<BufferViewState> bufferViews_;
    Array<graphics::BufferViewDesc> bufferViewLog_;
    SlotArray<ConstantState> constantBuffers_;
    uint64 pipelineCreateCalls_ = 0;
    Array<Retired> retired_;
    SlotArray<Readback> readbacks_;
    CpuStaging stagingSource_;
    graphics::StagingPool staging_;
    uint8 readbackFill_ = 0;
    ErrorCode readbackError_ = ErrorCode::None;
    ErrorCode readbackWaitError_ = ErrorCode::None;
    graphics::ClearColor lastClear_{};
    ErrorCode clearRenderTextureError_ = ErrorCode::None;
    graphics::SamplerDesc lastSampler_{};
    graphics::TextureDesc lastTextureDesc_{};
    graphics::TextureRegion2D lastRegion_{};
    Array<MipCopy> mipCopies_;
    Array<StagingUpload> stagingUploads_;
    uint32 lastReadbackMip_ = 0;
    uint32 lastReadbackLayer_ = 0;
    uint64 lastRegionPitch_ = 0;
    Array<uint8> lastRegionPixels_;
    graphics::TimestampRing timestamps_;
    Array<uint64> timestampPool_;
    TickSource tickSource_;
    uint64 tickClock_ = 0;
    uint32 markerDepth_ = 0;
    bool timestampsSupported_ = true;
    Call calls_[MaxCalls];
    usize callCount_ = 0;
    // 다른 스레드의 파이프라인 만들기도 calls_에 적는다.
    platform::Mutex callGate_;
    bool recordsCalls_ = true;
    bool acceptsBufferCommands_ = false;
    graphics::ClockCalibration fixedCalibration_;
    uint64 calibrations_ = 0;
    platform::Mutex gate_;
    platform::ManualResetEvent acquireOpen_{true};
    uint64 fenceValue_ = 0;
    // 쌓인 업로드 기록이 있는가다(초기 픽셀 CreateTexture·UpdateTexture·UpdateBuffer·staging 업로드
    // — SubmitUploads가 제출하고 fence를 올린다, Device 계약 "쌓인 업로드 기록 제출").
    bool pendingUpload_ = false;
    uint64 reclaimed_ = 0;
    uint64 ownershipTransfers_ = 0;
    uint64 failedResizes_ = 0;
    bool hold_ = false;
    bool recording_ = false;
    // 지금 패스의 resolve 대상이다(EndFrame이 그 subresource를 ResolveDestination으로 바꾼다).
    struct PendingResolve {
        SlotHandle texture;
        uint32 mipLevel = 0;
        uint32 slice = 0;
    };
    PendingResolve resolves_[graphics::MaxColorTargets];
    uint32 resolveCount_ = 0;
};

} // namespace rocks::render::testing
