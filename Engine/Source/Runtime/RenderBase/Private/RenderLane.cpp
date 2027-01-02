#include <RenderBase/RenderLane.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/ThreadStack.h>
#include <TraceCapture/TraceCpuScope.h>

namespace rocks::render {

namespace {

constexpr LogCategory LogRenderLane{"RenderLane"};

// lane 스레드 이름이 비어 있을 때 쓰는 이름이다.
constexpr char DefaultThreadName[] = "RenderLane";

// fence 완료 통지를 한 번에 꺼내 처리하는 수다(할당 없이 묶어 처리한다).
constexpr usize InboxBatch = 16;
// 장치에서 timestamp 결과를 한 번에 꺼내는 수다.
constexpr usize TimestampBatch = 32;

// 시작할 때 미리 잡는 통지 칸 수다(프레임 slot·Retire 통지가 보통 이 안에 든다).
constexpr usize InboxReserve = 64;

// 넘긴 프레임이 GPU까지 끝나는 데 이만큼 걸리면 로그에 남긴다. 처음 몇 번은 모두, 그 뒤로는
// 드문드문 남긴다.
constexpr uint64 SlowFrameNanoseconds = 500'000'000;
constexpr uint64 SlowFrameReports = 8;
constexpr uint64 SlowFrameEvery = 60;
constexpr uint64 NanosecondsPerMillisecond = 1'000'000;
// 막힌 lane의 위치를 남기는 횟수의 상한과 한 번에 남기는 호출 수다.
constexpr uint64 MaxStallReports = 8;
constexpr usize StallFrames = 32;
constexpr usize StallTextBytes = 1024;

} // namespace

// Retire나 업로드 제출 하나의 fence 통지 문맥이다. 통지가 끝나면 스스로 해제한다.
struct RenderLane::CompletionWait {
    RenderLane* lane = nullptr;
    InboxKind kind = InboxKind::RetireCompleted;
    RenderHandle handle;
};

// readback 하나의 fence 통지 문맥이다.
struct RenderLane::ReadbackWait {
    RenderLane* lane = nullptr;
    uint64 id = 0;
};

namespace {

// 갱신 작업 값이다.
struct ContentUpdate {
    RenderHandle handle;
    uint64 offset = 0;
    uint32 mipLevel = 0;
    bool texture = false;
    // 사각형 갱신(UpdateTextureRegion)이면 참이고 rect가 대상 사각형, rowPitch가 원본 행 간격이다.
    bool region = false;
    graphics::TextureRegion2D rect;
    uint64 rowPitch = 0;
    RenderBlob data;
};

} // namespace

} // namespace rocks::render

ROCKS_LANE_TRANSFERABLE(rocks::render::ContentUpdate);

