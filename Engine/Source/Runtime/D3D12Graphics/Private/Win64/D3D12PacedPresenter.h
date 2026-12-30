#pragma once

#include <Core/Result.h>
#include <Graphics/FenceTimeline.h>
#include <Graphics/PacedFrameGate.h>
#include <Graphics/PacedPresentQueue.h>
#include <Graphics/PresentPacing.h>
#include <Graphics/PresentTimeline.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Platform/Win64/ComRef.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::graphics::d3d12 {

// Paced 스왑체인 하나의 표시 스레드다(Docs/Design/Renderer 57.6절 FG3). 자기 DIRECT queue에서 표시
// 텍스처를 백버퍼로 복사하고 간격을 맞춰 Present한다. 스왑체인은 이 queue로 만든다. 장치의
// 잠금(gate_)을 잡지 않으므로, 장치가 잠금을 쥔 채 이 스레드를 기다려도 된다.
//
// 사용 예(장치, 소유 스레드):
//   auto ready = presenter.Initialize();
//   ... CreateSwapChainForHwnd(presenter.Queue(), ...) ...
//   auto attached = presenter.Attach(swapChain, {.vsync = true, .tearing = false});
//   auto pair = presenter.Frames().Acquire();   // 실패하면 TakeFailure로 원인을 읽는다
//   auto submitted = presenter.Submit(frame);
//   presenter.Detach();                          // ResizeBuffers나 스왑체인을 놓기 전에
//
// 스레드: 모든 공개 함수는 장치 소유 스레드가 부른다.
class D3D12PacedPresenter {
public:
    // A가 화면에 있는 동안 B를 복사해 두고, 다음 A를 받을 자리도 남긴다.
    static constexpr uint32 BufferCount = 3;
    // DXGI 안에 쌓이는 표시 수의 상한이다(생성 프레임과 그린 프레임).
    static constexpr uint32 MaxFrameLatency = 2;

    struct Image {
        platform::windows::ComRef<ID3D12Resource> resource;
        // 이 텍스처의 지금 상태다. 복사 뒤 이 상태로 돌려놓는다.
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    };

    struct Frame {
        PacedPresentQueue::Submission submission;
        // submission.hasGenerated가 거짓이면 비어 있다.
        Image generated;
        Image rendered;
        // PacedPresentDesc::captures다. 비어 있으면 갈무리하지 않는다.
        Image captures[2];
        // PacedPresentDesc::gate다.
        PacedFrameGate* gate = nullptr;
    };

    struct PresentOptions {
        bool vsync = true;
        // 스왑체인을 ALLOW_TEARING으로 만들었다.
        bool tearing = false;
    };

    // 실패한 API 호출이다(LastError·장치 손실 판정에 쓴다). stage는 정적 문자열이다.
    struct Failure {
        const char* stage = nullptr;
        HRESULT result = S_OK;
    };

    // device와 timeline(graphics queue)은 이 객체보다 오래 살아야 한다.
    D3D12PacedPresenter(ID3D12Device& device, FenceTimeline& timeline) noexcept;

    // 넘긴 프레임을 모두 내보낸 뒤 스레드를 끝낸다.
    ~D3D12PacedPresenter();

    D3D12PacedPresenter(const D3D12PacedPresenter&) = delete;
    D3D12PacedPresenter& operator=(const D3D12PacedPresenter&) = delete;

    // queue·fence·명령 목록을 만들고 표시 스레드를 시작한다. 한 번만 부른다.
    // 실패: DependencyFailed(원인은 TakeFailure).
    Result<void> Initialize() noexcept;

    ID3D12CommandQueue* Queue() const noexcept {
        return queue_.Get();
    }

    PacedPresentQueue& Frames() noexcept {
        return frames_;
    }

    // Queue()로 만든 스왑체인의 백버퍼를 잡는다. 표시 대기열 길이도 정한다. 앞의 것은 Detach로 놓은
    // 상태여야 한다. 실패: DependencyFailed(원인은 TakeFailure, 아무것도 잡지 않은 상태).
    Result<void> Attach(IDXGISwapChain3* swapChain, const PresentOptions& options) noexcept;

