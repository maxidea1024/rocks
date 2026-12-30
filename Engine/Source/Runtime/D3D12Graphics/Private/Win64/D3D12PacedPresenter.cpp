#include "D3D12PacedPresenter.h"

#include <Graphics/GraphicsLog.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

#include "D3D12DeviceImpl.h"
#include "D3D12PresentTiming.h"

namespace rocks::graphics::d3d12 {

namespace {

// 이만큼 앞까지 자고 나머지는 돈다. 고해상도 timer가 깨우는 시각의 흔들림을 덮는다.
constexpr uint64 PacedSpinNanoseconds = 1'000'000;
// 화면이 표시를 받지 않는 동안(잠긴 화면) 표시 스레드가 한 번에 기다리는 시간이다.
constexpr DWORD PacedQueueSlotTimeoutMs = 1000;
// 표시가 이만큼 막히면 로그에 남긴다. 처음 몇 번은 모두, 그 뒤로는 드문드문 남긴다.
constexpr uint64 SlowPacedNanoseconds = 250'000'000;
constexpr uint64 SlowPacedReports = 8;
constexpr uint64 SlowPacedEvery = 60;

} // namespace

D3D12PacedPresenter::D3D12PacedPresenter(ID3D12Device& device, FenceTimeline& timeline) noexcept
    : device_(device), timeline_(timeline) {
}

D3D12PacedPresenter::~D3D12PacedPresenter() {
    frames_.Stop();
    if (thread_.IsJoinable() && thread_.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("D3D12 present thread failed to join");
    }

    Detach();
    if (fenceEvent_ != nullptr) {
        CloseHandle(fenceEvent_);
    }
}

Result<void> D3D12PacedPresenter::Initialize() noexcept {
    D3D12_COMMAND_QUEUE_DESC desc = {};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
    HRESULT result = device_.CreateCommandQueue(&desc, IID_PPV_ARGS(queue_.Out()));
    if (FAILED(result)) {
        return FailStage("CreateCommandQueue (present)", result);
    }

    result = device_.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.Out()));
    if (FAILED(result)) {
        return FailStage("CreateFence (present)", result);
    }

    result = device_.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                            IID_PPV_ARGS(allocator_.Out()));
    if (FAILED(result)) {
        return FailStage("CreateCommandAllocator (present)", result);
    }

    result = device_.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator_.Get(), nullptr,
                                       IID_PPV_ARGS(list_.Out()));
    if (FAILED(result)) {
        return FailStage("CreateCommandList (present)", result);
    }

    list_->Close();
    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (fenceEvent_ == nullptr) {
        return FailStage("CreateEventW (present)", HRESULT_FROM_WIN32(GetLastError()));
    }

    platform::ThreadOptions options;
    options.name = "D3D12Present";
    options.priority = platform::ThreadPriority::Highest;
    if (thread_.Start(&D3D12PacedPresenter::Run, this, options) !=
        platform::ThreadStatus::Success) {
        return FailStage("present thread creation", E_FAIL);
    }

    return Result<void>::Success();
}

Result<void> D3D12PacedPresenter::Attach(IDXGISwapChain3* swapChain,
                                         const PresentOptions& options) noexcept {
    for (uint32 index = 0; index < BufferCount; ++index) {
        const HRESULT result = swapChain->GetBuffer(index, IID_PPV_ARGS(buffers_[index].Out()));
        if (FAILED(result)) {
            Detach();
            return FailStage("IDXGISwapChain::GetBuffer (paced)", result);
        }
    }

    const HRESULT limited = swapChain->SetMaximumFrameLatency(MaxFrameLatency);
    if (FAILED(limited)) {
        Detach();
        return FailStage("IDXGISwapChain2::SetMaximumFrameLatency", limited);
    }

    latencyWait_ = swapChain->GetFrameLatencyWaitableObject();
    if (latencyWait_ == nullptr) {
        Detach();
        return FailStage("IDXGISwapChain2::GetFrameLatencyWaitableObject", E_FAIL);
    }

    swapChain->AddRef();
    swapChain_.Attach(swapChain);
    options_ = options;
    pacing_.Reset();
    lastShown_ = 0;
    return Result<void>::Success();
}

