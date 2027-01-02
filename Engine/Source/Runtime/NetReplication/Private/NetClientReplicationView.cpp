#include "NetClientReferences.h"
#include "NetClientWriteGuard.h"
#include "NetCompareReferences.h"
#include "NetFieldChange.h"
#include "NetRpcInbox.h"
#include "NetSumReferences.h"
#include "NetTimedFields.h"

#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>

// 보는 시각에 맞춰 쓰는 필드다(Docs/Design/GameNetworking 9.25절). 저장소는 늘 마지막에 받은
// 값이고, 객체에 쓸 앞의 값은 NetTimedFields에 있다.
namespace rocks::net {

void NetClientReplication::SetViewTick(uint32 tick) noexcept {
    const Working working(*this);
    viewTick_ = tick;
    if (timed_) {
        // 보는 시각이 없으면 마지막 값까지 쓴다.
        timed_->Advance(tick != 0 ? tick : NumericLimits<uint32>::Max(),
                        [this](uint32 owner, NetStateRef ref, uint32 field) noexcept {
                            MarkTimed(owner, ref, field);
                        });
    }
}

bool NetClientReplication::IsTimed(const Slot& slot, const Part& part,
                                   uint32 field) const noexcept {
    const NetSchema& schema = store_.Type(part.ref)->Schema();
    // 조종하는 객체의 Predicted 필드는 예측이 시작할 값이므로 늘 마지막 것이어야 한다.
    return viewTick_ != 0 && readServerTick_ > viewTick_ && schema.ViewTimeFields().Test(field) &&
           part.finished && !part.predicted &&
           !(slot.controlling && schema.PredictedFields().Test(field));
}

bool NetClientReplication::KeepUntilSeen(uint32 index, NetStateRef ref, uint32 field,
                                         NetComparedValue&& before) noexcept {
    if (!timed_) {
        auto made = UniquePtr<NetTimedFields>::TryMake(NetAllocator());
        if (!made) {
            return false;
        }

        timed_ = Move(made.Value());
    }

    const auto kept = timed_->Keep(ref, field, index, readServerTick_, Move(before));
    if (kept == NetTimedFields::Kept::Skipped) {
        MarkTimed(index, ref, field);
    }

    return kept != NetTimedFields::Kept::No;
}

bool NetClientReplication::FinishTimed(uint32 index, const Slot& slot) noexcept {
    bool any = false;
    for (const Part& part : slot.parts) {
        if (timed_ && part.ref.IsValid()) {
            any |= timed_->Finish(
                part.ref, [&](uint32 field) noexcept { MarkTimed(index, part.ref, field); });
        }
    }

    return any;
}

void NetClientReplication::MarkTimed(uint32 index, NetStateRef ref, uint32 field) noexcept {
    store_.MarkDirty(ref, NetTypeSchema::FieldRange{.first = field, .count = 1});
    Enqueue(index, *FindSlot(index));
}

void NetClientReplication::ForgetWrites(NetStateRef ref) noexcept {
    uses_.RemoveState(ref);
    if (timed_) {
        timed_->RemoveState(ref);
    }
}

} // namespace rocks::net