    // 넘긴 프레임이 모두 나가고 표시 queue의 GPU 작업이 끝날 때까지 기다린다.
    void Drain() noexcept;

    // Drain 뒤 스왑체인과 백버퍼, 표시 텍스처의 참조를 모두 놓는다. 여러 번 불러도 된다.
    void Detach() noexcept;

    // 빌린 쌍(frame.submission.pair)을 표시 스레드에 넘긴다. 실패: 빌린 쌍이 아니면
    // InvalidArgument.
    Result<void> Submit(Frame&& frame) noexcept;

    // 마지막 실패를 꺼낸다. 없으면 stage가 null이다.
    Failure TakeFailure() noexcept;

    PresentStatistics Statistics() const noexcept;

private:
    static void Run(void* raw) noexcept;

    Result<void> Show(Frame& frame) noexcept;
    // 그림 하나를 다음 백버퍼에 복사하고 pacing_의 목표 시각에 내보낸다.
    // inputTime은 이 그림이 담은 입력의 시각이다(생성 프레임은 0).
    Result<void> ShowImage(const Image& image, const Image& capture, bool generated,
                           uint64 inputTime) noexcept;
    // 백버퍼에 복사한다. capture가 있으면 백버퍼에서 다시 그리로 복사한다.
    Result<void> CopyToBackBuffer(const Image& image, const Image& capture) noexcept;
    // DXGI가 표시를 하나 더 받을 때까지 기다린다. 화면이 오래 멈춰 있으면 기다리기를 그만둔다.
    void WaitForQueueSlot() noexcept;
    // target(ns, 단조 시계)까지 기다린다.
    void WaitUntil(uint64 target) noexcept;
    // 표시 queue에 넣은 작업이 모두 끝날 때까지 기다린다.
    Result<void> WaitForQueue() noexcept;
    Result<void> FailStage(const char* stage, HRESULT result) noexcept;
    void ReportSlow(const char* stage, uint64 elapsed) noexcept;

    ID3D12Device& device_;
    FenceTimeline& timeline_;
    platform::windows::ComRef<ID3D12CommandQueue> queue_;
    platform::windows::ComRef<ID3D12Fence> fence_;
    platform::windows::ComRef<ID3D12CommandAllocator> allocator_;
    platform::windows::ComRef<ID3D12GraphicsCommandList> list_;
    HANDLE fenceEvent_ = nullptr;
    uint64 fenceValue_ = 0;

    // 아래는 표시 스레드가 쉬는 동안(Drain 뒤)에만 소유 스레드가 바꾼다. frames_의 잠금이 두
    // 스레드의 차례를 정한다.
    platform::windows::ComRef<IDXGISwapChain3> swapChain_;
    platform::windows::ComRef<ID3D12Resource> buffers_[BufferCount];
    HANDLE latencyWait_ = nullptr;
    PresentOptions options_;
    PresentPacing pacing_;
    PresentTimeline presents_;
    // 마지막 Present가 돌아온 시각이다.
    uint64 lastShown_ = 0;
    // 기다려 얻은 표시 자리를 아직 쓰지 않았다(복사나 Present가 실패했다). 다음 그림이 그 자리를
    // 쓴다.
    bool slotReady_ = false;
    // 시간이 지나 자리를 얻지 못한 채 내보낸 수다. 그 표시가 끝나면 DXGI가 자리를 돌려주므로,
    // 그만큼 더 거둬야 대기열이 MaxFrameLatency를 지킨다.
    uint64 unclaimedSlots_ = 0;
    // 쌍마다 하나다. Submit이 채우고 표시 스레드가 비운다.
    Frame pending_[PacedPresentQueue::PairCount];

    PacedPresentQueue frames_;
    platform::PreciseSleeper sleeper_;
    platform::Thread thread_;
    uint64 slowWaits_ = 0;

    mutable platform::Mutex recordMutex_;
    PresentStatistics statistics_ ROCKS_GUARDED_BY(recordMutex_);
    Failure failure_ ROCKS_GUARDED_BY(recordMutex_);
};

} // namespace rocks::graphics::d3d12