void D3D12PacedPresenter::Drain() noexcept {
    frames_.WaitIdle();
    if (!queue_ || !fence_ || fenceEvent_ == nullptr) {
        return;
    }

    // Present도 표시 queue에 일을 넣으므로 그 뒤의 신호까지 기다린다. 장치를 잃었으면 fence가 끝난
    // 것으로 보인다.
    (void)WaitForQueue();
}

void D3D12PacedPresenter::Detach() noexcept {
    Drain();
    for (Frame& frame : pending_) {
        frame = {};
    }

    for (platform::windows::ComRef<ID3D12Resource>& buffer : buffers_) {
        buffer.Reset();
    }

    if (latencyWait_ != nullptr) {
        CloseHandle(latencyWait_);
        latencyWait_ = nullptr;
    }

    swapChain_.Reset();
}

Result<void> D3D12PacedPresenter::Submit(Frame&& frame) noexcept {
    uint32 acquired = 0;
    if (!frames_.IsAcquired(acquired) || acquired != frame.submission.pair) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PacedPresentQueue::Submission submission = frame.submission;
    pending_[acquired] = Move(frame);
    return frames_.Submit(submission);
}

D3D12PacedPresenter::Failure D3D12PacedPresenter::TakeFailure() noexcept {
    platform::LockGuard lock(recordMutex_);
    const Failure failure = failure_;
    failure_ = {};
    return failure;
}

PresentStatistics D3D12PacedPresenter::Statistics() const noexcept {
    platform::LockGuard lock(recordMutex_);
    return statistics_;
}

void D3D12PacedPresenter::Run(void* raw) noexcept {
    auto& self = *static_cast<D3D12PacedPresenter*>(raw);
    // 만들지 못하면 ms 단위로 자고, 늦은 만큼 간격이 길어진다.
    (void)self.sleeper_.Initialize();
    PacedPresentQueue::Submission next;
    while (self.frames_.Take(next)) {
        Frame& frame = self.pending_[next.pair];
        if (auto shown = self.Show(frame); !shown) {
            self.frames_.Fail(shown.Error());
        }

        // 참조는 쌍을 돌려주기 전에 놓는다. 돌려준 뒤에는 그리는 스레드가 이 칸을 다시 쓴다.
        PacedFrameGate* gate = frame.gate;
        frame = {};
        self.frames_.Complete();
        // 쌍이 빈 뒤에 알린다. 깨어난 게임 프레임의 AcquirePacedFrame이 기다리지 않는다.
        if (gate != nullptr) {
            gate->Return();
        }
    }
}

Result<void> D3D12PacedPresenter::Show(Frame& frame) noexcept {
    auto ready = timeline_.Wait(frame.submission.ready);
    if (!ready) {
        return Result<void>::Failure(ready.Error());
    }

    const bool hasGenerated = frame.submission.hasGenerated;
    (void)pacing_.NextInterval(platform::MonotonicNanoseconds(), hasGenerated);
    if (hasGenerated) {
        if (auto shown = ShowImage(frame.generated, frame.captures[0], true, 0); !shown) {
            return shown;
        }
    }

    const Image& capture = frame.captures[hasGenerated ? 1 : 0];
    const uint64 inputTime = frame.submission.inputTime;
    if (auto shown = ShowImage(frame.rendered, capture, false, inputTime); !shown) {
        return shown;
    }

    platform::LockGuard lock(recordMutex_);
    statistics_.inputToPresent =
        inputTime != 0 && lastShown_ > inputTime ? lastShown_ - inputTime : 0;
    return Result<void>::Success();
}

