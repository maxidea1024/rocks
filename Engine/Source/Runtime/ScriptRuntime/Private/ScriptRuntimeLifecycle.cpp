#include <Base/Compiler.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptValueNames.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Platform/Memory.h>
#include "ScriptClasses.h"
#include "ScriptEventLinks.h"
#include "ScriptModuleOrder.h"
#include "ScriptTraceRecorder.h"

// 엔진 수명 통로(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1b): World 수명 dispatch가
// Sparks 클래스의 lifecycle 칸으로 부르는 hook을 VM hook으로 옮기고, Start 상태 기계·스크립트 단계
// 키·완료 관찰자를 맡는다.

namespace rocks {

namespace {

constexpr LogCategory LogScriptLifecycle{"ScriptRuntime"};

sparks::BytecodeHookKind VmHookKind(ExternalLifecycleHook hook) noexcept {
    switch (hook) {
    case ExternalLifecycleHook::Awake:
        return sparks::BytecodeHookKind::Awake;
    case ExternalLifecycleHook::Enable:
        return sparks::BytecodeHookKind::Enable;
    case ExternalLifecycleHook::Start:
        return sparks::BytecodeHookKind::Start;
    case ExternalLifecycleHook::Tick:
        return sparks::BytecodeHookKind::Tick;
    case ExternalLifecycleHook::FixedTick:
        return sparks::BytecodeHookKind::FixedTick;
    case ExternalLifecycleHook::LateTick:
        return sparks::BytecodeHookKind::LateTick;
    case ExternalLifecycleHook::Disable:
        return sparks::BytecodeHookKind::Disable;
    case ExternalLifecycleHook::Destroy:
    case ExternalLifecycleHook::Construct:
    case ExternalLifecycleHook::Count:
        break;
    }

    return sparks::BytecodeHookKind::Destroy;
}

bool IsFault(const sparks::VmCallResult& result) noexcept {
    return result.outcome == sparks::VmOutcome::Faulted;
}

// 이 스레드의 동기 스크립트 진입 깊이다(44장 d-D9 — session을 가로질러 센다).
thread_local constinit uint32 syncNesting = 0;

// 동기 진입 깊이를 범위 동안 올린다.
struct SyncNestingScope {
    SyncNestingScope() noexcept {
        ++syncNesting;
    }

    ~SyncNestingScope() noexcept {
        --syncNesting;
    }

    SyncNestingScope(const SyncNestingScope&) = delete;
    SyncNestingScope& operator=(const SyncNestingScope&) = delete;
};

} // namespace

// 바깥 진입 하나의 범위다: 끝에서 필드 통지와 관찰자 대기열을 비운다(VM 실행 밖).
struct ScriptLifecycleEntry {
    explicit ScriptLifecycleEntry(ScriptRuntime& owner) noexcept
        : runtime(owner), nested(owner.session_.Running()) {
        // spawn 범위의 중첩 진입(29.18절 b-D6)은 깊이만 올린다: 경계·끝의 통지는 부른 조각을 연
        // 바깥 진입의 것이다(VM 실행 중에 비우지 않는다).
        if (nested) {
            ++runtime.lifecycleDepth_;
            return;
        }

        // 가장 바깥 진입이 host 경계를 연다(EI3b2 D2 — World는 그 안의 파괴·활성 전환을 미룬다).
        if (runtime.lifecycleDepth_++ == 0 && runtime.entryBegin_ != nullptr) {
            runtime.openEntryEnd_ = runtime.entryEnd_;
            runtime.openEntryContext_ = runtime.entryContext_;
            runtime.entryBegin_(runtime.entryContext_);
        }
    }

    ~ScriptLifecycleEntry() noexcept {
        if (nested) {
            --runtime.lifecycleDepth_;
            return;
        }

        runtime.EndLifecycleEntry();
    }

    ScriptLifecycleEntry(const ScriptLifecycleEntry&) = delete;
    ScriptLifecycleEntry& operator=(const ScriptLifecycleEntry&) = delete;

