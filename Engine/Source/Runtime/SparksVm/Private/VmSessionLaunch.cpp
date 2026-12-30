#include <SparksVm/VmSession.h>

// 떼어 낸 실행 요청(`Launch` — CALLD)의 session 큐다(Docs/Design/ScriptRuntime/50-Launch.ko.md
// 37.2절 dl-D2–dl-D4): CALLD가 넣고, host가 가장 바깥 진입 끝에 StartLaunches로 시작한다.

namespace rocks::sparks {

VmFaultKind VmSession::QueueLaunch(const VmLinkedModule& module, uint32 function, uint32 instance,
                                   Span<const uint64> scalars, Span<const uint64> refs,
                                   Span<VmBuffer* const> buffers, ErrorCode& error) noexcept {
    // 시계가 멈춘 session은 떼어 낸 실행을 잇지 못한다(SetClockStopped).
    if (clockStopped_) {
        return VmFaultKind::ClockStopped;
    }

    // 한 진입 안의 폭주는 프로그램 오류다(dl-D4).
    if (pendingLaunches_ >= VmMaxPendingLaunches) {
        return VmFaultKind::BudgetExceeded;
    }

    Launch launch;
    launch.module = &module;
    launch.function = function;
    launch.instance = instance;
    launch.serial = instances_[instance].serial;
    launch.firstValue = static_cast<uint32>(launchValues_.Size());
    launch.scalarCount = static_cast<uint32>(scalars.Size());
    launch.refCount = static_cast<uint32>(refs.Size());
    launch.firstBuffer = static_cast<uint32>(launchBuffers_.Size());
    launch.bufferCount = static_cast<uint32>(buffers.Size());
    launch.live = true;
    // 자리를 먼저 잡아 넣기가 중간에 실패하지 않게 한다.
    if (!launches_.TryReserve(launches_.Size() + 1) ||
        !launchValues_.TryReserve(launchValues_.Size() + scalars.Size() + refs.Size()) ||
        !launchBuffers_.TryReserve(launchBuffers_.Size() + buffers.Size())) {
        error = ErrorCode::OutOfMemory;
        return VmFaultKind::None;
    }

    for (const uint64 value : scalars) {
        static_cast<void>(launchValues_.TryPushBack(value)); // 예약했다
    }

    for (const uint64 value : refs) {
        static_cast<void>(launchValues_.TryPushBack(value));
    }

    for (VmBuffer* buffer : buffers) {
        execution_.Retain(buffer);
        static_cast<void>(launchBuffers_.TryPushBack(buffer));
    }

    static_cast<void>(launches_.TryPushBack(launch));
    ++pendingLaunches_;
    return VmFaultKind::None;
}

void VmSession::ReleaseLaunch(Launch& launch) noexcept {
    if (!launch.live) {
        return;
    }

    for (uint32 at = 0; at < launch.bufferCount; ++at) {
        VmBuffer*& buffer = launchBuffers_[launch.firstBuffer + at];
        execution_.Release(buffer);
        buffer = nullptr;
    }

    launch.live = false;
    --pendingLaunches_;
}

uint32 VmSession::DropLaunches(uint32 instance) noexcept {
    uint32 dropped = 0;
    for (Launch& launch : launches_) {
        if (launch.live && (instance == NoBytecodeIndex || launch.instance == instance)) {
            ReleaseLaunch(launch);
            ++dropped;
        }
    }

    // 비우는 중이 아니고 남은 요청이 없으면 자리를 돌려놓는다(비우는 중이면 StartLaunches가 끝에
    // 비운다 — 순회 번호가 유효해야 한다).
    if (pendingLaunches_ == 0 && !launching_) {
        launches_.Clear();
        launchValues_.Clear();
        launchBuffers_.Clear();
    }

    return dropped;
}

void VmSession::DropModuleLaunches(const VmLinkedModule* link) noexcept {
    for (Launch& launch : launches_) {
        if (launch.live && launch.module == link) {
            ReleaseLaunch(launch);
        }
    }

    if (pendingLaunches_ == 0 && !launching_) {
        launches_.Clear();
        launchValues_.Clear();
        launchBuffers_.Clear();
    }
}

void VmSession::CompactLaunches() noexcept {
    // 남은(살아 있는) 요청을 앞으로 당긴다. 요청·값·버퍼는 넣은 순서라 앞으로만 옮긴다.
    usize keptLaunches = 0;
    usize keptValues = 0;
    usize keptBuffers = 0;
    for (usize at = 0; at < launches_.Size(); ++at) {
        Launch launch = launches_[at];
        if (!launch.live) {
            continue;
        }

        const uint32 values = launch.scalarCount + launch.refCount;
        for (uint32 slot = 0; slot < values; ++slot) {
            launchValues_[keptValues + slot] = launchValues_[launch.firstValue + slot];
        }

        for (uint32 slot = 0; slot < launch.bufferCount; ++slot) {
            launchBuffers_[keptBuffers + slot] = launchBuffers_[launch.firstBuffer + slot];
        }

        launch.firstValue = static_cast<uint32>(keptValues);
        launch.firstBuffer = static_cast<uint32>(keptBuffers);
        launches_[keptLaunches++] = launch;
        keptValues += values;
        keptBuffers += launch.bufferCount;
    }

    // 줄이기는 할당하지 않는다.
    static_cast<void>(launches_.TryResize(keptLaunches));
    static_cast<void>(launchValues_.TryResize(keptValues));
    static_cast<void>(launchBuffers_.TryResize(keptBuffers));
}

Result<uint32> VmSession::StartLaunches() noexcept {
    if (execution_.running_ || launching_) {
        return Result<uint32>::Failure(ErrorCode::WrongContext);
    }

    struct Draining {
        VmSession& session;
        ~Draining() noexcept {
            session.launching_ = false;
            // 이번에 시작한 조각이 넣은 요청은 남는다(다음 호출 몫 — dl-D2).
            session.CompactLaunches();
        }
    } draining{*this};
    launching_ = true;
    // 한 진입 기록으로 모은다(적용 루프와 같다 — 요청마다의 Call이 기록을 지우지 않는다).
    BeginEntry();
    struct Nested {
        VmSession& session;
        ~Nested() noexcept {
            session.nested_ = false;
            session.execution_.keepLogs_ = false;
        }
    } nested{*this};
    nested_ = true;
    execution_.keepLogs_ = true;
    uint32 started = 0;
    ErrorCode failure = ErrorCode::None;
    // 부른 때 있던 요청만 시작한다: 시작한 조각의 Launch는 배열 뒤에 붙고 다음 호출이 시작한다
    // (자기를 다시 Launch하는 함수가 이 순회를 끝없이 늘리지 않는다). 요청은 복사해 쓴다.
    const usize end = launches_.Size();
    for (usize at = 0; at < end; ++at) {
        if (!launches_[at].live) {
            continue;
        }

        const Launch launch = launches_[at];
        launchScalars_.Clear();
        launchRefs_.Clear();
        launchArguments_.Clear();
        bool copied = launchScalars_.TryReserve(launch.scalarCount) &&
                      launchRefs_.TryReserve(launch.refCount) &&
                      launchArguments_.TryReserve(launch.bufferCount);
        for (uint32 slot = 0; copied && slot < launch.scalarCount; ++slot) {
            static_cast<void>(launchScalars_.TryPushBack(launchValues_[launch.firstValue + slot]));
        }

        for (uint32 slot = 0; copied && slot < launch.refCount; ++slot) {
            static_cast<void>(launchRefs_.TryPushBack(
                launchValues_[launch.firstValue + launch.scalarCount + slot]));
        }

        // Buf 참조는 scratch로 옮긴다(Call이 자기 참조를 더 쥔다 — 끝나면 놓는다).
        for (uint32 slot = 0; copied && slot < launch.bufferCount; ++slot) {
            VmBuffer*& buffer = launchBuffers_[launch.firstBuffer + slot];
            static_cast<void>(launchArguments_.TryPushBack(buffer));
            buffer = nullptr;
        }

        if (!copied) {
            failure = failure == ErrorCode::None ? ErrorCode::OutOfMemory : failure;
            ReleaseLaunch(launches_[at]);
            continue;
        }

        launches_[at].live = false;
        --pendingLaunches_;
        // 시작할 때 instance가 떼어졌거나(번호 재사용 포함) 파괴 대기면 버린다(dl-D3).
        const bool attached = !closed_ && launch.instance < instances_.Size() &&
                              instances_[launch.instance].attached &&
                              instances_[launch.instance].serial == launch.serial &&
                              !instances_[launch.instance].pendingDestroy;
        if (attached) {
            Delivery delivery;
            delivery.subscriber = instances_[launch.instance].handle;
            delivery.module = launch.module;
            delivery.function = launch.function;
            delivery.launched = true;
            const usize record = deliveries_.Size();
            const bool recorded = static_cast<bool>(deliveries_.TryPushBack(delivery));
            auto called = Call(launch.instance, *launch.module, launch.function,
                               launchScalars_.View(), launchRefs_.View(), launchArguments_.View());
            execution_.keepLogs_ = true; // Call이 끈 기록 모음을 다시 켠다
            if (!called) {
                failure = failure == ErrorCode::None ? called.Error() : failure;
                if (recorded) {
                    static_cast<void>(deliveries_.TryResize(record));
                }
            } else {
                if (recorded) {
                    deliveries_[record].result = called.Value();
                }

                started += called.Value().skipped ? 0 : 1;
            }
        }

        for (VmBuffer* buffer : launchArguments_) {
            execution_.Release(buffer);
        }

        launchArguments_.Clear();
    }

    if (failure != ErrorCode::None) {
        return Result<uint32>::Failure(failure);
    }

    return Result<uint32>::Success(started);
}

} // namespace rocks::sparks