Result<void> D3D12PacedPresenter::ShowImage(const Image& image, const Image& capture,
                                            bool generated, uint64 inputTime) noexcept {
    WaitForQueueSlot();
    if (auto copied = CopyToBackBuffer(image, capture); !copied) {
        return copied;
    }

    const uint64 target = pacing_.TargetTime();
    WaitUntil(target);
    const uint64 start = platform::MonotonicNanoseconds();
    pacing_.Presented(start);
    const UINT flags = !options_.vsync && options_.tearing ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    const HRESULT presented = swapChain_->Present(options_.vsync ? 1 : 0, flags);
    lastShown_ = platform::MonotonicNanoseconds();
    ReportSlow("Present", lastShown_ - start);
    if (FAILED(presented)) {
        return FailStage("IDXGISwapChain::Present (paced)", presented);
    }

    slotReady_ = false;
    const uint64 displayed = RecordPresentTiming(*swapChain_.Get(), presents_, inputTime);
    platform::LockGuard lock(recordMutex_);
    if (displayed != 0) {
        statistics_.inputToDisplay = displayed;
    }

    if (generated) {
        ++statistics_.generatedPresents;
    } else {
        ++statistics_.renderedPresents;
    }

    if (target != 0) {
        statistics_.pacingError = start > target ? start - target : 0;
    }

    return Result<void>::Success();
}