namespace rocks::render {

namespace {

void ApplyContentUpdate(RenderLaneContext& context, ContentUpdate& update) noexcept {
    if (update.texture) {
        auto texture = context.Handles().Texture(update.handle);
        if (texture) {
            auto updated = update.region
                               ? context.Device().UpdateTextureRegion(
                                     texture.Value(), update.mipLevel, update.rect, update.rowPitch,
                                     update.data.View())
                               : context.Device().UpdateTexture(texture.Value(), update.mipLevel,
                                                                update.data.View());
            if (!updated && updated.Error() != ErrorCode::InvalidArgument) {
                context.ReportFailure(updated.Error());
            }
        }

        return;
    }

    auto buffer = context.Handles().Buffer(update.handle);
    if (buffer) {
        auto updated =
            context.Device().UpdateBuffer(buffer.Value(), update.offset, update.data.View());
        if (!updated && updated.Error() != ErrorCode::InvalidArgument) {
            context.ReportFailure(updated.Error());
        }
    }
}

} // namespace

FrameTicket::FrameTicket(FrameTicket&& other) noexcept : slot_(other.slot_), frame_(other.frame_) {
    other.frame_ = 0;
}

FrameTicket& FrameTicket::operator=(FrameTicket&& other) noexcept {
    if (this != &other) {
        slot_ = other.slot_;
        frame_ = other.frame_;
        other.frame_ = 0;
    }

    return *this;
}

FrameArena& RenderFrameContext::Arena() const noexcept {
    return *lane_.arenas_[slot_];
}

graphics::Device& RenderLaneContext::Device() const noexcept {
    return lane_.device_;
}

RenderHandleTable& RenderLaneContext::Handles() const noexcept {
    return lane_.handles_;
}

RenderLaneProcessor* RenderLaneContext::Processor() const noexcept {
    return lane_.config_.processor;
}

void RenderLaneContext::Notify(const RenderNotice& notice) const noexcept {
    lane_.notices_.Push(notice);
}

void RenderLaneContext::ReportFailure(ErrorCode error) const noexcept {
    lane_.RecordFailure(error == ErrorCode::None ? ErrorCode::DependencyFailed : error);
}

RenderLane::RenderLane(Allocator& allocator, graphics::Device& device) noexcept
    : allocator_(allocator), device_(device), lane_(allocator), handles_(allocator),
      notices_(allocator), readbacks_(allocator), inbox_(allocator) {
    for (uint32 index = 0; index < MaxFrameSlots; ++index) {
        slotFence_[index].lane = this;
        slotFence_[index].slot = index;
    }
}

RenderLane::~RenderLane() noexcept {
    if (running_) {
        platform::Fatal("RenderLane destroyed while running; call Shutdown or Stop first");
    }
}

bool RenderLane::IsGameThread() const noexcept {
    return platform::CurrentThreadId() == gameThread_;
}

Result<void> RenderLane::Start(const RenderLaneConfig& config) noexcept {
    if (running_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (config.frameSlots < MinFrameSlots || config.frameSlots > MaxFrameSlots ||
        (config.mode != RenderLaneMode::Thread && config.mode != RenderLaneMode::Inline)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (config.mode == RenderLaneMode::Thread && !device_.IsOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    UniquePtr<FrameArena> arenas[MaxFrameSlots];
    for (uint32 index = 0; index < config.frameSlots; ++index) {
        auto made = UniquePtr<FrameArena>::TryMake(allocator_, allocator_, config.frameArena);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        arenas[index] = Move(made.Value());
    }

    auto reserved = inbox_.TryReserve(InboxReserve);
    if (!reserved) {
        return reserved;
    }

    const char* name = config.thread.name;
    if (name == nullptr || name[0] == '\0') {
        name = DefaultThreadName;
    }

    const usize nameBytes = platform::CStringLength(name);
    if (nameBytes > platform::MaxThreadNameBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::MemoryCopy(threadName_, name, nameBytes + 1);
    DedicatedLaneConfig laneConfig;
    laneConfig.mode = config.mode == RenderLaneMode::Thread ? DedicatedLaneMode::Thread
                                                            : DedicatedLaneMode::Inline;
    laneConfig.lane = TaskLane::Render;
    laneConfig.thread = config.thread;
    laneConfig.thread.name = threadName_;
    laneConfig.launch = config.launch;
    laneConfig.launchContext = config.launchContext;
    gameThread_ = platform::CurrentThreadId();
    auto started = lane_.Start(laneConfig);
    if (!started) {
        return started;
    }

    framesInFlight_ = config.frameSlots;

    {
        platform::LockGuard lock(gate_);
        config_ = config;
        config_.hangTimeoutMs = HangTimeoutFor(config.hangTimeoutMs, device_.Info().software);
        config_.thread.name = threadName_;
        for (uint32 index = 0; index < MaxFrameSlots; ++index) {
            arenas_[index] = Move(arenas[index]);
            slots_[index] = {};
        }

        nextFrame_ = 1;
        markerPosted_ = 0;
        markerReached_ = 0;
        laneThread_ = 0;
        stats_ = {};
        retiresDrained_ = 0;
        failure_ = ErrorCode::None;
        startupError_ = ErrorCode::None;
        startupDone_ = false;
        ready_ = false;
        framesBlocked_ = false;
        ticketOut_ = false;
        outstandingNotifies_ = 0;
        running_ = true;
    }

    laneOwnsDevice_ = config.mode == RenderLaneMode::Inline;
    if (config.mode == RenderLaneMode::Thread) {
        // 게임 lane이 소유권을 놓고 lane이 시작 작업에서 잡는다(GX10). 그 사이 게시한 표면 작업은
        // lane이 소유권을 얻은 뒤 FIFO로 실행된다.
        auto released = device_.ReleaseOwnership();
        if (!released) {
            auto stopped = lane_.Shutdown();
            (void)stopped;
            platform::LockGuard lock(gate_);
            running_ = false;
            return released;
        }

        ownershipMoved_ = true;
    }

    auto posted = PostLaneTask([this]() noexcept { RunStartup(); });
    if (!posted) {
        // lane이 소유권을 잡지 못했다. Stop이 게임 lane으로 되찾는다.
        platform::LockGuard lock(gate_);
        startupDone_ = true;
        startupError_ = posted.Error();
        changed_.NotifyAll();
    }

    return Result<void>::Success();
}

void RenderLane::RunStartup() noexcept {
    ErrorCode error = ErrorCode::None;
    if (config_.mode == RenderLaneMode::Thread) {
        auto acquired = device_.AcquireOwnership();
        if (acquired) {
            laneOwnsDevice_ = true;
        } else {
            error = acquired.Error();
        }
    }

    if (error == ErrorCode::None && config_.processor != nullptr) {
        RenderLaneContext context(*this);
        auto started = config_.processor->OnLaneStart(context);
        if (!started) {
            error = started.Error();
        }
    }

    // 내장 자원 업로드가 GPU에서 끝난 뒤 준비 완료를 게시한다(5.5절 fence → BuiltinReady).
    if (error == ErrorCode::None) {
        const graphics::GpuFencePoint last = device_.LastSubmittedFence();
        if (!last.IsNull()) {
            auto waited = device_.WaitFence(last);
            if (!waited) {
                error = waited.Error();
            }
        }

        device_.ReclaimCompleted();
    }

    {
        platform::LockGuard lock(gate_);
        if (config_.mode == RenderLaneMode::Thread) {
            laneThread_ = platform::CurrentThreadId();
        }

        startupDone_ = true;
        startupError_ = error;
        ready_ = error == ErrorCode::None;
        changed_.NotifyAll();
    }

    if (error != ErrorCode::None) {
        RecordFailure(error);
    }
}

void RenderLane::RecordFailure(ErrorCode error) noexcept {
    bool first = false;
    {
        platform::LockGuard lock(gate_);
        if (failure_ == ErrorCode::None) {
            failure_ = error;
            first = true;
        }

        changed_.NotifyAll();
    }

    if (first) {
        RenderNotice notice;
        notice.kind = error == ErrorCode::Destroyed ? RenderNoticeKind::DeviceLost
                                                    : RenderNoticeKind::LaneFailed;
        notice.error = error;
        notices_.Push(notice);
    }
}

void RenderLane::ReportStall(uint64 waitedMs) noexcept {
    const bool writing = stallWriter_.IsJoinable();
    const bool stuck =
        writing && stallWriter_.WaitForCompletion(0) != platform::WaitResult::Signaled;
    if (writing && !stuck) {
        (void)stallWriter_.Join();
    }

    StallRecord record;
    {
        platform::LockGuard lock(gate_);
        if (laneThread_ == 0 || stats_.stallReports >= MaxStallReports) {
            return;
        }

        ++stats_.stallReports;
        record.thread = laneThread_;
        record.waitedMs = waitedMs;
        // lane이 그리고 있거나 그릴 차례인 가장 오래된 프레임이다. 없으면 0이다(GPU나 다른 작업을
        // 기다린다).
        for (uint32 index = 0; index < config_.frameSlots; ++index) {
            if (slots_[index].phase == SlotPhase::Queued &&
                (record.frame == 0 || slots_[index].frame < record.frame)) {
                record.frame = slots_[index].frame;
            }
        }
    }

    if (!stuck) {
        stall_ = record;
        platform::ThreadOptions options;
        options.name = "RenderLaneStall";
        if (stallWriter_.Start(&RenderLane::WriteStall, this, options) ==
            platform::ThreadStatus::Success) {
            return;
        }
    }

    Log::Warning(LogRenderLane,
                 "The game lane has waited {Waited} ms for the render lane (frame {Frame}); where "
                 "the render lane stands could not be read{Reason}",
                 waitedMs, record.frame, stuck ? " (it may be inside a driver call)" : "");
}

void RenderLane::WriteStall(void* lane) noexcept {
    auto& self = *static_cast<RenderLane*>(lane);
    const StallRecord record = self.stall_;
    platform::ThreadStackFrame frames[StallFrames];
    const usize count = platform::CaptureThreadStack(record.thread, frames, StallFrames);
    StringBuilder<StallTextBytes> text(self.allocator_);
    for (usize index = 0; index < count; ++index) {
        const StringView module(frames[index].module,
                                platform::CStringLength(frames[index].module));
        if (!text.TryAppendFormat("{}{}+0x{:x}", index == 0 ? "" : " < ", module,
                                  frames[index].offset)) {
            break;
        }
    }

    Log::Warning(LogRenderLane,
                 "The game lane has waited {Waited} ms for the render lane (frame {Frame}); the "
                 "render lane stands at: {Stack}",
                 record.waitedMs, record.frame, count == 0 ? StringView("unknown") : text.View());
}

template <class Ready>
Result<void> RenderLane::WaitUntil(HangPolicy policy, Ready&& ready) noexcept {
    if (!IsGameThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    uint64 start = platform::MonotonicNanoseconds();
    bool startupReported = false;
    // 다음에 상한을 넘겼다고 볼 대기 시간이다. 계속 기다리는 대기는 알릴 때마다 두 배로 늘린다.
    uint64 hangMs = config_.hangTimeoutMs;
    uint64 hungMs = 0;
    // 다음에 lane의 위치를 남길 때까지의 대기 시간이다. 0이면 남기지 않는다.
    uint64 stallMs = config_.stallReportMs;
    uint64 stalledMs = 0;
    // 시작 작업을 기다린 시간은 세지 않는다.
    uint64 stallStart = start;
    for (;;) {
        if (stalledMs != 0) {
            ReportStall(stalledMs);
            stalledMs = 0;
        }

        if (hungMs != 0) {
            Log::Error(LogRenderLane,
                       "The render lane has not finished its work for {Waited} ms; the game lane "
                       "keeps waiting because what the lane uses may be released next",
                       hungMs);
            hungMs = 0;
        }

        if (startupReported) {
            startupReported = false;
            Log::Warning(LogRenderLane, "The render lane is still starting (engine shaders may be "
                                        "compiling for the first time); waiting for it to finish");
        }

        // 이미 만족했으면 펌프하지 않고 돌아온다(대기한 경우에만 펌프한다).
        {
            platform::LockGuard lock(gate_);
            if (ready()) {
                return Result<void>::Success();
            }
        }

        if (config_.pump.pump != nullptr) {
            config_.pump.pump(config_.pump.context);
            platform::LockGuard lock(gate_);
            ++stats_.pumpCalls;
        }

        // Inline 모드는 기다리는 이 스레드가 lane이다. fence 완료 통지를 lane 작업으로 처리한다.
        if (config_.mode == RenderLaneMode::Inline && running_) {
            auto processed = PostLaneTask([this]() noexcept { ProcessInbox(); });
            (void)processed;
        }

        platform::LockGuard lock(gate_);
        if (ready()) {
            return Result<void>::Success();
        }

        uint32 slice =
            config_.pump.pump != nullptr ? FrameWaitPumpIntervalMs : platform::InfiniteTimeout;
        const uint64 now = platform::MonotonicNanoseconds();
        const uint64 elapsedMs = (now - start) / NanosecondsPerMillisecond;
        if (laneThread_ == 0) {
            stallStart = now;
        } else if (stallMs != 0 && stats_.stallReports < MaxStallReports) {
            const uint64 waitedMs = (now - stallStart) / NanosecondsPerMillisecond;
            if (waitedMs >= stallMs) {
                stalledMs = math::Max<uint64>(waitedMs, 1);
                // 프로세스가 멈췄다 깨면 여러 문턱을 한꺼번에 넘는다. 한 번만 남긴다.
                while (stallMs <= waitedMs) {
                    stallMs *= 2;
                }

                continue;
            }

            slice = static_cast<uint32>(math::Min<uint64>(slice, stallMs - waitedMs));
        }

        if (config_.hangTimeoutMs != 0) {
            if (elapsedMs >= hangMs) {
                if (startupDone_) {
                    ++stats_.hangReports;
                    if (policy == HangPolicy::Fail) {
                        return Result<void>::Failure(ErrorCode::DependencyFailed);
                    }

                    hungMs = elapsedMs;
                    while (hangMs <= elapsedMs) {
                        hangMs *= 2;
                    }

                    continue;
                }

                // 시작 작업은 셰이더 캐시가 비었으면 엔진 셰이더를 모두 컴파일한다. 상한을 넘겨도
                // 멈춘 것이 아니므로 알리고 처음부터 다시 잰다.
                ++stats_.startupWaitReports;
                startupReported = true;
                start = platform::MonotonicNanoseconds();
                continue;
            }

            const uint64 remaining = hangMs - elapsedMs;
            if (remaining < slice) {
                slice = static_cast<uint32>(remaining);
            }
        }

        changed_.Wait(gate_, slice);
    }
}

Result<void> RenderLane::WaitReady() noexcept {
    // 시작 전에는 게임 lane 스레드가 아직 정해지지 않았으므로 실행 여부를 스레드보다 먼저 본다.
    {
        platform::LockGuard lock(gate_);
        if (!running_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }
    }

    if (!IsGameThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    auto waited = WaitUntil(HangPolicy::KeepWaiting, [this]() noexcept {
        return startupDone_ || failure_ != ErrorCode::None;
    });
    if (!waited) {
        return waited;
    }

    platform::LockGuard lock(gate_);
    const ErrorCode error = startupError_ != ErrorCode::None ? startupError_ : failure_;
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> RenderLane::SetFramesInFlight(uint32 count) noexcept {
    // 시작 전에는 게임 lane 스레드가 아직 정해지지 않았으므로 실행 여부를 스레드보다 먼저 본다.
    {
        platform::LockGuard lock(gate_);
        if (!running_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }
    }

    if (!IsGameThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (count < MinFrameSlots || count > config_.frameSlots) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    framesInFlight_ = count;
    return Result<void>::Success();
}

Result<FrameTicket> RenderLane::BeginFrame() noexcept {
    // 시작 전에는 게임 lane 스레드가 아직 정해지지 않았으므로 실행 여부를 스레드보다 먼저 본다.
    {
        platform::LockGuard lock(gate_);
        if (!running_ || framesBlocked_) {
            return Result<FrameTicket>::Failure(ErrorCode::ShuttingDown);
        }
    }

    if (!IsGameThread()) {
        return Result<FrameTicket>::Failure(ErrorCode::WrongThread);
    }

    {
        platform::LockGuard lock(gate_);
        if (ticketOut_) {
            return Result<FrameTicket>::Failure(ErrorCode::Busy);
        }
    }

    if (auto started = WaitReady(); !started) {
        return Result<FrameTicket>::Failure(started.Error());
    }

    uint32 slot = 0;
    // 상한만큼 앞선 프레임의 slot이다. 상한이 slot 수와 같으면 slot과 같다.
    uint32 oldest = 0;
    const auto isFree = [this, &slot, &oldest]() noexcept {
        return slots_[slot].phase == SlotPhase::Free && slots_[oldest].phase == SlotPhase::Free;
    };
    {
        platform::LockGuard lock(gate_);
        if (startupError_ != ErrorCode::None || failure_ != ErrorCode::None) {
            return Result<FrameTicket>::Failure(startupError_ != ErrorCode::None ? startupError_
                                                                                 : failure_);
        }

        slot = static_cast<uint32>((nextFrame_ - 1) % config_.frameSlots);
        oldest = static_cast<uint32>((nextFrame_ - 1 + config_.frameSlots - framesInFlight_) %
                                     config_.frameSlots);
        if (!isFree()) {
            ++stats_.slotWaits;
        }
    }

    // 빈 slot이 없거나 상한에 닿았으면 가장 오래된 프레임의 GPU 완료를 기다린다. 프레임은 순서대로
    // 끝나므로 두 slot이 비면 그보다 앞선 프레임도 모두 끝났다.
    auto freed = Result<void>::Success();
    {
        ROCKS_TRACE_CPU_SCOPE("RenderLane.WaitForFrame");
        freed = WaitUntil(HangPolicy::Fail, [this, &isFree]() noexcept {
            return isFree() || failure_ != ErrorCode::None;
        });
    }

    if (!freed) {
        return Result<FrameTicket>::Failure(freed.Error());
    }

    uint64 frame = 0;
    {
        platform::LockGuard lock(gate_);
        if (failure_ != ErrorCode::None) {
            return Result<FrameTicket>::Failure(failure_);
        }

        frame = nextFrame_++;
        slots_[slot].phase = SlotPhase::Recording;
        slots_[slot].frame = frame;
        slots_[slot].error = ErrorCode::None;
        ticketOut_ = true;
    }

    // lane은 그 slot의 프레임 처리를 끝냈고 GPU도 끝냈다. 이전 프레임의 설정 snapshot을 놓는다.
    settings_[slot].Reset();
    auto reset = arenas_[slot]->Reset();
    if (!reset) {
        platform::LockGuard lock(gate_);
        slots_[slot].phase = SlotPhase::Free;
        ticketOut_ = false;
        return Result<FrameTicket>::Failure(reset.Error());
    }

    return Result<FrameTicket>::Success(FrameTicket(slot, frame));
}

FrameArena& RenderLane::Arena(const FrameTicket& ticket) noexcept {
    if (!ticket.IsValid() || ticket.slot_ >= config_.frameSlots || !arenas_[ticket.slot_]) {
        platform::Fatal("RenderLane::Arena called with an invalid frame ticket");
    }

    return *arenas_[ticket.slot_];
}

void RenderLane::AttachSettings(const FrameTicket& ticket, RenderSettingsRef settings) noexcept {
    if (!ticket.IsValid() || ticket.slot_ >= config_.frameSlots) {
        platform::Fatal("RenderLane::AttachSettings called with an invalid frame ticket");
    }

    settings_[ticket.slot_] = Move(settings);
}

void RenderLane::AbandonFrame(FrameTicket&& ticket) noexcept {
    platform::LockGuard lock(gate_);
    if (ticket.IsValid() && ticket.slot_ < config_.frameSlots &&
        slots_[ticket.slot_].frame == ticket.frame_ &&
        slots_[ticket.slot_].phase == SlotPhase::Recording) {
        slots_[ticket.slot_].phase = SlotPhase::Free;
        ticketOut_ = false;
        changed_.NotifyAll();
    }

    ticket.frame_ = 0;
}

bool RenderLane::BeginSubmit(uint32 slot, uint64 frame) noexcept {
    platform::LockGuard lock(gate_);
    if (slot >= config_.frameSlots || slots_[slot].frame != frame ||
        slots_[slot].phase != SlotPhase::Recording) {
        return false;
    }

    // Inline 모드에서는 게시 안에서 처리까지 끝나므로 게시 전에 상태를 바꾼다.
    slots_[slot].phase = SlotPhase::Queued;
    slots_[slot].submittedAt = platform::MonotonicNanoseconds();
    ticketOut_ = false;
    ++stats_.framesSubmitted;
    ++outstandingNotifies_;
    return true;
}

void RenderLane::CancelSubmit(uint32 slot) noexcept {
    platform::LockGuard lock(gate_);
    slots_[slot].phase = SlotPhase::Recording;
    ticketOut_ = true;
    --stats_.framesSubmitted;
    --outstandingNotifies_;
    changed_.NotifyAll();
}

void RenderLane::StartFrame(uint32 slot) noexcept {
    platform::LockGuard lock(gate_);
    slots_[slot].startedAt = platform::MonotonicNanoseconds();
}

void RenderLane::FinishFrame(uint32 slot, uint64 frame, graphics::GpuFencePoint before) noexcept {
    const graphics::GpuFencePoint after = device_.LastSubmittedFence();
    const bool lost = device_.IsLost();
    {
        platform::LockGuard lock(gate_);
        slots_[slot].phase = SlotPhase::Processed;
        slots_[slot].finishedAt = platform::MonotonicNanoseconds();
        ++stats_.framesProcessed;
        changed_.NotifyAll();
    }

    if (lost) {
        RecordFailure(ErrorCode::Destroyed);
    }

    slotFence_[slot].frame = frame;
    // 이 프레임이 제출한 마지막 지점이 slot의 GPU 완료 표지다. 제출이 없으면 곧바로 완료다.
    if (after == before) {
        OnSlotFence(ErrorCode::None, &slotFence_[slot]);
        return;
    }

    auto notified = device_.NotifyFence(after, &RenderLane::OnSlotFence, &slotFence_[slot]);
    if (!notified) {
        OnSlotFence(notified.Error(), &slotFence_[slot]);
    }
}

void RenderLane::OnSlotFence(ErrorCode result, void* context) noexcept {
    auto* fence = static_cast<SlotFenceContext*>(context);
    RenderLane& lane = *fence->lane;
    InboxItem item;
    item.kind = InboxKind::FrameCompleted;
    item.error = result;
    item.slot = fence->slot;
    item.frame = fence->frame;
    lane.PushInbox(item);
    if (result != ErrorCode::None) {
        lane.RecordFailure(result);
    }

    const uint64 now = platform::MonotonicNanoseconds();
    const uint64 frame = fence->frame;
    SlotRecord record;
    uint64 slowFrames = 0;
    {
        // 마지막으로 lane을 만진다(Stop은 남은 통지가 0이 된 뒤에 끝난다).
        platform::LockGuard lock(lane.gate_);
        SlotRecord& slot = lane.slots_[fence->slot];
        record = slot;
        slot.phase = SlotPhase::Free;
        slot.error = result;
        ++lane.stats_.framesCompleted;
        if (now - record.submittedAt >= SlowFrameNanoseconds) {
            slowFrames = ++lane.stats_.slowFrames;
        }

        --lane.outstandingNotifies_;
        // 잠금을 놓으면 기다리던 쪽이 lane을 파괴할 수 있으므로 깨우는 것도 잠금 안에서 한다.
        lane.changed_.NotifyAll();
    }

    // 멈춘 듯한 화면의 원인을 로그로 가른다(RenderBase 5.7절). 되풀이되면 드문드문 적는다.
    if (slowFrames != 0 && (slowFrames <= SlowFrameReports || slowFrames % SlowFrameEvery == 0)) {
        Log::Warning(LogRenderLane,
                     "Slow frame {Frame} ({Count} so far): waited {Queued} ms for the render lane, "
                     "recorded for {Recorded} ms, then the GPU took {Gpu} ms",
                     frame, slowFrames,
                     (record.startedAt - record.submittedAt) / NanosecondsPerMillisecond,
                     (record.finishedAt - record.startedAt) / NanosecondsPerMillisecond,
                     (now - record.finishedAt) / NanosecondsPerMillisecond);
    }
}

void RenderLane::PushInbox(const InboxItem& item) noexcept {
    bool wake = false;
    ErrorCode lostError = ErrorCode::None;
    {
        platform::LockGuard lock(inboxGate_);
        auto pushed = inbox_.TryPushBack(item);
        if (!pushed) {
            lostError = pushed.Error();
        } else if (!wakePending_) {
            wakePending_ = true;
            wake = true;
        }
    }

    if (lostError != ErrorCode::None) {
        // 통지를 잃으면 회수 대기가 끝나지 않는다. lane 실패로 드러낸다.
        RecordFailure(lostError);
        return;
    }

    if (wake && config_.mode == RenderLaneMode::Thread) {
        if (!PostLaneTask([this]() noexcept { ProcessInbox(); })) {
            // 종료 중이면 Stop이 남은 통지를 게임 lane에서 처리한다. 메모리가 모자란 것이면 다음
            // 통지나 lane 작업이 함께 처리한다. 깨운 것으로 적어 두면 다음 통지도 깨우지 않는다.
            platform::LockGuard lock(inboxGate_);
            wakePending_ = false;
        }
    }

    // Inline 모드에서 기다리는 게임 lane을 깨워 통지를 처리하게 한다.
    platform::LockGuard lock(gate_);
    changed_.NotifyAll();
}

void RenderLane::ProcessInbox() noexcept {
    // 상관 id: 이 lane 작업은 처음 Post한 쪽의 상관 id로 돈다(DedicatedLane 전파). 한 번에 처리하는
    // 여러 통지는 각자 올린 쪽의 상관 id를 따로 갖지 않는다.
    // 장치를 가진 실행 흐름에서만 처리한다(소유권 반납 뒤의 lane 작업은 건너뛴다).
    if (!laneOwnsDevice_) {
        return;
    }

    for (;;) {
        InboxItem batch[InboxBatch];
        usize count = 0;
        {
            platform::LockGuard lock(inboxGate_);
            count = inbox_.Size() < InboxBatch ? inbox_.Size() : InboxBatch;
            for (usize index = 0; index < count; ++index) {
                batch[index] = inbox_[index];
            }

            if (count != 0) {
                auto removed = inbox_.TryRemoveAt(0, count);
                (void)removed;
            }

            if (inbox_.IsEmpty()) {
                wakePending_ = false;
            }
        }

        if (count == 0) {
            return;
        }

        // fence가 끝난 회수 대기 자원을 먼저 지운 뒤 통지한다(ResourceRetired는 해제 뒤다).
        // 묶음마다 한다. 앞 묶음을 처리하는 동안 끝난 fence의 통지는 앞의 회수가 보지 못했다.
        device_.ReclaimCompleted();

        for (usize index = 0; index < count; ++index) {
            const InboxItem& item = batch[index];
            RenderNotice notice;
            notice.error = item.error;
            if (item.kind == InboxKind::ReadbackCompleted) {
                FinishReadback(item.frame, item.error);
                continue;
            }

            if (item.kind == InboxKind::UploadsCompleted) {
                // 위의 ReclaimCompleted가 할 일을 마쳤다.
                continue;
            }

            if (item.kind == InboxKind::FrameCompleted) {
                PublishTimestamps();
                notice.kind = RenderNoticeKind::FrameCompleted;
                notice.frame = item.frame;
                notices_.Push(notice);
                continue;
            }

            auto removed = handles_.Remove(item.handle);
            (void)removed;
            notice.kind = RenderNoticeKind::ResourceRetired;
            notice.handle = item.handle;
            notices_.Push(notice);
            platform::LockGuard lock(gate_);
            --stats_.retiresPending;
            ++stats_.retiresCompleted;
            changed_.NotifyAll();
        }
    }
}

void RenderLane::PublishTimestamps() noexcept {
    graphics::TimestampSample samples[TimestampBatch];
    for (;;) {
        const usize count = device_.CollectTimestamps(Span<graphics::TimestampSample>(samples));
        for (usize index = 0; index < count; ++index) {
            RenderNotice notice;
            notice.kind = RenderNoticeKind::GpuTimestamp;
            notice.frame = samples[index].query;
            notice.value = samples[index].ticks;
            notice.error = samples[index].disjoint ? ErrorCode::Cancelled : ErrorCode::None;
            notice.queue = samples[index].queue;
            notices_.Push(notice);
        }

        if (count < TimestampBatch) {
            return;
        }
    }
}

Result<RenderHandle> RenderLane::ReserveHandle(RenderResourceKind kind) noexcept {
    return handles_.Reserve(kind);
}

Result<void> RenderLane::Retire(RenderHandle handle) noexcept {
    auto state = handles_.State(handle);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    return PostLaneTask([this, handle]() noexcept {
        ProcessInbox();
        RunRetire(handle);
    });
}

void RenderLane::RunRetire(RenderHandle handle) noexcept {
    auto retired = handles_.BeginRetire(handle);
    if (!retired) {
        return; // 이미 Retire한 handle의 중복 요청이다.
    }

    {
        platform::LockGuard lock(gate_);
        ++stats_.retiresPending;
    }

    // lease가 남아 있으면 장치 Retire는 마지막 lease가 풀린 lane 작업 끝으로 미룬다(7.4절).
    if (!retired.Value().deferred) {
        RetireOnDevice(handle, retired.Value());
    }
}

void RenderLane::FinishDeferredRetires() noexcept {
    RenderHandle handle;
    RenderHandleTable::RetiredResource retired;
    while (handles_.TakeReleasedRetire(handle, retired)) {
        RetireOnDevice(handle, retired);
    }
}

void RenderLane::RetireOnDevice(RenderHandle handle,
                                const RenderHandleTable::RetiredResource& retired) noexcept {
    // 장치 Retire 또는 Retire 대행자(풀 반납, 결정 R15)로 넘긴다.
    ReleaseRetiredResource(device_, handle, retired);

    // lane 작업 사이에는 기록 중인 프레임이 없으므로 장치 내부 last-use는 지금까지의 마지막 제출
    // 이하다. 그 지점이 끝나면 장치가 해제할 수 있다.
    NotifyWhenComplete(InboxKind::RetireCompleted, handle);
}

void RenderLane::NotifyWhenComplete(InboxKind kind, RenderHandle handle) noexcept {
    {
        platform::LockGuard lock(gate_);
        ++outstandingNotifies_;
    }

    const graphics::GpuFencePoint point = device_.LastSubmittedFence();
    auto memory = allocator_.Allocate(sizeof(CompletionWait), alignof(CompletionWait));
    if (!memory) {
        // 통지 문맥을 만들 수 없다. 이 lane에서 GPU 완료를 기다린 뒤 끝낸다.
        auto waited = device_.WaitFence(point);
        InboxItem item;
        item.kind = kind;
        item.error = waited ? ErrorCode::None : waited.Error();
        item.handle = handle;
        PushInbox(item);
        platform::LockGuard lock(gate_);
        --outstandingNotifies_;
        changed_.NotifyAll();
        return;
    }

    auto* wait = ConstructAt<CompletionWait>(memory.Value());
    wait->lane = this;
    wait->kind = kind;
    wait->handle = handle;
    auto notified = device_.NotifyFence(point, &RenderLane::OnCompletionFence, wait);
    if (!notified) {
        OnCompletionFence(notified.Error(), wait);
    }
}

void RenderLane::OnCompletionFence(ErrorCode result, void* context) noexcept {
    auto* wait = static_cast<CompletionWait*>(context);
    RenderLane& lane = *wait->lane;
    InboxItem item;
    item.kind = wait->kind;
    item.error = result;
    item.handle = wait->handle;
    static_assert(IsTriviallyDestructibleV<RemovePointerT<decltype(wait)>>);
    (void)lane.allocator_.Deallocate(wait);
    lane.PushInbox(item);
    platform::LockGuard lock(lane.gate_);
    --lane.outstandingNotifies_;
    lane.changed_.NotifyAll();
}

Result<void> RenderLane::UpdateBuffer(RenderHandle buffer, uint64 offset,
                                      RenderBlob&& data) noexcept {
    auto state = handles_.State(buffer);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    ContentUpdate update;
    update.handle = buffer;
    update.offset = offset;
    update.data = Move(data);
    return PostResource(Move(update), &ApplyContentUpdate);
}

Result<void> RenderLane::UpdateTexture(RenderHandle texture, uint32 mipLevel,
                                       RenderBlob&& pixels) noexcept {
    auto state = handles_.State(texture);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    ContentUpdate update;
    update.handle = texture;
    update.mipLevel = mipLevel;
    update.texture = true;
    update.data = Move(pixels);
    return PostResource(Move(update), &ApplyContentUpdate);
}

Result<void> RenderLane::UpdateTextureRegion(RenderHandle texture, uint32 mipLevel,
                                             const graphics::TextureRegion2D& region,
                                             uint64 sourceRowPitch, RenderBlob&& pixels) noexcept {
    auto state = handles_.State(texture);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    ContentUpdate update;
    update.handle = texture;
    update.mipLevel = mipLevel;
    update.texture = true;
    update.region = true;
    update.rect = region;
    update.rowPitch = sourceRowPitch;
    update.data = Move(pixels);
    return PostResource(Move(update), &ApplyContentUpdate);
}

Result<void> RenderLane::SubmitUploads() noexcept {
    return PostLaneTask([this]() noexcept {
        ProcessInbox();
        // 소유권을 놓은 뒤(종료)의 작업은 할 일이 없다. 종료가 WaitIdle로 모두 끝낸다.
        if (!laneOwnsDevice_) {
            return;
        }

        if (auto submitted = device_.SubmitUploads(); !submitted) {
            RecordFailure(submitted.Error());
            return;
        }

        NotifyWhenComplete(InboxKind::UploadsCompleted, RenderHandle{});
    });
}

Result<uint64> RenderLane::RequestReadback(RenderHandle texture, uint64 tag, uint32 mipLevel,
                                           uint32 layer) noexcept {
    auto state = handles_.State(texture);
    if (!state) {
        return Result<uint64>::Failure(state.Error());
    }

    uint64 id = 0;
    {
        platform::LockGuard lock(readbackGate_);
        ReadbackEntry entry;
        entry.id = nextReadback_++;
        entry.texture = texture;
        entry.tag = tag;
        auto pushed = readbacks_.TryPushBack(Move(entry));
        if (!pushed) {
            return Result<uint64>::Failure(pushed.Error());
        }

        id = readbacks_[readbacks_.Size() - 1].id;
    }

    auto posted = PostLaneTask([this, id, texture, mipLevel, layer]() noexcept {
        ProcessInbox();
        RunReadback(id, texture, mipLevel, layer);
    });
    if (!posted) {
        RemoveReadback(id);
        return Result<uint64>::Failure(posted.Error());
    }

    return Result<uint64>::Success(id);
}

void RenderLane::CancelReadback(uint64 readback) noexcept {
    {
        platform::LockGuard lock(readbackGate_);
        for (ReadbackEntry& entry : readbacks_) {
            if (entry.id == readback && !entry.ready) {
                // lane 작업이나 fence 통지가 남아 있다. lane이 마칠 때 장치 버퍼와 함께 뺀다.
                entry.cancelled = true;
                return;
            }
        }
    }

    RemoveReadback(readback);
}

void RenderLane::RemoveReadback(uint64 id) noexcept {
    // 결과 메모리는 잠금 밖에서 놓는다(먼저 선언해 나중에 없앤다).
    RenderBlob dropped;
    platform::LockGuard lock(readbackGate_);
    for (usize index = 0; index < readbacks_.Size(); ++index) {
        if (readbacks_[index].id == id) {
            dropped = Move(readbacks_[index].result);
            (void)readbacks_.TryRemoveAt(index);
            return;
        }
    }
}

bool RenderLane::IsReadbackCancelled(uint64 id) const noexcept {
    platform::LockGuard lock(readbackGate_);
    for (const ReadbackEntry& entry : readbacks_) {
        if (entry.id == id) {
            return entry.cancelled;
        }
    }

    return true;
}

void RenderLane::RunReadback(uint64 id, RenderHandle texture, uint32 mipLevel,
                             uint32 layer) noexcept {
    if (IsReadbackCancelled(id)) {
        // 복사를 제출하지 않는다.
        RemoveReadback(id);
        return;
    }

    auto target = handles_.Texture(texture);
    if (!target) {
        FinishReadback(id, target.Error());
        return;
    }

    auto requested = device_.RequestReadback(target.Value(), mipLevel, layer);
    if (!requested) {
        FinishReadback(id, requested.Error());
        return;
    }

    {
        platform::LockGuard lock(readbackGate_);
        for (ReadbackEntry& entry : readbacks_) {
            if (entry.id == id) {
                entry.device = requested.Value().handle;
                entry.bytes = requested.Value().bytes;
            }
        }
    }

    auto memory = allocator_.Allocate(sizeof(ReadbackWait), alignof(ReadbackWait));
    if (!memory) {
        // 통지 문맥을 만들 수 없다. 이 lane에서 GPU 완료를 기다린 뒤 끝낸다.
        auto waited = device_.WaitFence(requested.Value().completion);
        FinishReadback(id, waited ? ErrorCode::None : waited.Error());
        return;
    }

    {
        platform::LockGuard lock(gate_);
        ++outstandingNotifies_;
    }

    auto* wait = ConstructAt<ReadbackWait>(memory.Value());
    wait->lane = this;
    wait->id = id;
    auto notified =
        device_.NotifyFence(requested.Value().completion, &RenderLane::OnReadbackFence, wait);
    if (!notified) {
        OnReadbackFence(notified.Error(), wait);
    }
}

void RenderLane::OnReadbackFence(ErrorCode result, void* context) noexcept {
    auto* wait = static_cast<ReadbackWait*>(context);
    RenderLane& lane = *wait->lane;
    InboxItem item;
    item.kind = InboxKind::ReadbackCompleted;
    item.error = result;
    item.frame = wait->id;
    static_assert(IsTriviallyDestructibleV<RemovePointerT<decltype(wait)>>);
    (void)lane.allocator_.Deallocate(wait);
    lane.PushInbox(item);
    platform::LockGuard lock(lane.gate_);
    --lane.outstandingNotifies_;
    lane.changed_.NotifyAll();
}

// lane에서 readback 결과를 보관하고 통지한다(장치를 가진 실행 흐름).
void RenderLane::FinishReadback(uint64 id, ErrorCode error) noexcept {
    graphics::ReadbackHandle device;
    uint64 bytes = 0;
    RenderHandle texture;
    uint64 tag = 0;
    bool cancelled = false;
    {
        platform::LockGuard lock(readbackGate_);
        for (ReadbackEntry& entry : readbacks_) {
            if (entry.id == id) {
                device = entry.device;
                bytes = entry.bytes;
                texture = entry.texture;
                tag = entry.tag;
                cancelled = entry.cancelled;
            }
        }
    }

    RenderBlob result;
    if (error == ErrorCode::None && !device.IsNull() && !cancelled) {
        auto buffer = allocator_.Allocate(static_cast<usize>(bytes), 16);
        if (!buffer) {
            error = buffer.Error();
        } else {
            auto copied =
                device_.TryReadback(device, Span<uint8>(static_cast<uint8*>(buffer.Value()),
                                                        static_cast<usize>(bytes)));
            if (!copied || !copied.Value()) {
                error = copied ? ErrorCode::DependencyFailed : copied.Error();
            } else {
                auto blob = RenderBlob::TryCopy(
                    allocator_, Span<const uint8>(static_cast<const uint8*>(buffer.Value()),
                                                  static_cast<usize>(bytes)));
                if (blob) {
                    result = Move(blob.Value());
                } else {
                    error = blob.Error();
                }
            }

            (void)allocator_.Deallocate(buffer.Value());
        }
    }

    if (!device.IsNull()) {
        device_.ReleaseReadback(device);
    }

    {
        platform::LockGuard lock(readbackGate_);
        for (usize index = 0; index < readbacks_.Size(); ++index) {
            ReadbackEntry& entry = readbacks_[index];
            if (entry.id != id) {
                continue;
            }

            // 결과를 옮기는 사이에 놓았을 수도 있다.
            cancelled = entry.cancelled;
            if (error == ErrorCode::None && !cancelled) {
                entry.result = Move(result);
                entry.ready = true;
                entry.device = {};
            } else {
                // 실패했거나 놓은 결과는 가져갈 것이 없다.
                (void)readbacks_.TryRemoveAt(index);
            }

            break;
        }
    }

    if (cancelled) {
        return;
    }

    RenderNotice notice;
    notice.kind = RenderNoticeKind::ReadbackReady;
    notice.error = error;
    notice.frame = id;
    notice.handle = texture;
    notice.value = tag;
    notices_.Push(notice);
}

Result<uint64> RenderLane::PostReadbackResult(RenderBlob&& result, uint64 tag) noexcept {
    RenderNotice notice;
    notice.kind = RenderNoticeKind::ReadbackReady;
    notice.value = tag;
    {
        platform::LockGuard lock(readbackGate_);
        ReadbackEntry entry;
        entry.id = nextReadback_++;
        entry.tag = tag;
        entry.result = Move(result);
        entry.ready = true;
        notice.frame = entry.id;
        if (auto pushed = readbacks_.TryPushBack(Move(entry)); !pushed) {
            notice.error = pushed.Error();
        }
    }

    notices_.Push(notice);
    return notice.error == ErrorCode::None ? Result<uint64>::Success(notice.frame)
                                           : Result<uint64>::Failure(notice.error);
}

Result<RenderBlob> RenderLane::TakeReadback(uint64 readback) noexcept {
    platform::LockGuard lock(readbackGate_);
    for (usize index = 0; index < readbacks_.Size(); ++index) {
        if (readbacks_[index].id == readback && readbacks_[index].ready) {
            RenderBlob result = Move(readbacks_[index].result);
            auto removed = readbacks_.TryRemoveAt(index);
            (void)removed;
            return Result<RenderBlob>::Success(Move(result));
        }
    }

    return Result<RenderBlob>::Failure(ErrorCode::NotFound);
}

bool RenderLane::HasReadback(uint64 readback) const noexcept {
    platform::LockGuard lock(readbackGate_);
    for (const ReadbackEntry& entry : readbacks_) {
        if (entry.id == readback) {
            return !entry.cancelled;
        }
    }

    return false;
}

Result<LaneMarker> RenderLane::PostMarker() noexcept {
    uint64 sequence = 0;
    {
        platform::LockGuard lock(gate_);
        if (!running_) {
            return Result<LaneMarker>::Failure(ErrorCode::ShuttingDown);
        }

        sequence = ++markerPosted_;
    }

    auto posted = PostLaneTask([this, sequence]() noexcept {
        ProcessInbox();
        platform::LockGuard lock(gate_);
        if (sequence > markerReached_) {
            markerReached_ = sequence;
        }

        changed_.NotifyAll();
    });
    if (!posted) {
        return Result<LaneMarker>::Failure(posted.Error());
    }

    return Result<LaneMarker>::Success(LaneMarker{sequence});
}

bool RenderLane::IsReached(LaneMarker marker) const noexcept {
    platform::LockGuard lock(gate_);
    return markerReached_ >= marker.sequence;
}

Result<void> RenderLane::WaitMarker(LaneMarker marker) noexcept {
    return WaitUntil(HangPolicy::KeepWaiting,
                     [this, marker]() noexcept { return markerReached_ >= marker.sequence; });
}

Result<void> RenderLane::Drain(RenderDrainReason reason) noexcept {
    if (!IsGameThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    const auto index = static_cast<uint32>(reason);
    if (index >= RenderDrainReasonCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    {
        platform::LockGuard lock(gate_);
        ++stats_.drains[index];
    }

    auto marker = PostMarker();
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    return WaitMarker(marker.Value());
}

bool RenderLane::IsExecutingLaneTask() const noexcept {
    return lane_.IsExecutingTask();
}

bool RenderLane::IsDeviceLost() const noexcept {
    return device_.IsLost();
}

ErrorCode RenderLane::Failure() const noexcept {
    platform::LockGuard lock(gate_);
    return failure_;
}

bool RenderLane::IsReady() const noexcept {
    platform::LockGuard lock(gate_);
    return ready_;
}

RenderLaneStats RenderLane::Stats() const noexcept {
    const DedicatedLaneStats laneStats = lane_.Stats();
    platform::LockGuard lock(gate_);
    RenderLaneStats stats = stats_;
    stats.tasksPosted = laneStats.posted;
    stats.tasksCompleted = laneStats.completed;
    stats.running = running_;
    return stats;
}

void RenderLane::BlockFrames() noexcept {
    platform::LockGuard lock(gate_);
    framesBlocked_ = true;
    changed_.NotifyAll();
}

Result<void> RenderLane::WaitFramesIdle() noexcept {
    if (!running_) {
        return Result<void>::Success();
    }

    auto idle = WaitUntil(HangPolicy::KeepWaiting, [this]() noexcept {
        for (uint32 index = 0; index < config_.frameSlots; ++index) {
            if (slots_[index].phase == SlotPhase::Queued ||
                slots_[index].phase == SlotPhase::Processed) {
                return false;
            }
        }

        return true;
    });
    if (!idle) {
        return idle;
    }

    const ErrorCode failure = Failure();
    if (failure != ErrorCode::None) {
        return Result<void>::Failure(failure);
    }

    return Result<void>::Success();
}

Result<uint64> RenderLane::DrainRetires() noexcept {
    if (!running_) {
        return Result<uint64>::Success(0);
    }

    // 지금까지 게시한 Retire 작업을 lane이 모두 처리(장치 Retire·fence 통지 등록)하게 한 뒤 그 GPU
    // 완료와 회수를 기다린다.
    auto marker = PostMarker();
    if (!marker) {
        return Result<uint64>::Failure(marker.Error());
    }

    auto reached = WaitMarker(marker.Value());
    if (!reached) {
        return Result<uint64>::Failure(reached.Error());
    }

    auto drained = WaitUntil(HangPolicy::KeepWaiting,
                             [this]() noexcept { return stats_.retiresPending == 0; });
    if (!drained) {
        return Result<uint64>::Failure(drained.Error());
    }

    platform::LockGuard lock(gate_);
    const uint64 count = stats_.retiresCompleted - retiresDrained_;
    retiresDrained_ = stats_.retiresCompleted;
    return Result<uint64>::Success(count);
}

Result<void> RenderLane::CloseResources() noexcept {
    if (!running_) {
        return Result<void>::Success();
    }

    // 4·5단계: 처리기가 내장 자원·스왑체인을 Retire하고, 장치 WaitIdle로 회수 완료를 기다린다.
    auto posted = PostLaneTask([this]() noexcept {
        ProcessInbox();
        if (!laneOwnsDevice_) {
            return;
        }

        if (config_.processor != nullptr) {
            RenderLaneContext context(*this);
            config_.processor->OnLaneStop(context);
        }

        auto idle = device_.WaitIdle();
        device_.ReclaimCompleted();
        ProcessInbox();
        const usize pending = device_.PendingRetireCount();
        platform::LockGuard lock(gate_);
        closeError_ = idle ? ErrorCode::None : idle.Error();
        closeDevicePending_ = pending;
        changed_.NotifyAll();
    });
    if (!posted) {
        return posted;
    }

    // OnLaneStop이 lane 작업 안에서 게시하는 Retire는 지금 게시하는 마커보다 뒤에 설 수 있다(lane이
    // 종료 작업을 아직 시작하지 않았을 때). 종료 작업이 끝난 것을 먼저 기다린 뒤 drain해야 그
    // Retire까지 닫고 센다.
    auto stopMarker = PostMarker();
    if (!stopMarker) {
        return Result<void>::Failure(stopMarker.Error());
    }

    if (auto stopped = WaitMarker(stopMarker.Value()); !stopped) {
        return stopped;
    }

    auto drained = DrainRetires();
    if (!drained) {
        return Result<void>::Failure(drained.Error());
    }

    platform::LockGuard lock(gate_);
    if (closeError_ != ErrorCode::None) {
        return Result<void>::Failure(closeError_);
    }

    // closure 확인: 남은 렌더 handle·Retire 대기·장치 회수 대기가 없어야 한다.
    stats_.liveHandles = handles_.Count();
    stats_.devicePendingRetires = closeDevicePending_;
    if (stats_.liveHandles != 0 || stats_.retiresPending != 0 || closeDevicePending_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

Result<void> RenderLane::Stop() noexcept {
    if (!running_) {
        return Result<void>::Success();
    }

    if (!IsGameThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    // 6단계: 남은 lane 작업과 장치 fence 통지를 모두 끝낸다.
    Result<void> outcome = Drain(RenderDrainReason::Shutdown);
    auto settled =
        WaitUntil(HangPolicy::KeepWaiting, [this]() noexcept { return outstandingNotifies_ == 0; });
    if (!settled && outcome) {
        outcome = Move(settled);
    }

    // 7단계: lane이 장치 소유권을 놓고, lane을 닫은 뒤 게임 lane이 다시 잡는다.
    if (ownershipMoved_) {
        auto released = PostLaneTask([this]() noexcept {
            ProcessInbox();
            if (laneOwnsDevice_) {
                auto dropped = device_.ReleaseOwnership();
                (void)dropped;
                laneOwnsDevice_ = false;
            }
        });
        (void)released;
    }

    auto shut = lane_.Shutdown();
    if (!shut && outcome) {
        outcome = Move(shut);
    }

    if (stallWriter_.IsJoinable()) {
        (void)stallWriter_.Join();
    }

    if (ownershipMoved_) {
        auto acquired = device_.AcquireOwnership();
        platform::LockGuard lock(gate_);
        stats_.ownershipReturned = acquired.IsOk();
        if (!acquired && outcome) {
            outcome = Move(acquired);
        }

        ownershipMoved_ = false;
    }

    // lane이 닫힌 뒤 도착한 통지가 있으면 장치를 다시 가진 이 스레드에서 처리한다.
    laneOwnsDevice_ = true;
    ProcessInbox();
    laneOwnsDevice_ = false;
    // lane이 닫혔으므로 모든 slot의 설정 snapshot을 놓는다.
    for (RenderSettingsRef& settings : settings_) {
        settings.Reset();
    }

    const DedicatedLaneStats laneStats = lane_.Stats();
    platform::LockGuard lock(gate_);
    running_ = false;
    if (laneStats.posted != laneStats.completed && outcome) {
        outcome = Result<void>::Failure(ErrorCode::Busy);
    }

    return outcome;
}

Result<void> RenderLane::Shutdown() noexcept {
    if (!running_) {
        return Result<void>::Success();
    }

    Result<void> outcome = Result<void>::Success();
    auto keep = [&outcome](Result<void>&& step) noexcept {
        if (!step && outcome) {
            outcome = Move(step);
        }
    };
    BlockFrames();
    keep(WaitFramesIdle());
    for (;;) {
        auto drained = DrainRetires();
        if (!drained) {
            keep(Result<void>::Failure(drained.Error()));
            break;
        }

        if (drained.Value() == 0) {
            break;
        }
    }

    keep(CloseResources());
    keep(Stop());
    return outcome;
}

} // namespace rocks::render
