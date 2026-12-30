#include "ObjectRegistryInternal.h"

#include <Object/ContainerValueOps.h>
#include <Object/NetContainers.h>
#include <Object/NetDirtySink.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

// 복제 필드의 변경 표시다(Docs/Design/GameNetworking 6.4·6.16절). 슬롯 hot byte의 netWatched bit는
// 소유 스레드만 읽고 쓴다. 켠 수는 Stats가 읽으므로 잠금 안에서 바꾼다.
namespace rocks {

using namespace registry_detail;

NetDirtySink::~NetDirtySink() {
    if (registry_ != nullptr) {
        platform::Fatal("NetDirtySink destroyed while attached to an ObjectRegistry");
    }
}

Result<void> ObjectRegistry::SetNetDirtySink(const ObjectAccessContext& access,
                                             NetDirtySink* sink) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return valid;
    }

    if (sink == netDirtySink_) {
        return Result<void>::Success();
    }

    if (sink != nullptr && sink->registry_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (netWatched_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (netDirtySink_ != nullptr) {
        netDirtySink_->registry_ = nullptr;
    }

    netDirtySink_ = sink;
    if (sink != nullptr) {
        sink->registry_ = this;
    }

    return Result<void>::Success();
}

Result<void> ObjectRegistry::WatchNetDirty(const ObjectAccessContext& access,
                                           ObjectHandle object) noexcept {
    auto found = NotifySlot(access, object, true);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (netDirtySink_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    BindNetContainers(*found.Value());
    SetNetWatched(*found.Value(), true);
    return Result<void>::Success();
}

void ObjectRegistry::BindNetContainers(const Slot& slot) noexcept {
    const uint32 count = slot.type.NetFieldCount();
    for (uint32 number = 0; number < count; ++number) {
        const usize index = slot.type.NetFieldAt(number);
        const RuntimeFieldOps* ops = slot.type.FieldOps(index);
        if (ops == nullptr || ops->container == nullptr || ops->container->bind == nullptr) {
            continue;
        }

        // 등록이 복제 필드에 storage를 요구한다.
        ops->container->bind(
            const_cast<uint8*>(ops->storage(*slot.object).Data()),
            detail::NetFieldBinding{this, ObjectHandle{domain_, slot.index, slot.generation},
                                    slot.type.Schema().fields[index].id});
    }
}

void detail::NetContainerBase::MarkBoundField() const noexcept {
    binding_.registry->MarkNetWritten(binding_.object, binding_.field);
}

Result<void> ObjectRegistry::UnwatchNetDirty(const ObjectAccessContext& access,
                                             ObjectHandle object) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return valid;
    }

    // 파괴 요청됐거나 회수를 기다리는 객체도 받는다. 종료 중에도 된다.
    Slot* slot = FindSlot(object);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    SetNetWatched(*slot, false);
    return Result<void>::Success();
}

bool ObjectRegistry::IsNetDirtyWatched(ObjectHandle object) const noexcept {
    const Slot* slot = FindSlot(object);
    return slot != nullptr && slot->netWatched;
}

Result<void> ObjectRegistry::MarkNetDirty(const ObjectAccessContext& access, ObjectHandle object,
                                          Guid field) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return valid;
    }

    MarkNetWritten(object, field);
    return Result<void>::Success();
}

void ObjectRegistry::MarkNetWritten(ObjectHandle object, Guid field) noexcept {
    const Slot* slot = FindSlot(object);
    if (slot == nullptr || !slot->netWatched) {
        return;
    }

    // 회수로 넘어간 슬롯은 타입이 비어 있다.
    const uint32 number =
        slot->type.IsValid() ? slot->type.NetFieldIndex(field) : NetFieldIndexNone;
    if (number == NetFieldIndexNone) {
        return;
    }

    // 목록을 두 스레드가 함께 고치면 표시가 사라진다. 값만 놓치는 것보다 바로 멈추는 편이 낫다.
    if (platform::CurrentThreadId() != ownerThread_) {
        platform::Fatal("A replicated field was written outside its registry owner thread");
    }

    netDirtySink_->OnNetFieldDirty(object, number);
}

void ObjectRegistry::SetNetWatched(Slot& slot, bool on) noexcept {
    if (slot.netWatched == on) {
        return;
    }

    platform::LockGuard lock(gate_);
    slot.netWatched = on;
    if (on) {
        ++netWatched_;
    } else {
        --netWatched_;
    }
}

void ObjectRegistry::NetReclaimed(ReclaimWork& work) noexcept {
    // bit를 먼저 끈다. 소멸자 안의 쓰기가 표시를 세우지 않는다.
    SetNetWatched(*work.slot, false);
    netDirtySink_->OnNetObjectReclaimed(
        ObjectHandle{domain_, work.slot->index, work.slot->generation});
}

} // namespace rocks