Result<void> D3D12PacedPresenter::CopyToBackBuffer(const Image& image,
                                                   const Image& capture) noexcept {
    // 앞 복사는 끝까지 기다렸으므로 저장소를 다시 써도 된다.
    HRESULT result = allocator_->Reset();
    if (FAILED(result)) {
        return FailStage("ID3D12CommandAllocator::Reset (present)", result);
    }

    result = list_->Reset(allocator_.Get(), nullptr);
    if (FAILED(result)) {
        return FailStage("ID3D12GraphicsCommandList::Reset (present)", result);
    }

    ID3D12Resource* back = buffers_[swapChain_->GetCurrentBackBufferIndex()].Get();
    ID3D12Resource* source = image.resource.Get();
    const bool readable = image.state == D3D12_RESOURCE_STATE_COPY_SOURCE;
    const UINT barriers = readable ? 1 : 2;
    const D3D12_RESOURCE_BARRIER before[2] = {
        TransitionBarrier(back, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST),
        TransitionBarrier(source, image.state, D3D12_RESOURCE_STATE_COPY_SOURCE)};
    list_->ResourceBarrier(barriers, before);
    list_->CopyResource(back, source);
    D3D12_RESOURCE_STATES backState = D3D12_RESOURCE_STATE_COPY_DEST;
    if (ID3D12Resource* destination = capture.resource.Get(); destination != nullptr) {
        const D3D12_RESOURCE_BARRIER open[2] = {
            TransitionBarrier(back, backState, D3D12_RESOURCE_STATE_COPY_SOURCE),
            TransitionBarrier(destination, capture.state, D3D12_RESOURCE_STATE_COPY_DEST)};
        backState = D3D12_RESOURCE_STATE_COPY_SOURCE;
        // 이미 복사 대상 상태면 같은 상태로 바꾸는 barrier를 내지 않는다(D3D12 규칙).
        const UINT captureBarriers = capture.state == D3D12_RESOURCE_STATE_COPY_DEST ? 1 : 2;
        list_->ResourceBarrier(captureBarriers, open);
        list_->CopyResource(destination, back);
        if (captureBarriers == 2) {
            const D3D12_RESOURCE_BARRIER close =
                TransitionBarrier(destination, D3D12_RESOURCE_STATE_COPY_DEST, capture.state);
            list_->ResourceBarrier(1, &close);
        }
    }

    const D3D12_RESOURCE_BARRIER after[2] = {
        TransitionBarrier(back, backState, D3D12_RESOURCE_STATE_PRESENT),
        TransitionBarrier(source, D3D12_RESOURCE_STATE_COPY_SOURCE, image.state)};
    list_->ResourceBarrier(barriers, after);
    result = list_->Close();
    if (FAILED(result)) {
        return FailStage("ID3D12GraphicsCommandList::Close (present)", result);
    }

    ID3D12CommandList* lists[] = {list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    return WaitForQueue();
}

void D3D12PacedPresenter::WaitForQueueSlot() noexcept {
    if (slotReady_) {
        return;
    }

    while (unclaimedSlots_ != 0 && WaitForSingleObject(latencyWait_, 0) == WAIT_OBJECT_0) {
        --unclaimedSlots_;
    }

    const uint64 start = platform::MonotonicNanoseconds();
    // 시간이 지나도 실패가 아니다. 이어지는 Present가 화면의 상태를 알린다.
    if (WaitForSingleObject(latencyWait_, PacedQueueSlotTimeoutMs) == WAIT_TIMEOUT) {
        ++unclaimedSlots_;
    }

    slotReady_ = true;
    ReportSlow("The frame latency wait", platform::MonotonicNanoseconds() - start);
}

void D3D12PacedPresenter::WaitUntil(uint64 target) noexcept {
    uint64 now = platform::MonotonicNanoseconds();
    if (target > now + PacedSpinNanoseconds) {
        sleeper_.SleepNanoseconds(target - now - PacedSpinNanoseconds);
        now = platform::MonotonicNanoseconds();
    }

    while (now < target) {
        platform::CpuPause();
        now = platform::MonotonicNanoseconds();
    }
}

Result<void> D3D12PacedPresenter::WaitForQueue() noexcept {
    const uint64 value = fenceValue_ + 1;
    HRESULT result = queue_->Signal(fence_.Get(), value);
    if (FAILED(result)) {
        return FailStage("ID3D12CommandQueue::Signal (present)", result);
    }

    fenceValue_ = value;
    if (fence_->GetCompletedValue() < value) {
        result = fence_->SetEventOnCompletion(value, fenceEvent_);
        if (FAILED(result)) {
            return FailStage("ID3D12Fence::SetEventOnCompletion (present)", result);
        }

        WaitForSingleObject(fenceEvent_, INFINITE);
    }

    if (fence_->GetCompletedValue() == D3D12FenceSource::RemovedFenceValue) {
        return FailStage("present fence wait", DXGI_ERROR_DEVICE_REMOVED);
    }

    return Result<void>::Success();
}

// 장치 제거인지는 여기서 코드로만 나눈다. 손실을 게시하고 로그를 남기는 일은 소유 스레드가
// TakeFailure로 받아 한다.
Result<void> D3D12PacedPresenter::FailStage(const char* stage, HRESULT result) noexcept {
    const bool lost = result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
                      device_.GetDeviceRemovedReason() != S_OK;
    platform::LockGuard lock(recordMutex_);
    // 첫 실패를 남긴다. 장치 손실은 앞 실패를 덮는다(PacedPresentQueue::Fail과 같다).
    if (failure_.stage == nullptr || lost) {
        failure_ = {stage, result};
    }

    return Result<void>::Failure(lost ? ErrorCode::Destroyed : ErrorCode::DependencyFailed);
}

void D3D12PacedPresenter::ReportSlow(const char* stage, uint64 elapsed) noexcept {
    if (elapsed < SlowPacedNanoseconds) {
        return;
    }

    ++slowWaits_;
    if (slowWaits_ > SlowPacedReports && slowWaits_ % SlowPacedEvery != 0) {
        return;
    }

    Log::Warning(LogGraphicsD3D12,
                 "{Stage} blocked the paced present thread for {Elapsed} ms ({Count} so far)",
                 stage, elapsed / 1'000'000u, slowWaits_);
}

} // namespace rocks::graphics::d3d12
