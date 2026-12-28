#include "PlumeAllocator.h"
#include "PlumeSimUserChecks.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTickTime.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>

// solo 묶음·인스턴스 옮기기·warmup 값이다(Docs/Design/Plume/08-Simulation/
// 08.20-Pu5fTimeAndDeterminism.ko.md 8.20.3절 — UE SetSolo·TransferInstance·SetWarmupSettings).

namespace rocks {

bool PlumeSystemBatch::IsSolo() const noexcept {
    return home_ != nullptr;
}

const PlumeEmitterScripts* PlumeSystemBatch::EmitterScripts(usize index) const noexcept {
    if (home_ != nullptr) {
        return home_->EmitterScripts(index);
    }

    return emitterScripts_[index].Get();
}

Result<UniquePtr<PlumeSystemBatch>> PlumeSystemBatch::CreateSolo(PlumeSystemBatch& home) noexcept {
    // home 상태를 복사하고 시스템 프로그램만 새로 적재한다(PUD149 — Initialize는 계산기 서술을
    // 지우고 스크립트를 읽으므로 다시 쓸 수 없다). 이미터 스크립트는 home 것을 빌려 쓴다.
    using BatchResult = Result<UniquePtr<PlumeSystemBatch>>;
    auto made = UniquePtr<PlumeSystemBatch>::TryMake(detail::PlumeAllocator());
    if (!made) {
        return BatchResult::Failure(made.Error());
    }

    PlumeSystemBatch& solo = *made.Value();
    solo.home_ = &home;
    solo.compiled_ = home.compiled_;
    solo.determinism_ = home.determinism_;
    solo.randomSeed_ = home.randomSeed_;
    solo.supportLargeWorld_ = home.supportLargeWorld_;
    solo.lwcTileUpdateMode_ = home.lwcTileUpdateMode_;
    solo.initialOwnerVelocityFromActor_ = home.initialOwnerVelocityFromActor_;
    solo.systemFixedBounds_ = home.systemFixedBounds_;
    solo.fixedTick_ = home.fixedTick_;
    solo.hasEnabledEmitter_ = home.hasEnabledEmitter_;
    solo.warmupTickCount_ = home.warmupTickCount_;
    solo.tickGroup_ = home.tickGroup_;
    solo.warmupTickDelta_ = home.warmupTickDelta_;
    solo.host_ = home.host_;
    solo.externalDeferred_ = home.externalDeferred_;
    solo.hostRandom_ = home.hostRandom_;
    if (auto named = solo.name_.TryAssign(home.name_.View()); !named) {
        return BatchResult::Failure(named.Error());
    }

    for (usize index = 0; index < home.userNames_.Size(); ++index) {
        auto name = solo.userNames_.TryEmplaceBack(detail::PlumeAllocator());
        if (!name) {
            return BatchResult::Failure(name.Error());
        }

        if (auto assigned = name.Value()->TryAssign(home.userNames_[index].View()); !assigned) {
            return BatchResult::Failure(assigned.Error());
        }

        if (auto pushed = solo.userTypes_.TryPushBack(home.userTypes_[index]); !pushed) {
            return BatchResult::Failure(pushed.Error());
        }

        if (auto pushed = solo.userObjects_.TryPushBack(home.userObjects_[index]); !pushed) {
            return BatchResult::Failure(pushed.Error());
        }

        auto value = solo.userValues_.TryEmplaceBack(detail::PlumeAllocator());
        if (!value) {
            return BatchResult::Failure(value.Error());
        }

        const Span<const uint8> bytes = home.userValues_[index].View();
        if (auto resized = value.Value()->TryResize(bytes.Size()); !resized) {
            return BatchResult::Failure(resized.Error());
        }

        if (!bytes.IsEmpty()) {
            platform::MemoryCopy(value.Value()->Data(), bytes.Data(), bytes.Size());
        }
    }

    for (const PlumeEmitterSimSettings& emitter : home.emitterSettings_) {
        if (auto pushed = solo.emitterSettings_.TryPushBack(emitter); !pushed) {
            return BatchResult::Failure(pushed.Error());
        }
    }

    for (PlumeExecutionState state : home.emitterInitialStates_) {
        if (auto pushed = solo.emitterInitialStates_.TryPushBack(state); !pushed) {
            return BatchResult::Failure(pushed.Error());
        }
    }

    if (auto scripts = solo.InitializeSystemScripts(); !scripts) {
        return BatchResult::Failure(scripts.Error());
    }

    // 포트 테이블을 복사하고 시스템 스크립트 결합을 다시 만든다(인스턴스별 함수 서술은 이 묶음 행
    // 표를 가리킨다 — 09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.3절). 옮겨 오는 인스턴스의
    // 포트 데이터·결합은 그대로 쓴다(같은 프로그램·실행 객체).
    if (auto ports = solo.InitializePorts(home.ports_.View()); !ports) {
        return BatchResult::Failure(ports.Error());
    }

    return BatchResult::Success(Move(made.Value()));
}

Result<void> PlumeSystemBatch::TransferInstance(PlumeSystemInstance& instance) noexcept {
    // UE TransferInstance(상태 다섯 — 8.20.1절 테이블). 목록 자리는 먼저 잡고, 행은 붙인 뒤 원래 셋
    // 에서 지운다(지우기가 실패하면 붙인 행을 되돌린다 — 아무것도 바꾸지 않는다).
    using State = PlumeSystemInstanceState;
    PlumeSystemBatch& source = *instance.batch_;
    if (&source == this || instance.removed_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize owned = source.instances_.Size();
    for (usize index = 0; index < source.instances_.Size(); ++index) {
        if (source.instances_[index].Get() == &instance) {
            owned = index;
            break;
        }
    }

    if (owned == source.instances_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto reserved = instances_.TryReserve(instances_.Size() + 1); !reserved) {
        return reserved;
    }

    // 꺼진 묶음으로 오면 꺼진 묶음 규칙대로 Disabled로 끝낸다(묶음 Disable이 인스턴스에 하는 일).
    if (disabled_) {
        if (!source.LeaveLists(instance)) {
            return Result<void>::Failure(ErrorCode::WrongContext); // 원래 묶음이 Disabled로 알렸다
        }
    } else if (instance.state_ == State::PendingSpawn ||
               instance.state_ == State::PendingSpawnPaused) {
        const bool paused = instance.state_ == State::PendingSpawnPaused;
        Array<PlumeSystemInstance*>& to = paused ? pendingPaused_ : pending_;
        if (auto reserved = to.TryReserve(to.Size() + 1); !reserved) {
            return reserved;
        }

        RemoveFromList(paused ? source.pendingPaused_ : source.pending_, instance);
        (void)to.TryPushBack(&instance); // 위에서 자리를 잡았다
    } else if (instance.state_ == State::Running || instance.state_ == State::Paused) {
        const bool paused = instance.state_ == State::Paused;
        Array<PlumeSystemInstance*>& to = paused ? paused_ : running_;
        ParticleSet& toRows = paused ? pausedData_ : instanceData_;
        ParticleSet& fromRows = paused ? source.pausedData_ : source.instanceData_;
        if (auto reserved = to.TryReserve(to.Size() + 1); !reserved) {
            return reserved;
        }

        const ParticleBuffer* fromBuffer = fromRows.CurrentData();
        if (fromBuffer == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        auto appended = toRows.AppendRow(*fromBuffer, instance.row_);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        if (auto removed = fromRows.RemoveRowSwap(instance.row_); !removed) {
            // 갓 붙인 마지막 행을 되돌린다(새 쓰기 버퍼라 읽는 쪽이 없다).
            (void)toRows.RemoveRowSwap(appended.Value());
            return removed;
        }

        // 원래 목록에서 그 행 자리로 마지막 원소를 옮긴다(데이터셋 RemoveRowSwap과 같은 차례).
        (void)RemoveListRow(paused ? source.paused_ : source.running_,
                            static_cast<usize>(instance.row_));
        instance.row_ = appended.Value();
        (void)to.TryPushBack(&instance); // 위에서 자리를 잡았다
    }

    // 모으기 표지는 묶음마다 센 값이라 새 묶음에서 뜻이 없다(우연히 같으면 그 프레임 모으기를
    // 건너뛴다). 0은 모은 적 없음이다.
    instance.gatherStamp_ = 0;
    // 대기 중 완료 알림은 새 묶음 대기열 끝으로 옮긴다(8.20.3절).
    const bool queued = instance.notifyQueued_;
    source.CancelNotification(instance);
    UniquePtr<PlumeSystemInstance> moved = Move(source.instances_[owned]);
    (void)source.instances_.TryRemoveAtSwap(owned);
    instance.batch_ = this;
    (void)instances_.TryPushBack(Move(moved)); // 위에서 자리를 잡았다
    if (disabled_) {
        instance.actual_ = PlumeExecutionState::Disabled;
        FinishInstance(instance, false);
        if (queued) {
            QueueNotification(instance); // 옮기기 전 대기 알림은 남긴다(8.20.3절)
        }

        return Result<void>::Success();
    }

    if (queued) {
        QueueNotification(instance);
    }

    return Result<void>::Success();
}

void PlumeSystemBatch::RebindEmitterScripts(PlumeSystemInstance& instance) noexcept {
    // 스크립트 유무는 옮기기 전에 같음을 확인했다(MoveInstance). 스크립트가 없는 이미터는 입자
    // 스크립트를 묶은 적이 없다.
    for (usize index = 0; index < instance.emitters_.Size(); ++index) {
        if (const PlumeEmitterScripts* scripts = EmitterScripts(index); scripts != nullptr) {
            instance.emitters_[index]->RebindScripts(*scripts);
        }
    }
}

bool PlumeSystemBatch::ResolveWarmup(const PlumeSystemInstance& instance, int32& ticks,
                                     float& deltaTime) const noexcept {
    // UE ActivateInternal: override(−1이 아니면)·시스템 값, 수 > 0 ∧ 간격 > SMALL_NUMBER.
    ticks = warmupTickCount_;
    deltaTime = warmupTickDelta_;
    if (instance.warmupTickCount_ != -1) {
        ticks = instance.warmupTickCount_;
        deltaTime = instance.warmupTickDelta_;
    }

    return ticks > 0 && deltaTime > PlumeMinAdvanceDeltaTime;
}

Result<void>
PlumeSystemBatch::ApplyInstanceSettings(PlumeSystemInstance& instance,
                                        const PlumeInstanceSimSettings& settings) noexcept {
    // PUD153: 처음 변환·User 값을 활성 전에 둔다(UE Init이 컴포넌트 값을 묶은 뒤 Reset(ReInit)).
    if (settings.warmupTickCount < -1 || !math::IsFinite(settings.warmupTickDelta)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto set = instance.SetTransform(settings.transform); !set) {
        return set;
    }

    if (auto set = instance.SetOwnerVelocity(settings.ownerVelocity); !set) {
        return set;
    }

    PlumeParameterStore& users = instance.users_;
    for (const PlumeSimUserParameter& user : settings.userValues) {
        auto index = users.FindIndex(user.name);
        if (!index || users.TypeAt(index.Value()) != user.type ||
            !PlumeSimUserDeclarationValid(user)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 객체 값은 object 칸이고(값 byte 없음), DataPort 처음 값은 PU15 전까지 받지
        // 않는다(PU7d3a).
        const PlumeTypeClass typeClass = PlumeTypeRegistry::Layout(user.type)->typeClass;
        if (typeClass == PlumeTypeClass::DataPort) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (typeClass == PlumeTypeClass::Object) {
            if (auto set = users.SetObject(user.name, user.object, user.space); !set) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        if (user.type == PlumeTypes::Position) {
            if (user.value.Size() != sizeof(Vec3d)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            Vec3d position;
            platform::MemoryCopy(&position, user.value.Data(), sizeof(Vec3d));
            if (auto set = users.SetPosition(user.name, position); !set) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        if (auto set = users.SetValueAt(index.Value(), user.value); !set) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    instance.warmupTickCount_ = settings.warmupTickCount;
    instance.warmupTickDelta_ = settings.warmupTickDelta;
    return Result<void>::Success();
}

void PlumeSystemBatch::DestroyRemovedInstances() noexcept {
    // 알림 중·TickFrame 도중·붙잡힌 인스턴스는 그대로 둔다(없으면 훑지 않는다 — 공개 API마다
    // 부르므로).
    if (dispatching_ || frameDepth_ > 0) {
        return;
    }

    for (usize index = 0; removedCount_ > 0 && index < instances_.Size();) {
        PlumeSystemInstance& instance = *instances_[index];
        if (instance.removed_ && instance.pinned_ == 0) {
            (void)instances_.TryRemoveAtSwap(index);
            --removedCount_;
            continue;
        }

        ++index;
    }
}

void PlumeSystemBatch::QueueNotification(PlumeSystemInstance& instance) noexcept {
    if (instance.notifyQueued_) {
        return;
    }

    instance.notifyQueued_ = true;
    instance.notifyPrevious_ = notifyTail_;
    instance.notifyNext_ = nullptr;
    if (notifyTail_ != nullptr) {
        notifyTail_->notifyNext_ = &instance;
    } else {
        notifyHead_ = &instance;
    }

    notifyTail_ = &instance;
}

} // namespace rocks