    ScriptRuntime& runtime;
    bool nested;
};

Result<uint32> ScriptRuntime::CancelPendingCalls(ObjectHandle object) noexcept {
    auto encoded = host_.ToVm(object);
    if (!encoded) {
        return Result<uint32>::Failure(encoded.Error());
    }

    const uint32 instance = session_.Find(encoded.Value());
    if (instance == sparks::NoBytecodeIndex) {
        return Result<uint32>::Success(0);
    }

    return Result<uint32>::Success(session_.CancelWaitingCalls(instance));
}

bool ScriptRuntime::RefusesCalls(ObjectHandle object) const noexcept {
    const auto encoded = host_.ToVm(object);
    return encoded && session_.RefusesCalls(session_.Find(encoded.Value()));
}

Result<ExternalLifecycleOutcome>
ScriptRuntime::RunLifecycle(ObjectHandle handle, const ExternalLifecycleCall& call) noexcept {
    using Out = Result<ExternalLifecycleOutcome>;
    // 중첩 거부: VM 실행 중(native 호출 안)의 수명 진입은 spawn 범위의 Awake·Enable만이다(25장
    // 29.18절 b-D6 — SL World.Spawn). 그 밖은 host 계약 밖이다(World가 Warning·계수, 생성 hook이면
    // 생성 실패, Enable이면 전달 안 됨).
    // 스크립트 객체 host의 생성(46장 33.12절 so-D4)은 spawn 범위에서 Construct(`$init`만)를 먼저
    // 부른다(spawn 범위가 instance 붙이기·`$init`·떼기를 허용한다 — b-D6).
    if (session_.Running() &&
        (spawnScopes_ == 0 ||
         (call.hook != ExternalLifecycleHook::Awake && call.hook != ExternalLifecycleHook::Enable &&
          call.hook != ExternalLifecycleHook::Construct))) {
        return Out::Failure(ErrorCode::WrongContext);
    }

    auto encoded = host_.ToVm(handle);
    if (!encoded) {
        return Out::Failure(encoded.Error());
    }

    const uint64 vm = encoded.Value();
    const uint32 instance = session_.Find(vm);
    InstanceState* state = instances_.Find(vm);
    if (instance == sparks::NoBytecodeIndex || state == nullptr) {
        // Detach 뒤(Destroy·spawn 실패 — 회수 전): 할 일이 없다.
        return Out::Success(ExternalLifecycleOutcome::Done);
    }

    // 파괴 대기 객체에는 Enable·Start·Tick 계열 hook이 없다(SL 4.3절 — 12장 15절 b2-D7). World가 연
    // 진입이라도(C++ OnEnable이 자기 Actor를 즉시 파괴한 뒤 등) VM을 부르지 않는다. Awake는 생성
    // 초기화(`$init`)와 한 묶음이라 돌린다(뒤 정리 hook이 초기화된 필드를 본다).
    if (call.hook != ExternalLifecycleHook::Awake &&
        call.hook != ExternalLifecycleHook::Construct &&
        call.hook != ExternalLifecycleHook::Disable &&
        call.hook != ExternalLifecycleHook::Destroy && host_.IsPendingDestroy(vm)) {
        ++pendingHookSkips_;
        return Out::Success(ExternalLifecycleOutcome::Done);
    }

    // 만들기와 깨우기를 나눈 생성은 instance를 다른 범위에서 붙였다. 깨우는 범위로 옮겨 그 Awake·
    // Enable과 실패 정리를 받는다(25장 29.18절 b-D9).
    if (session_.Running() && call.hook != ExternalLifecycleHook::Enable) {
        if (auto joined = session_.JoinSpawn(instance); !joined) {
            return Out::Failure(joined.Error());
        }
    }

    ScriptLifecycleEntry entry(*this);
    // 새 객체는 `$init`이 Awake hook 앞이다(SR-D10 — 캡처한 클래스는 할 일이 없다). 생성 hook의
    // 기반 오류도 그 생성의 실패다(World b1a): fault와 같이 떼고 돌려준다(뒤 정리가 spawn 실패
    // instance에 Destroy hook을 돌리지 않게). 초기화가 끝나면 Done이다.
    const auto initializeFresh = [&]() noexcept -> Out {
        auto initialized = Initialize(handle);
        if (!initialized) {
            ForgetInstance(vm);
            return Out::Failure(initialized.Error());
        }

        if (IsFault(initialized.Value())) {
            ForgetInstance(vm);
            return Out::Success(ExternalLifecycleOutcome::Faulted);
        }

        return Out::Success(ExternalLifecycleOutcome::Done);
    };
    // 생성 초기화 진입(32.110절 f3c-D2 — 게임 hook을 돌리지 않는 World가 새 객체에 부른다)은
    // 모드와 무관하게 `$init`만이다.
    if (call.hook == ExternalLifecycleHook::Construct) {
        return call.fresh ? initializeFresh() : Out::Success(ExternalLifecycleOutcome::Done);
    }

    // 편집 모드(35-EI6f.ko.md 32.104절 f3-D10): 생성 초기화만 돌고 수명 hook은 없다. Destroy는
    // hook 없이 뗀다 — `$init`은 멈추지 않으므로(필드 초기값은 상수식·component 생성뿐 — SL
    // 3.11절 S0510) Disable이 취소할 정지 실행이 없고 ForgetInstance로 정리가 끝난다(32.106절).
    if (EditMode()) {
        if (call.hook == ExternalLifecycleHook::Awake && call.fresh) {
            return initializeFresh();
        }

        if (call.hook == ExternalLifecycleHook::Destroy) {
            ForgetInstance(vm);
        }

        return Out::Success(ExternalLifecycleOutcome::Done);
    }

    const sparks::BytecodeHookKind kind = VmHookKind(call.hook);
    switch (call.hook) {
    case ExternalLifecycleHook::Awake: {
        if (call.fresh) {
            auto initialized = initializeFresh();
            if (!initialized || initialized.Value() != ExternalLifecycleOutcome::Done) {
                return initialized;
            }
        }

        // Awake fault는 늘 그 생성의 실패다(SL 8.3절 spawn 행 — 발행 폐기·Detach).
        auto ran = session_.RunLifecycleHook(instance, kind, true, Span<const uint64>());
        if (!ran) {
            ForgetInstance(vm);
            return Out::Failure(ran.Error());
        }

        if (IsFault(ran.Value())) {
            ForgetInstance(vm);
            return Out::Success(ExternalLifecycleOutcome::Faulted);
        }

        return Out::Success(ExternalLifecycleOutcome::Done);
    }
    case ExternalLifecycleHook::Enable: {
        auto ran = session_.RunLifecycleHook(instance, kind, call.spawning, Span<const uint64>());
        if (!ran) {
            // 생성 묶음이면 생성 실패(떼고 돌려준다), 재활성화면 전달되지 않은 Enable이다(World가
            // externalEnabled를 세우지 않는다 — b1a 보강).
            if (call.spawning) {
                ForgetInstance(vm);
            }

            return Out::Failure(ran.Error());
        }

        if (IsFault(ran.Value()) && call.spawning) {
            ForgetInstance(vm);
            return Out::Success(ExternalLifecycleOutcome::Faulted);
        }

        // 재활성화 fault는 VM이 격리했다(Done). 원하는 Start가 있으면 처음부터 다시 돈다 — 격리
        // instance는 hook이 돌지 않아 Start가 끝난다(엔진 보류가 풀린다).
        state = instances_.Find(vm);
        if (state == nullptr) {
            return Out::Success(ExternalLifecycleOutcome::Done);
        }

        state->enabled = true;
        if (state->start == StartState::Wanted && !call.paused) {
            if (auto started = RunStart(vm, instance, *state); !started) {
                Log::Warning(LogScriptLifecycle,
                             "Sparks Start could not run again on re-enable ({Error}); it stays "
                             "wanted",
                             ErrorCodeName(started.Error()));
            }
        }

        return Out::Success(ExternalLifecycleOutcome::Done);
    }
    case ExternalLifecycleHook::Start: {
        // pause 중 Start는 없다(SL 5.4절): 미뤘다가 RunWantedStarts가 돌린다. 엔진은 보류한다.
        if (call.paused) {
            state->startHeld = true;
            SetStart(vm, *state, StartState::Wanted);
            return Out::Success(ExternalLifecycleOutcome::Pending);
        }

        if (auto opened = OpenLifecycleStage(call); !opened) {
            return Out::Failure(opened.Error());
        }

        if (auto started = RunStart(vm, instance, *state); !started) {
            // 엔진은 오류를 끝남으로 본다(보류 없음 — World b1a). 다시 돌리지 않는다.
            if (InstanceState* current = instances_.Find(vm); current != nullptr) {
                SetStart(vm, *current, StartState::Done);
            }

            return Out::Failure(started.Error());
        }

        state = instances_.Find(vm);
        if (state == nullptr || state->start == StartState::Done) {
            return Out::Success(ExternalLifecycleOutcome::Done);
        }

        state->startHeld = true;
        return Out::Success(ExternalLifecycleOutcome::Pending);
    }
    case ExternalLifecycleHook::Tick:
    case ExternalLifecycleHook::LateTick:
    case ExternalLifecycleHook::FixedTick: {
        // FixedTick은 FixedStep이 연 단계에 속한다(SL 5.4절 4행).
        if (call.hook != ExternalLifecycleHook::FixedTick) {
            if (auto opened = OpenLifecycleStage(call); !opened) {
                return Out::Failure(opened.Error());
            }
        }

        const uint64 delta = platform::BitCast<uint64>(call.deltaSeconds);
        auto ran = session_.RunLifecycleHook(instance, kind, false, Span<const uint64>(&delta, 1));
        if (!ran) {
            return Out::Failure(ran.Error());
        }

        return Out::Success(ExternalLifecycleOutcome::Done); // fault는 VM이 Tick을 멈췄다
    }
    case ExternalLifecycleHook::Disable: {
        auto ran = session_.RunLifecycleHook(instance, kind, false, Span<const uint64>());
        // VM이 정지 실행을 취소했으면 진행 중이던 Start는 다시 활성화될 때 처음부터다(SL 5.1절).
        // Start 상태는 VM 기준(StartExecutions)으로 맞춘다: 취소 전에 실패했으면 Running이 남는다.
        state = instances_.Find(vm);
        if (state != nullptr) {
            state->enabled = false;
            if (state->start == StartState::Running && session_.StartExecutions(instance) == 0) {
                SetStart(vm, *state, StartState::Wanted);
            }
        }

        if (!ran) {
            Log::Error(LogScriptLifecycle,
                       "Sparks Disable could not run ({Error}); the script instance may stay "
                       "enabled in the VM",
                       ErrorCodeName(ran.Error()));
            return Out::Failure(ran.Error());
        }

        return Out::Success(ExternalLifecycleOutcome::Done);
    }
    case ExternalLifecycleHook::Destroy: {
        // hook이 반환한 직후 Detach한다(SL 5.1절) — 오류여도 뗀다. 뒤의 release는 할 일이 없다.
        auto ran = session_.RunLifecycleHook(instance, kind, false, Span<const uint64>());
        ForgetInstance(vm);
        if (!ran) {
            return Out::Failure(ran.Error());
        }

        return Out::Success(ExternalLifecycleOutcome::Done);
    }
    case ExternalLifecycleHook::Construct: // 위에서 처리했다
    case ExternalLifecycleHook::Count:
        break;
    }

    return Out::Failure(ErrorCode::InvalidArgument);
}

Result<void> ScriptRuntime::RunStart(uint64 vm, uint32 instance, InstanceState& state) noexcept {
    // state는 호출 뒤 다시 찾는다(hook이 host 표를 바꿀 수 있다).
    if (startBeginObserver_ != nullptr) {
        startBeginObserver_(startBeginObserverUser_, state.object);
    }

    auto ran = session_.RunLifecycleHook(instance, sparks::BytecodeHookKind::Start, false,
                                         Span<const uint64>());
    if (!ran) {
        return Result<void>::Failure(ran.Error());
    }

    InstanceState* current = instances_.Find(vm);
    if (current == nullptr) {
        return Result<void>::Success();
    }

    // 정지한 Start 실행이 남으면 진행 중, 아니면 끝(fault·격리로 돌지 않은 것 포함)이다.
    SetStart(vm, *current,
             session_.StartExecutions(instance) == 0 ? StartState::Done : StartState::Running);
    return Result<void>::Success();
}

void ScriptRuntime::SetStart(uint64 vm, InstanceState& state, StartState next) noexcept {
    bool listed = next == StartState::Wanted || next == StartState::Running;
    if (listed && state.startSlot == NoStartSlot) {
        // attach가 instance 수만큼 자리를 잡았다. 그래도 못 넣으면(계약 깨짐) 추적할 수 없으니 끝난
        // 것으로 두고 엔진 보류를 푼다(Start가 영영 돌지 않거나 보류가 영영 남지 않게).
        if (auto pushed = starts_.TryPushBack(vm); !pushed) {
            Log::Error(LogScriptLifecycle,
                       "Sparks Start work list could not grow ({Error}); the Start is treated as "
                       "done so the engine stops holding it",
                       ErrorCodeName(pushed.Error()));
            next = StartState::Done;
            listed = false;
        } else {
            state.startSlot = static_cast<uint32>(starts_.Size() - 1);
        }
    }

    if (!listed && state.startSlot != NoStartSlot) {
        // 뒤 항목과 바꿔 뺀다(옮겨 온 항목의 자리를 고친다).
        const uint32 slot = state.startSlot;
        static_cast<void>(starts_.TryRemoveAtSwap(slot));
        if (slot < starts_.Size()) {
            if (InstanceState* other = instances_.Find(starts_[slot]); other != nullptr) {
                other->startSlot = slot;
            }
        }

        state.startSlot = NoStartSlot;
    }

    // 엔진이 보류 중인 Start가 끝났다: 바깥 진입 끝에 관찰자에 알린다.
    if (next == StartState::Done && state.startHeld) {
        state.startHeld = false;
        if (auto pushed = startsDone_.TryPushBack(state.object); !pushed) {
            // 계약 깨짐(attach가 자리를 잡았다): 대기열 없이 바로 알린다(VM 실행 밖이다).
            Log::Error(LogScriptLifecycle,
                       "Sparks Start completion could not be queued ({Error}); notifying the "
                       "engine immediately",
                       ErrorCodeName(pushed.Error()));
            if (startObserver_ != nullptr) {
                startObserver_(startObserverUser_, state.object);
            }
        }
    }

    state.start = next;
}

Result<void> ScriptRuntime::OpenLifecycleStage(const ExternalLifecycleCall& call) noexcept {
    // 스크립트 단계는 World phase 단위다(SL 5.4절): 같은 (프레임, phase, hook 종류)의 진입은 한
    // 단계다(객체마다 열면 단계당 전달 상한·이월 반복 판정이 객체 수만큼 어긋난다).
    const uint8 hook = static_cast<uint8>(call.hook);
    if (stage_.open && stage_.frameIndex == call.frameIndex && stage_.phase == call.phase &&
        stage_.hook == hook) {
        return Result<void>::Success();
    }

    BeginEventStage();
    if (auto opened = session_.OpenPhase(); !opened) {
        return opened;
    }

    stage_.frameIndex = call.frameIndex;
    stage_.phase = call.phase;
    stage_.hook = hook;
    stage_.open = true;
    ++stagesOpened_;
    return Result<void>::Success();
}

void ScriptRuntime::ForgetInstance(uint64 vm) noexcept {
    // 대기열에서 빼고(Flush가 사라진 instance를 보지 않게) instance를 뗀다.
    for (usize at = 0; at < dirty_.Size(); ++at) {
        if (dirty_[at] == vm) {
            static_cast<void>(dirty_.TryRemoveAtSwap(at));
            break;
        }
    }

    if (InstanceState* state = instances_.Find(vm); state != nullptr) {
        state->startHeld = false;
        SetStart(vm, *state, StartState::None);
        // 관찰자 대기열의 자리는 비운다(비우는 중일 수 있어 순서를 바꾸지 않는다).
        for (ObjectHandle& done : startsDone_) {
            done = done == state->object ? ObjectHandle{} : done;
        }

        ForgetInstanceEvents(*state);
    }

    static_cast<void>(instances_.Erase(vm));
    // 실행 중 Detach는 계약 위반이다(host 상태만 지워지고 VM instance가 남는다).
    if (auto detached = session_.Detach(session_.Find(vm)); !detached) {
        Log::Error(LogScriptLifecycle,
                   "Sparks script instance could not be detached ({Error}); it stays attached "
                   "in the VM",
                   ErrorCodeName(detached.Error()));
    }
}

void ScriptRuntime::EndLifecycleEntry() noexcept {
    if (lifecycleDepth_ > 1) {
        --lifecycleDepth_;
        return;
    }

    // 깊이를 쥔 채 비운다: 통지·콜백 안의 진입(엔진 handler → 활성 전환 등)은 비우지 않고, 그
    // 쓰기·완료도 이 순회가 빌 때까지 같은 바깥 진입 안에서 낸다. 떼어 낸 실행 요청(`Launch` — 50장
    // dl-D2)을 먼저 시작한다: 그 첫 조각의 쓰기·완료도 같은 순회가 낸다. World의 지연 변경(미룬
    // 파괴 — so-D5)은 그 뒤 경계 끝이다.
    for (uint32 round = 0;
         !dirty_.IsEmpty() || !startsDone_.IsEmpty() || session_.LaunchCount() != 0; ++round) {
        if (round == MaxFlushRounds) {
            Log::Error(LogScriptLifecycle,
                       "Sparks lifecycle entry kept producing notifications for {Rounds} rounds; "
                       "the rest wait for the next entry",
                       MaxFlushRounds);
            break;
        }

        if (session_.LaunchCount() != 0) {
            if (auto started = session_.StartLaunches(); !started) {
                Log::Error(LogScriptLifecycle,
                           "Sparks launched calls could not all start ({Error})",
                           ErrorCodeName(started.Error()));
            }
        }

        FlushFieldWrites();
        for (usize at = 0; at < startsDone_.Size(); ++at) {
            const ObjectHandle object = startsDone_[at];
            if (!object.IsNull() && startObserver_ != nullptr) {
                startObserver_(startObserverUser_, object);
            }
        }

        startsDone_.Clear();
    }

    // 엔진 Event 구독 수리(13장 d1-D4): 진입의 전달이 끝난 뒤 다시 구독하거나 죽은 발행자의
    // 연결을 지운다(VM 연결 정리 — 실행은 없다).
    if (eventLinks_ != nullptr) {
        eventLinks_->EndEntry();
    }

    // 위 순회 안의 중첩 진입이 낸 기록까지 한 번에 알린다(관찰자는 VM을 부르지 않는다).
    NotifyTickStates();
    lifecycleDepth_ = 0;
    // 진입 표지를 내린 뒤 경계를 닫는다: World가 여기서 지연 변경을 적용할 수 있고(창 밖 진입),
    // 그 hook이 다시 부르는 수명 통로는 새 바깥 진입이다.
    if (openEntryEnd_ != nullptr) {
        const EntryBoundary end = openEntryEnd_;
        void* const context = openEntryContext_;
        openEntryEnd_ = nullptr;
        openEntryContext_ = nullptr;
        end(context);
    }
}

Result<uint32> ScriptRuntime::CloseSession() noexcept {
    if (InEntry()) {
        return Result<uint32>::Failure(ErrorCode::WrongContext);
    }

    const uint32 attached = session_.AttachedCount();
    // host 표와 VM이 어긋나 있었으면(Detach 실패 뒤 남은 항목 등) 둘 다 알린다 — 닫기는 둘 다
    // 비운다.
    if (instances_.Count() != attached) {
        Log::Error(LogScriptLifecycle,
                   "Sparks runtime closed with {Host} host instance entries but {Vm} attached VM "
                   "instances",
                   instances_.Count(), attached);
    }

    if (auto closed = session_.CloseSession(); !closed) {
        return Result<uint32>::Failure(closed.Error());
    }

    // VM 닫기가 모든 연결을 통지와 함께 지웠다 — 남은 구독 칸은 통지 짝이 어긋난 버그다(d1-D4).
    if (eventLinks_ != nullptr && eventLinks_->LiveSlots() != 0) {
        Log::Error(LogScriptLifecycle,
                   "Sparks runtime closed with {Count} engine event subscriptions still open",
                   eventLinks_->LiveSlots());
    }

    // VM 쪽을 모두 뗐으니 host 표도 비운다(남은 항목이 떼어진 instance를 가리키지 않게). 닫힌
    // runtime은 소멸까지 그 Registry의 dispatch 대상이다(16장 g2-D2 — 떼어진 객체는 Destroyed).
    ClearInstanceTables();
    // VM이 쥔 값이 없으니 bridge가 자기 표를 놓는다(25장 29.5절 a1-D6).
    NotifyClosed();
    return Result<uint32>::Success(attached);
}

void ScriptRuntime::ClearInstanceTables() noexcept {
    // 이벤트 블록은 먼저 해제한다(13장 17.4절).
    instances_.ForEach(
        [this](const uint64&, InstanceState& state) noexcept { ForgetInstanceEvents(state); });

    instances_.Clear();
    dirty_.Clear();
    flushing_.Clear();
    notifying_.Clear();
    starts_.Clear();
    startsDone_.Clear();
}

Result<uint32> ScriptRuntime::ReleaseWorld() noexcept {
    if (InEntry()) {
        return Result<uint32>::Failure(ErrorCode::WrongContext);
    }

    // 재생성 결과의 handle은 놓는 World의 것이다(32.80절 c6c-D1).
    ClearRegenerationOutcome();

    const uint32 attached = session_.AttachedCount();
    if (instances_.Count() != attached) {
        Log::Error(LogScriptLifecycle,
                   "Sparks runtime released its World with {Host} host instance entries but {Vm} "
                   "attached VM instances",
                   instances_.Count(), attached);
    }

    // session은 연 채로 엔진 객체 상태만 버린다(16장 g1-D2).
    if (auto released = session_.ReleaseWorldState(); !released) {
        return Result<uint32>::Failure(released.Error());
    }

    if (eventLinks_ != nullptr && eventLinks_->LiveSlots() != 0) {
        Log::Error(LogScriptLifecycle,
                   "Sparks runtime released its World with {Count} engine event subscriptions "
                   "still open",
                   eventLinks_->LiveSlots());
    }

    ClearInstanceTables();
    host_.BindRegistry(nullptr, ObjectAccessContext{});
    share_->Bind(shareSlot_, nullptr);
    return Result<uint32>::Success(attached);
}

Result<void> ScriptRuntime::BindRegistry(ObjectRegistry& registry,
                                         const ObjectAccessContext& access) noexcept {
    if (InEntry()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const char* why = host_.Bound()                 ? "it is already bound to a registry"
                      : &registry.Types() != types_ ? "the registry uses another type registry"
                      : share_->RuntimeFor(&registry) != nullptr
                          ? "another Sparks runtime is bound to the registry"
                      : session_.AttachedCount() != 0 ? "script instances are still attached"
                                                      : nullptr;
    if (why != nullptr) {
        Log::Error(LogScriptLifecycle, "Sparks runtime could not bind a World registry: {Reason}",
                   why);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    host_.BindRegistry(&registry, access);
    share_->Bind(shareSlot_, &registry);
    return Result<void>::Success();
}

void ScriptRuntime::NotifyTickStates() noexcept {
    // 바깥 진입(객체 Tick 하나하나)마다 오는 자리라 기록이 없으면 바로 돌아간다.
    if (!session_.HasStateChanges()) {
        return;
    }

    sparks::VmStateChanges changes;
    session_.TakeStateChanges(changes);
    if (tickStateObserver_ == nullptr) {
        return;
    }

    // 지금 상태로 알린다(멈춘 뒤 reload가 푼 instance는 풀림 — a-D7). 뗀 instance는 멈춤으로
    // 알린다(받는 쪽이 파괴·회수된 객체를 넘긴다).
    for (uint32 at = 0; at < changes.count; ++at) {
        const uint32 instance = session_.Find(changes.handles[at]);
        const bool stopped = instance == sparks::NoBytecodeIndex ||
                             session_.StateOf(instance) != sparks::VmSession::InstanceState::Normal;
        tickStateObserver_(tickStateObserverUser_, host_.FromVm(changes.handles[at]), stopped);
    }

    if (changes.overflowed == 0) {
        return;
    }

    // 넘친 기록은 누구인지 모른다: 붙은 instance 중 Normal이 아닌 것을 모두 알린다(이미 알린 객체가
    // 다시 와도 받는 쪽은 그대로 둔다). 관찰자는 이 표를 바꾸지 않는다.
    Log::Info(LogScriptLifecycle,
              "Sparks state change record overflowed by {Count}; scanning all script instances "
              "for stopped ticks",
              changes.overflowed);
    instances_.ForEach([this](const uint64& vm, InstanceState& state) noexcept {
        tickStateObserver_(tickStateObserverUser_, state.object,
                           session_.StateOf(session_.Find(vm)) !=
                               sparks::VmSession::InstanceState::Normal);
    });
}

Result<void> ScriptRuntime::BeginFrame() noexcept {
    if (session_.Running()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    UpdateTrace();
    return session_.BeginFrame();
}

void ScriptRuntime::UpdateTrace() noexcept {
    // 꺼진 동안의 비용은 이 relaxed load 하나다(16장 20.6절 g3-D3).
    if (!detail::ScriptTraceEnabled()) {
        if (traceInstalled_) {
            session_.SetTraceSink(sparks::VmTraceSink{});
            trace_->Retire();
            traceInstalled_ = false;
        }

        return;
    }

    if (!trace_) {
        auto made = UniquePtr<detail::ScriptTraceRecorder>::TryMake(*allocator_, *allocator_);
        if (!made) {
            // 기록기를 만들지 못하면 이 runtime은 기록하지 않는다 — 한 번 알린다(다음 프레임에
            // 다시 시도한다).
            if (!traceAllocationWarned_) {
                traceAllocationWarned_ = true;
                Log::Warning(LogScriptLifecycle,
                             "Sparks script trace recorder could not be allocated ({Error}); "
                             "this runtime records no script trace until it can",
                             ErrorCodeName(made.Error()));
            }

            return;
        }

        trace_ = static_cast<UniquePtr<detail::ScriptTraceRecorder>&&>(made.Value());
    }

    if (!traceInstalled_) {
        session_.SetTraceSink(trace_->Sink());
        traceInstalled_ = true;
    }

    trace_->UpdateCounters(session_);
}

Result<void> ScriptRuntime::OpenStage() noexcept {
    if (session_.Running()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ScriptLifecycleEntry entry(*this);
    stage_.open = false; // 단계 밖이 연 단계 — 뒤의 Tick·LateTick 진입이 다시 연다
    BeginEventStage();
    return session_.OpenPhase();
}

Result<void> ScriptRuntime::RunWaitingRpcs() noexcept {
    if (session_.Running()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (session_.WaitingRpcCount() == 0) {
        return Result<void>::Success();
    }

    ScriptLifecycleEntry entry(*this);
    stage_.open = false;
    BeginEventStage();
    return session_.RunWaitingRpcs();
}

Result<void> ScriptRuntime::Advance(double gameDelta, double uiDelta, bool paused) noexcept {
    if (session_.Running()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ScriptLifecycleEntry entry(*this);
    stage_.open = false;
    BeginEventStage();
    return session_.Advance(gameDelta, uiDelta, paused);
}

Result<void> ScriptRuntime::FixedStep() noexcept {
    if (session_.Running()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ScriptLifecycleEntry entry(*this);
    stage_.open = false;
    BeginEventStage();
    return session_.FixedStep();
}

Result<bool> ScriptRuntime::RunPhysicsHook(ObjectHandle target, ScriptPhysicsHook hook,
                                           ObjectHandle other, ObjectHandle collider,
                                           const void* hit, TypeId hitType) noexcept {
    if (session_.Running()) {
        return Result<bool>::Failure(ErrorCode::WrongContext);
    }

    const bool collision =
        hook == ScriptPhysicsHook::CollisionEnter || hook == ScriptPhysicsHook::CollisionExit;
    if (collision && hit == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto encoded = host_.ToVm(target);
    auto encodedOther = host_.ToVm(other);
    auto encodedCollider = host_.ToVm(collider);
    if (!encoded || !encodedOther || !encodedCollider) {
        return Result<bool>::Failure(ErrorCode::WrongContext);
    }

    const uint64 vm = encoded.Value();
    const uint32 instance = session_.Find(vm);
    const InstanceState* state = instances_.Find(vm);
    if (instance == sparks::NoBytecodeIndex || state == nullptr || !state->enabled) {
        return Result<bool>::Success(false);
    }

    if (host_.IsPendingDestroy(vm)) {
        ++pendingHookSkips_;
        return Result<bool>::Success(false);
    }

    // 죽은 상대·collider는 null이다(값 통지 뒤 batch 사이에 파괴됐을 수 있다 — 19.9절 f3-D5).
    auto live = [&](uint64 value) noexcept {
        return value != 0 && host_.IsAlive(value) ? value : uint64{0};
    };
    // Trigger: (other, collider), Collision: (other) + Buf (hit — 그 값의 struct 버퍼).
    const uint64 refs[] = {live(encodedOther.Value()), live(encodedCollider.Value())};
    sparks::BytecodeHookKind kind = sparks::BytecodeHookKind::TriggerEnter;
    switch (hook) {
    case ScriptPhysicsHook::TriggerEnter:
        kind = sparks::BytecodeHookKind::TriggerEnter;
        break;
    case ScriptPhysicsHook::TriggerExit:
        kind = sparks::BytecodeHookKind::TriggerExit;
        break;
    case ScriptPhysicsHook::CollisionEnter:
        kind = sparks::BytecodeHookKind::CollisionEnter;
        break;
    case ScriptPhysicsHook::CollisionExit:
        kind = sparks::BytecodeHookKind::CollisionExit;
        break;
    }

    sparks::VmExecution& execution = session_.Execution();
    sparks::VmBuffer* hitBuffer = nullptr;
    if (collision) {
        auto made = host_.StructValueToVm(execution, hitType, hit);
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        hitBuffer = made.Value();
    }

    Result<sparks::VmCallResult> ran = Result<sparks::VmCallResult>::Failure(ErrorCode::None);
    {
        ScriptLifecycleEntry entry(*this);
        ran = session_.RunPhysicsHook(instance, kind, refs[0],
                                      Span<const uint64>(refs, collision ? 1 : 2),
                                      collision ? Span<sparks::VmBuffer* const>(&hitBuffer, 1)
                                                : Span<sparks::VmBuffer* const>());
    }

    if (hitBuffer != nullptr) {
        execution.Release(hitBuffer); // VM은 쥘 때 따로 잡는다
    }

    if (!ran) {
        return Result<bool>::Failure(ran.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> ScriptRuntime::EmitHostEvent(uint32 event, ObjectHandle publisher,
                                          Span<const ObjectHandle> objects, const void* value,
                                          TypeId valueType) noexcept {
    if (session_.Running()) {
        return Result<bool>::Failure(ErrorCode::WrongContext);
    }

    // 인자 모양이 정의와 같아야 한다(객체 수, struct 값의 유무·타입 — 19.14절 f3e-D3).
    const Span<const ScriptHostEventParameter> parameters = host_.HostEventParameters(event);
    usize objectCount = 0;
    const ScriptHostEventParameter* structParameter = nullptr;
    for (const ScriptHostEventParameter& parameter : parameters) {
        if (parameter.kind == ScriptHostEventArgument::Object) {
            ++objectCount;
        } else {
            structParameter = &parameter;
        }
    }

    if (event >= host_.HostEventCount() || objects.Size() != objectCount ||
        (structParameter == nullptr) != (value == nullptr) ||
        (structParameter != nullptr && structParameter->type != valueType)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const ScriptHost::EventBinding* binding = host_.HostEventBinding(event);
    if (binding == nullptr) {
        return Result<bool>::Success(false); // 어느 모듈도 묶지 않았다
    }

    auto encoded = host_.ToVm(publisher);
    if (!encoded) {
        return Result<bool>::Failure(ErrorCode::WrongContext);
    }

    const uint64 vm = encoded.Value();
    if (vm == 0 || !session_.HasListeners(vm)) {
        return Result<bool>::Success(false); // 듣는 이가 없다(인자를 만들지 않는다)
    }

    // 죽은 객체는 null이다(hook 인자와 같다 — f3-D5).
    uint64 refs[ScriptHost::MaxHostEventParameters] = {};
    for (usize at = 0; at < objectCount; ++at) {
        auto object = host_.ToVm(objects[at]);
        if (!object) {
            return Result<bool>::Failure(ErrorCode::WrongContext);
        }

        refs[at] = object.Value() != 0 && host_.IsAlive(object.Value()) ? object.Value() : 0;
    }

    sparks::VmExecution& execution = session_.Execution();
    sparks::VmBuffer* buffer = nullptr;
    if (structParameter != nullptr) {
        auto made = host_.StructValueToVm(execution, valueType, value);
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        buffer = made.Value();
    }

    Result<void> emitted = Result<void>::Failure(ErrorCode::None);
    {
        ScriptLifecycleEntry entry(*this);
        emitted = session_.Emit(vm, ScriptHost::EventKeyOf(*binding), Span<const uint64>(),
                                Span<const uint64>(refs, objectCount),
                                buffer != nullptr ? Span<sparks::VmBuffer* const>(&buffer, 1)
                                                  : Span<sparks::VmBuffer* const>());
    }

    if (buffer != nullptr) {
        execution.Release(buffer); // 항목은 참조를 따로 잡는다
    }

    if (!emitted) {
        return Result<bool>::Failure(emitted.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> ScriptRuntime::RunWantedStarts(bool paused) noexcept {
    if (session_.Running()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (paused || starts_.IsEmpty()) {
        return Result<void>::Success();
    }

    ScriptLifecycleEntry entry(*this);
    ErrorCode firstError = ErrorCode::None;
    // 작업 목록은 끝난 항목을 뒤 항목과 바꿔 뺀다: 빠졌으면 같은 자리를 다시 본다.
    for (usize at = 0; at < starts_.Size();) {
        const uint64 vm = starts_[at];
        InstanceState* state = instances_.Find(vm);
        // 파괴 대기 객체는 Start가 없다(b2-D7): 원함으로 남기고 파괴 적용의 Detach가 지운다.
        if (state != nullptr && state->start == StartState::Wanted && state->enabled &&
            host_.IsPendingDestroy(vm)) {
            ++pendingHookSkips_;
        } else if (state != nullptr && state->start == StartState::Wanted && state->enabled) {
            if (auto started = RunStart(vm, session_.Find(vm), *state);
                !started && firstError == ErrorCode::None) {
                firstError = started.Error(); // 남은 instance는 다음 호출이 잇는다
            }
        }

        if (at < starts_.Size() && starts_[at] == vm) {
            ++at; // 같은 항목이 그대로면(Running·실패·대상 아님) 다음으로
        }
    }

    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

void ScriptRuntime::SettleStarts() noexcept {
    if (session_.Running() || starts_.IsEmpty()) {
        return;
    }

    ScriptLifecycleEntry entry(*this);
    for (usize at = 0; at < starts_.Size();) {
        const uint64 vm = starts_[at];
        InstanceState* state = instances_.Find(vm);
        if (state != nullptr && state->start == StartState::Running &&
            session_.StartExecutions(session_.Find(vm)) == 0) {
            SetStart(vm, *state, StartState::Done);
            continue; // 뒤 항목이 이 자리로 왔다
        }

        ++at;
    }
}

uint32 ScriptRuntime::OverrideFailures(ObjectHandle object) const noexcept {
    const auto encoded = host_.ToVm(object);
    const InstanceState* const state = encoded ? instances_.Find(encoded.Value()) : nullptr;
    return state != nullptr ? state->overrideFailures : 0;
}

ExternalInvokeOutcome ScriptRuntime::InvokeOverride(detail::ScriptClassRecord& record,
                                                    ObjectHandle handle, const Guid& function,
                                                    void* frame) noexcept {
    const ExternalInvokeOutcome outcome = RunOverride(record, handle, function, frame);
    if (!outcome.called) {
        if (const auto encoded = host_.ToVm(handle)) {
            // 호출이 instance 표를 바꾸었을 수 있어 다시 찾는다.
            if (InstanceState* const state = instances_.Find(encoded.Value())) {
                ++state->overrideFailures;
            }
        }
    }

    return outcome;
}

ExternalInvokeOutcome ScriptRuntime::RunOverride(detail::ScriptClassRecord& record,
                                                 ObjectHandle handle, const Guid& function,
                                                 void* frame) noexcept {
    const auto refused = [](ErrorCode reason) noexcept {
        return ExternalInvokeOutcome{false, reason};
    };
    // 기록 표의 그 함수 항목이다(대리의 overrides와 같은 표 — 6행).
    const detail::ScriptOverrideEntry* entry = nullptr;
    for (const detail::ScriptOverrideEntry& candidate : record.overrides) {
        if (candidate.function == function) {
            entry = &candidate;
            break;
        }
    }

    const StringView method = entry != nullptr ? StringView(entry->plan->function->name.Data(),
                                                            entry->plan->function->name.Size())
                                               : StringView("?");
    // 2행: 스레드 동기 진입 깊이 상한(기록·함수마다 Error 한 번).
    if (syncNesting >= ScriptMaxSyncNesting) {
        bool reported = false;
        for (const Guid& seen : record.reportedNesting) {
            reported = reported || seen == function;
        }

        if (!reported && record.reportedNesting.TryPushBack(function)) {
            Log::Error(LogScriptLifecycle,
                       "Sparks override {Class}.{Function} was called {Depth} levels deep in "
                       "synchronous script calls on this thread; the C++ implementation ran "
                       "instead",
                       record.name.View(), method, syncNesting);
        }

        return refused(ErrorCode::CapacityExceeded);
    }

    // 3행: 편집 모드의 멈춘 VM(e10-D15 — 편집 장면 객체는 C++ 구현이다). 레벨 편집 World는 에디터가
    // 연 구간(EditorScriptScope) 안의 호출을 받는다(55장 13a-D1).
    const bool editorCall = editMode_ == ScriptEditMode::World && host_.Bound() &&
                            host_.Registry().InEditorScriptScope();
    if (EditMode() && !editorCall && !session_.Running()) {
        return refused(ErrorCode::WrongContext);
    }

    // 4행: 재생성 종료 중인 클래스.
    for (const detail::ScriptClassRecord* frozen : ending_) {
        if (frozen == &record) {
            return refused(ErrorCode::Busy);
        }
    }

    // 5행: instance가 붙지 않았다(Attach 전·실패·Detach 뒤).
    auto encoded = host_.ToVm(handle);
    if (!encoded) {
        return refused(encoded.Error());
    }

    const uint32 instance = session_.Find(encoded.Value());
    if (instance == sparks::NoBytecodeIndex || instances_.Find(encoded.Value()) == nullptr) {
        return refused(ErrorCode::NotReady);
    }

    // 6행: 표에 없다. 재정의를 지운 R2 뒤 객체 revision 교체가 미뤄진 동안(pendingReplacements_)
    // 대리의 overrides는 옛 기록의 표를 보고 이 기록(새 revision)에는 항목이 없다 — C++ 구현이다
    // (Warning 한 번 — 기록·함수마다).
    if (entry == nullptr) {
        bool reported = false;
        for (const Guid& seen : record.reportedMissing) {
            reported = reported || seen == function;
        }

        if (!reported && record.reportedMissing.TryPushBack(function)) {
            Log::Warning(LogScriptLifecycle,
                         "Sparks class {Class} no longer overrides an engine function its object "
                         "still asked for (its revision change is pending); the C++ "
                         "implementation ran instead",
                         record.name.View());
        }

        return refused(ErrorCode::WrongContext);
    }

    // 7행: 인자 변환. 배열은 이 깊이의 scratch다(중첩 호출은 다른 깊이 — 바깥 배열을 덮지 않는다).
    const uint32 depth = syncNesting;
    while (overrideScratch_.Size() <= depth) {
        auto made = UniquePtr<OverrideScratch>::TryMake(*allocator_, *allocator_);
        if (!made || !overrideScratch_.TryPushBack(Move(made.Value()))) {
            Log::Error(LogScriptLifecycle,
                       "Sparks override {Class}.{Function} could not take its arguments ({Error})",
                       record.name.View(), method, ErrorCodeName(ErrorCode::OutOfMemory));
            return refused(ErrorCode::OutOfMemory);
        }
    }

    OverrideScratch& scratch = *overrideScratch_[depth];
    sparks::VmExecution& execution = session_.Execution();
    Array<uint64>& scalars = scratch.scalars;
    Array<uint64>& refs = scratch.refs;
    Array<sparks::VmBuffer*>& buffers = scratch.buffers;
    scalars.Clear();
    refs.Clear();
    buffers.Clear();
    const auto releaseArguments = [&]() noexcept {
        for (sparks::VmBuffer* buffer : buffers) {
            execution.Release(buffer);
        }

        buffers.Clear();
    };
    if (auto taken =
            host_.OverrideArgumentsToVm(*entry->plan, frame, execution, scalars, refs, buffers);
        !taken) {
        releaseArguments();
        Log::Error(LogScriptLifecycle,
                   "Sparks override {Class}.{Function} could not take its arguments ({Error})",
                   record.name.View(), method, ErrorCodeName(taken.Error()));
        return refused(taken.Error());
    }

    // 진입 경계(d-D8): 새 진입이면 World 경계를 열고 끝에서 필드 통지·관찰자를 비운다.
    ScriptLifecycleEntry boundary(*this);
    auto synced = [&]() noexcept {
        SyncNestingScope nesting;
        return session_.CallSync(instance, *entry->module, entry->body, scalars.View(), refs.View(),
                                 buffers.View());
    }();

    releaseArguments();
    // 8행: 호출 거부(링크 대조가 막았어야 하는 모양 등).
    if (!synced) {
        Log::Error(LogScriptLifecycle,
                   "Sparks override {Class}.{Function} could not be called ({Error})",
                   record.name.View(), method, ErrorCodeName(synced.Error()));
        return refused(synced.Error());
    }

    sparks::VmSyncResult& returned = synced.Value();
    // 9·10행: 격리(로그는 격리 때)·fault(로그는 session fault 로그). 동기 함수는 정지하지 않으므로
    // Returned가 아닌 끝은 모두 실패다.
    if (returned.call.skipped || returned.call.outcome != sparks::VmOutcome::Returned) {
        session_.ReleaseSyncResult(returned);
        return refused(ErrorCode::DependencyFailed);
    }

    // 11행: 결과 쓰기.
    auto written = host_.WriteOverrideResult(*entry->plan, returned, frame);
    session_.ReleaseSyncResult(returned);
    if (!written) {
        Log::Error(LogScriptLifecycle,
                   "Sparks override {Class}.{Function} returned a value the engine cannot hold "
                   "({Error})",
                   record.name.View(), method, ErrorCodeName(written.Error()));
        return refused(written.Error());
    }

    return ExternalInvokeOutcome{true, ErrorCode::None};
}

#if ROCKS_WITH_EDITOR_DATA
EditorButtonOutcome ScriptRuntime::PressEditorButton(detail::ScriptClassRecord& record,
                                                     ObjectHandle handle,
                                                     const Guid& function) noexcept {
    const auto refused = [](ErrorCode error) noexcept { return EditorButtonOutcome{false, error}; };
    // 버튼은 에디터가 누른다. 스크립트가 도는 중(중첩)이면 그 실행이 끝난 뒤의 일이다.
    if (session_.Running() || syncNesting != 0) {
        return refused(ErrorCode::Busy);
    }

    const bool editorCall = editMode_ == ScriptEditMode::World && host_.Bound() &&
                            host_.Registry().InEditorScriptScope();
    if (EditMode() && !editorCall) {
        return refused(ErrorCode::WrongContext);
    }

    for (const detail::ScriptClassRecord* frozen : ending_) {
        if (frozen == &record) {
            return refused(ErrorCode::Busy);
        }
    }

    auto encoded = host_.ToVm(handle);
    if (!encoded) {
        return refused(encoded.Error());
    }

    const uint32 instance = session_.Find(encoded.Value());
    if (instance == sparks::NoBytecodeIndex || instances_.Find(encoded.Value()) == nullptr) {
        return refused(ErrorCode::NotReady);
    }

    // C++이 선언한 버튼의 재정의는 재정의 표가, Sparks가 선언한 버튼은 이름이 본문을 정한다.
    StringView member;
    uint32 body = sparks::NoBytecodeIndex;
    const sparks::VmLinkedModule* module = nullptr;
    for (const detail::ScriptOverrideEntry& entry : record.overrides) {
        if (entry.function == function) {
            member =
                StringView(entry.plan->function->name.Data(), entry.plan->function->name.Size());
            body = entry.body;
            module = entry.module;
        }
    }

    if (module == nullptr) {
        member = detail::FindScriptButton(record, function);
        const detail::ScriptClassRecord* target =
            member.IsEmpty() ? nullptr : detail::FindScriptMethod(record, member, body);
        if (target == nullptr) {
            return refused(ErrorCode::NotFound);
        }

        module = target->module;
    }

    ScriptLifecycleEntry boundary(*this);
    auto synced = [&]() noexcept {
        SyncNestingScope nesting;
        return session_.CallSync(instance, *module, body, Span<const uint64>(),
                                 Span<const uint64>(), Span<sparks::VmBuffer* const>());
    }();
    if (!synced) {
        Log::Error(LogScriptLifecycle,
                   "Sparks editor button {Class}.{Function} could not be called ({Error})",
                   record.name.View(), member, ErrorCodeName(synced.Error()));
        return refused(synced.Error());
    }

    // fault의 원인은 session fault 로그에 있다.
    sparks::VmSyncResult& returned = synced.Value();
    if (returned.call.skipped || returned.call.outcome != sparks::VmOutcome::Returned) {
        session_.ReleaseSyncResult(returned);
        return refused(ErrorCode::DependencyFailed);
    }

    const auto outcome = ScriptHost::VoidOutcome(returned);
    session_.ReleaseSyncResult(returned);
    return outcome ? EditorButtonOutcome{true, outcome.Value()} : refused(outcome.Error());
}
#endif

Result<void> ScriptRuntime::RunSnippet(UniquePtr<sparks::BytecodeModule> code, uint64 instructions,
                                       ScriptSnippetOutcome& out,
                                       StringBuilderBase& reason) noexcept {
    out.outcome = sparks::VmOutcome::Returned;
    out.value.Clear();
    out.fault = sparks::VmFaultKind::None;
    out.faultModule.Clear();
    out.faultLine = 0;
    out.steps = 0;
    if (EditMode() || InEntry()) {
        reason.Append(EditMode() ? "script code does not run in an edited world"
                                 : "script code is already running");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!code || code->functions.Size() != 1 || instructions == 0) {
        reason.Append("the code to run must be one function with an instruction limit");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReleaseSnippets();
    if (snippets_.Size() >= MaxHeldSnippets) {
        reason.AppendFormat("{} earlier pieces of code are still in use", snippets_.Size());
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto link = UniquePtr<sparks::VmLinkedModule>::TryMake(*allocator_, *allocator_);
    Array<const sparks::VmLinkedModule*> targets(*allocator_);
    if (!link || !targets.TryReserve(modules_.Size()) ||
        !snippets_.TryReserve(snippets_.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const UniquePtr<sparks::VmLinkedModule>& module : modules_) {
        static_cast<void>(targets.TryPushBack(module.Get())); // 예약했다
    }

    const usize bindings = host_.BindingCount();
    sparks::VmLinkedModule* const fresh[] = {link.Value().Get()};
    auto linked = sparks::LinkModule(*code, &host_, *link.Value(), reason);
    if (linked) {
        linked = sparks::LinkImports(fresh, targets.View(), reason);
    }

    if (!linked) {
        host_.TruncateBindings(bindings);
        return linked;
    }

    static_cast<void>(snippets_.TryPushBack( // 예약했다
        Snippet{Move(code), Move(link.Value()), bindings, host_.BindingCount()}));
    Result<void> called = Result<void>::Success();
    {
        ScriptLifecycleEntry entry(*this);
        called = CallSnippet(*fresh[0], instructions, out);
    }

    ReleaseSnippets();
    return called;
}

Result<void> ScriptRuntime::CallSnippet(const sparks::VmLinkedModule& link, uint64 instructions,
                                        ScriptSnippetOutcome& out) noexcept {
    auto called = session_.CallFunction(link, 0, {}, {}, {}, instructions);
    if (!called) {
        return Result<void>::Failure(called.Error());
    }

    // 결과의 버퍼를 놓기 전에 글자로 만든다. 진입이 끝나면 다른 실행이 반환 자리를 쓴다.
    const sparks::VmCallResult& result = called.Value();
    out.outcome = result.outcome;
    out.steps = result.steps;
    ScriptValueNames names(*allocator_, host_);
    StringBuilder<256> text(*allocator_);
    sparks::VmValueView view;
    if (result.outcome == sparks::VmOutcome::Faulted) {
        out.fault = result.fault.kind;
        out.faultLine = result.fault.location.line;
        if (result.fault.module != nullptr && result.fault.module != &link) {
            text.Append(detail::ScriptModuleOrderPath(result.fault.module->Module()));
        }

        return text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                : out.faultModule.TryAssign(text.View());
    }

    const sparks::BytecodeModule& code = link.Module();
    sparks::VmDebugLocal local;
    const uint64 error = result.errorCode - 1; // `Error` case 번호 + 1로 온다
    if (result.outcome == sparks::VmOutcome::Ended) {
        local.type = "Error";
        local.values = Span<const uint64>(&error, 1);
        local.available = true;
    }

    for (const sparks::BytecodeLocal& entry : code.locals) {
        if (result.outcome == sparks::VmOutcome::Returned &&
            code.String(entry.name) == sparks::VmResultLocal) {
            local.type = code.String(entry.type);
            local.bank = entry.bank;
            local.values = session_.Execution().ReturnedSlots();
            local.buffers = session_.Execution().ReturnedBuffers();
            local.available = true;
        }
    }

    Result<void> shown = Result<void>::Success();
    if (local.available && sparks::VmViewLocal(code, local, view)) {
        shown = sparks::VmAppendValue(view, names, text);
    }

    session_.Execution().ReleaseReturned();
    if (!shown || text.HasFailed()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return out.value.TryAssign(text.View());
}

void ScriptRuntime::ReleaseSnippets() noexcept {
    if (session_.Running()) {
        return;
    }

    for (usize at = snippets_.Size(); at > 0; --at) {
        const Snippet& snippet = snippets_[at - 1];
        if (session_.References(*snippet.link)) {
            continue;
        }

        if (trace_) {
            trace_->ForgetModule(*snippet.link);
        }

        session_.ForgetCode(*snippet.link);
        host_.ReleaseBindings(snippet.bindingsBegin, snippet.bindingsEnd);
        static_cast<void>(snippets_.TryRemoveAt(at - 1)); // 줄이기는 실패하지 않는다
    }
}

} // namespace rocks
