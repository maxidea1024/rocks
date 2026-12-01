#include "ObjectRegistryInternal.h"

#include <Object/ObjectRegistry.h>
#include <Object/ReclaimObserver.h>
#include <Platform/Fatal.h>

// ObjectRegistry의 회수 관찰자와 객체별 표지다(Docs/Design/ReclaimObserver.ko.md RO-D1–RO-D4).
// 표지는 슬롯 hot byte의 bit(소유 스레드만 쓴다)이고, 표지 수는 Stats가 읽으므로 잠금 안에서
// 바꾼다. 회수 직전 호출은 DestroyReclaimed(ObjectRegistryGcReclaim.cpp)가 한다.
namespace rocks {

using namespace registry_detail;

ReclaimObserver::~ReclaimObserver() {
    if (registry_ != nullptr) {
        platform::Fatal("ReclaimObserver destroyed while attached to an ObjectRegistry");
    }
}

Result<void> ObjectRegistry::SetReclaimObserver(const ObjectAccessContext& access,
                                                ReclaimObserver* observer) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return valid;
    }

    if (observer == reclaimObserver_) {
        return Result<void>::Success();
    }

    if (observer != nullptr && observer->registry_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 표지가 가리킬 관찰자가 없어지면 회수 때 정리가 빠진다(RO-D3).
    if (reclaimWatched_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (reclaimObserver_ != nullptr) {
        reclaimObserver_->registry_ = nullptr;
    }

    reclaimObserver_ = observer;
    if (observer != nullptr) {
        observer->registry_ = this;
    }

    return Result<void>::Success();
}

namespace {

// 표지할 수 있는 대상의 판정이다(RO-D3): 재사용·Free·Exhausted·공개 전(Reserved)은 StaleHandle,
// Alive (GC cutoff로 하얗게 된 것은 빼고)·DestroyRequested만 받고 그 밖은 Destroyed.
Result<void> CheckWatchTarget(bool found, SlotState state, bool cutoff) noexcept {
    if (!found || state == SlotState::Free || state == SlotState::Exhausted ||
        state == SlotState::Reserved) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if ((state == SlotState::Alive && !cutoff) || state == SlotState::DestroyRequested) {
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::Destroyed);
}

} // namespace

Result<void> ObjectRegistry::WatchReclaim(const ObjectAccessContext& access,
                                          ObjectHandle object) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return valid;
    }

    if (reclaimObserver_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Slot* slot = FindSlot(object);
    {
        platform::LockGuard lock(gate_);
        // 종료가 시작되면 새 표지를 받지 않는다(Shutdown 회수 콜백 안의 표지 포함 — 해제는 받는다).
        if (closed_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }

        auto target = CheckWatchTarget(slot != nullptr, slot ? slot->state : SlotState::Free,
                                       slot != nullptr && IsCutoff(slot));
        if (!target) {
            return target;
        }

        if (!slot->reclaimWatched) {
            slot->reclaimWatched = true;
            ++reclaimWatched_;
        }
    }

    return Result<void>::Success();
}

Result<void> ObjectRegistry::UnwatchReclaim(const ObjectAccessContext& access,
                                            ObjectHandle object) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return valid;
    }

    // 해제는 세대가 맞는 슬롯이면 회수 대기·회수 중(같은 회수 묶음의 다른 객체)이어도 받는다 —
    // 회수는 관찰자를 부르기 직전에 표지를 보므로 여기서 끄면 그 콜백은 오지 않는다(이중 정리
    // 없음).
    Slot* slot = FindSlot(object);
    {
        platform::LockGuard lock(gate_);
        if (slot == nullptr || slot->state == SlotState::Free ||
            slot->state == SlotState::Exhausted || slot->state == SlotState::Reserved) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (slot->reclaimWatched) {
            slot->reclaimWatched = false;
            --reclaimWatched_;
        }
    }

    return Result<void>::Success();
}

bool ObjectRegistry::IsReclaimWatched(ObjectHandle object) const noexcept {
    const Slot* slot = FindSlot(object);
    return slot != nullptr && slot->reclaimWatched;
}

void ObjectRegistry::NotifyReclaimed(ReclaimWork& work) noexcept {
    // 표지를 먼저 끈다(정확히 1회 — RO-D4). 슬롯은 Reclaiming이라 같은 표지를 다시 켤 수 없고,
    // 재사용은 세대를 올린다. bit와 계수는 한 잠금 안에서 바꾼다(Debug Stats의 슬롯 재계산이 둘을
    // 대조한다).
    Slot& slot = *work.slot;
    {
        platform::LockGuard lock(gate_);
        slot.reclaimWatched = false;
        --reclaimWatched_;
    }

    if (reclaimObserver_ == nullptr) {
        platform::Fatal("A reclaim-watched object was reclaimed without a ReclaimObserver");
    }

    reclaimObserver_->OnObjectReclaimed(ObjectHandle{domain_, slot.index, slot.generation},
                                        *work.object);
}

} // namespace rocks
