#include "NetReplicationLog.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerReplication.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Platform/PlatformMath.h>

#include "NetStateTextParts.h"

// 사용자 필터의 판정과 우선순위다(Docs/Design/GameNetworking 7.25–7.27절). 연결마다 필터의 답을
// allowed에 적고, 답이 바뀐 것을 NetInterest의 표시에 켠다. 들이고 내보내는 일은 거리의 판정과 함께
// JudgePass가 한다.
namespace rocks::net {

namespace net_filters_detail {

constexpr uint32 WordBits = 64;

bool Has(const Array<uint64>& bits, uint32 index) noexcept {
    return (bits[index / WordBits] >> (index % WordBits) & 1) != 0;
}

void Put(Array<uint64>& bits, uint32 index, bool on) noexcept {
    const uint64 bit = uint64{1} << (index % WordBits);
    uint64& word = bits[index / WordBits];
    word = on ? word | bit : word & ~bit;
}

} // namespace net_filters_detail

bool NetServerReplication::IsAllowed(const Connection& connection, uint32 index) noexcept {
    return net_filters_detail::Has(connection.allowed, index);
}

void NetServerReplication::PutAllowed(Connection& connection, uint32 index,
                                      bool isAllowed) noexcept {
    net_filters_detail::Put(connection.allowed, index, isAllowed);
}

void NetServerReplication::PutCustom(uint32 index, bool isCustom) noexcept {
    net_filters_detail::Put(customs_, index, isCustom);
}

template <typename Fn>
void NetServerReplication::VisitCustoms(Fn&& fn) const noexcept {
    for (usize word = 0; word < customs_.Size(); ++word) {
        for (uint64 bits = customs_[word]; bits != 0; bits &= bits - 1) {
            fn(static_cast<uint32>(word * net_filters_detail::WordBits) +
               platform::PlatformMath::CountTrailingZeros64(bits));
        }
    }
}

Result<void> NetServerReplication::AddFilter(Name name, const NetFilter& filter) noexcept {
    RequireNotSending();
    const auto number = filters_.TryAdd(name, filter);
    if (!number) {
        return Result<void>::Failure(number.Error());
    }

    AskUsersOf(number.Value());
    return Result<void>::Success();
}

void NetServerReplication::RemoveFilter(Name name) noexcept {
    RequireNotSending();
    if (const uint32 number = filters_.Remove(name); number != 0) {
        AskUsersOf(number);
    }
}

void NetServerReplication::AskUsersOf(uint32 custom) noexcept {
    VisitCustoms([&](uint32 index) noexcept {
        if (slots_[index].custom == custom) {
            slots_[index].isFilterNew = true;
            AskAgain(index);
        }
    });
}

void NetServerReplication::SetFilterData(uint32 connection, uint32 data) noexcept {
    RequireNotSending();
    if (Connection* target = ConnectionOf(connection); target != nullptr) {
        target->filterData = data;
        target->asksFilters = true;
        isCustomStale_ = true;
    }
}

Result<void> NetServerReplication::SetObjectFilterData(NetObjectId id, uint32 data) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool isChanged = slot->customData != data;
    slot->customData = data;
    if (isChanged) {
        NoteAudience(id.Index());
    }

    if (slot->filter != NetObjectFilter::Custom) {
        return Result<void>::Success();
    }

    if (isChanged) {
        FollowCustom(id.Index(), false, id);
    } else {
        AskAgain(id.Index());
        if (CanBorrow(*slot)) {
            AskAgain(slot->judgeAs.Index()); // 답은 그것이 받는다
        }
    }

    return Result<void>::Success();
}

void NetServerReplication::NotePlace(NetObjectId id, const Vec3d* place, bool isTeleport) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr || slot->filter != NetObjectFilter::Custom) {
        return;
    }

    const uint32 index = id.Index();
    const bool hadPlace = interest_.HasPlace(index);
    if (place != nullptr) {
        interest_.SetPlace(index, *place, isTeleport);
    } else {
        interest_.ClearPlace(index);
    }

    if (slot->awaitsPlace || isTeleport || hadPlace != interest_.HasPlace(index)) {
        slot->awaitsPlace = false;
        AskAgain(index);
    }
}

bool NetServerReplication::FollowJudgement(NetObjectId id, NetObjectId above) noexcept {
    RequireNotSending();
    const NetObjectId judge = JudgeUnder(id, above);
    if (judge == JudgeOf(id)) {
        return false;
    }

    SetJudge(id.Index(), judge);
    return true;
}

NetObjectId NetServerReplication::JudgeUnder(NetObjectId id, NetObjectId above) const noexcept {
    if (FilterOf(id) != NetObjectFilter::Custom) {
        return NetObjectId{};
    }

    if (!IsRegistered(above) || IsCompanion(above)) {
        return id;
    }

    const Slot& slot = slots_[id.Index()];
    const Slot& outer = slots_[above.Index()];
    const bool isAlike = outer.filter == NetObjectFilter::Custom && outer.custom == slot.custom &&
                         outer.customData == slot.customData;
    return isAlike ? outer.judgeAs : id;
}

NetObjectId NetServerReplication::JudgeOf(NetObjectId id) const noexcept {
    return FilterOf(id) == NetObjectFilter::Custom ? slots_[id.Index()].judgeAs : NetObjectId{};
}

void NetServerReplication::FillFilter(uint32 index, NetObjectId id) noexcept {
    Slot& slot = slots_[index];
    const bool isCustom = slot.filter == NetObjectFilter::Custom;
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection) {
            PutAllowed(*connection, index, false);
        }
    }

    PutCustom(index, isCustom);
    slot.judgeAs = id;
    slot.asksFilter = isCustom;
    slot.isFilterNew = false; // 받던 연결이 없다
    slot.awaitsPlace = isCustom;
}

void NetServerReplication::AskAgain(uint32 index) noexcept {
    slots_[index].asksFilter = true;
    interest_.Rejudge(index);
}

void NetServerReplication::SetJudge(uint32 index, NetObjectId judge) noexcept {
    Slot& slot = slots_[index];
    // 빌려 쓰는 동안에는 자리를 읽지 않으므로 낡았다.
    const bool wasBorrowing = slot.judgeAs.Index() != index;
    slot.awaitsPlace = judge.Index() == index && (slot.awaitsPlace || wasBorrowing);
    slot.judgeAs = judge;
    NoteAudience(index);
    AskAgain(index);
}

void NetServerReplication::FollowCustom(uint32 index, bool isNew, NetObjectId judge) noexcept {
    Slot& slot = slots_[index];
    if (slot.filter != NetObjectFilter::Custom) {
        slot.judgeAs = judge;
        slot.asksFilter = false;
        slot.isFilterNew = false;
        slot.awaitsPlace = false;
        interest_.SetHeld(index, false);
        return;
    }

    if (isNew) {
        // 받던 연결은 allowed에 남아 있다. 떠나는 중이던 것은 앞의 필터가 정한 것이다.
        slot.isFilterNew = true;
        for (uint32 number = 1; number <= connections_.Size(); ++number) {
            if (connections_[number - 1]) {
                interest_.SetLeaving(number, index, false);
            }
        }
    }

    SetJudge(index, judge);
}

bool NetServerReplication::CanBorrow(const Slot& slot) const noexcept {
    if (!IsRegistered(slot.judgeAs)) {
        return false;
    }

    const Slot& judge = slots_[slot.judgeAs.Index()];
    // Custom이 아닌 것의 custom은 0이다.
    return judge.judgeAs == slot.judgeAs && judge.custom == slot.custom &&
           judge.customData == slot.customData;
}

bool NetServerReplication::IsJudged(uint32 index) const noexcept {
    const Slot& slot = slots_[index];
    if (!interest_.IsJudged(index) || slot.filter != NetObjectFilter::Custom) {
        return interest_.IsJudged(index);
    }

    return !isCustomStale_ && (!CanBorrow(slot) || interest_.IsJudged(slot.judgeAs.Index()));
}

NetFilterConnection
NetServerReplication::FilterConnectionOf(const Connection& connection) const noexcept {
    return NetFilterConnection{.connectionId = LogNumberOf(connection.number),
                               .filterData = connection.filterData,
                               .views = interest_.ViewsOf(connection.number)};
}

NetFilterObject NetServerReplication::FilterObjectOf(uint32 index) const noexcept {
    const Slot& slot = slots_[index];
    NetFilterObject object{.actor = slot.parts[0].object, .filterData = slot.customData};
    // 자기 자리는 낡았을 수 있다. 판정이 쓰는 자리를 준다.
    uint32 placed = 0;
    if (slot.filter == NetObjectFilter::Spatial) {
        placed = interest_.RootOf(index);
    } else if (slot.filter == NetObjectFilter::Custom) {
        placed = CanBorrow(slot) ? slot.judgeAs.Index() : index;
    }

    if (placed != 0 && interest_.HasPlace(placed)) {
        object.hasPlace = true;
        object.place = interest_.PlaceOf(placed);
    }

    return object;
}

bool NetServerReplication::StartFilters() noexcept {
    ++filterPass_;
    bool hasCustoms = false;
    VisitCustoms([&](uint32 index) noexcept {
        hasCustoms = true;
        const Slot& slot = slots_[index];
        if (slot.judgeAs.Index() != index) {
            return;
        }

        if (filters_.At(slot.custom).filter == nullptr) {
            CloseFilter(index);
        } else {
            // 자리를 모르는 채 물으면, 자리로 거르는 필터가 감춘 것을 내보낸다.
            interest_.SetHeld(index, slot.awaitsPlace);
        }
    });

    // 빌려주는 것이 묻는지를 모두 정한 뒤다.
    VisitCustoms([&](uint32 index) noexcept {
        const Slot& slot = slots_[index];
        if (slot.judgeAs.Index() == index) {
            return;
        }

        if (filters_.At(slot.custom).filter == nullptr) {
            CloseFilter(index);
        } else {
            // 빌릴 것이 바뀌었는데 아직 다시 구하지 못했으면 받던 연결을 그대로 두고 기다린다.
            interest_.SetHeld(index, !CanBorrow(slot) || interest_.IsHeld(slot.judgeAs.Index()));
        }
    });
    return hasCustoms;
}

void NetServerReplication::FollowFilters(Connection& connection, uint32 worker,
                                         uint64 nowMs) const noexcept {
    NetJobRunner::RequireWorker(
        worker, "NetServerReplication::FollowFilters was given the number of another worker");
    AskFilters(connection, worker, nowMs);
    BorrowAnswers(connection);
}

void NetServerReplication::FinishFilters() noexcept {
    VisitCustoms([&](uint32 index) noexcept {
        Slot& slot = slots_[index];
        // 기다리는 동안에는 새 필터의 답을 아직 듣지 못했다.
        const bool isHeld = interest_.IsHeld(index);
        slot.isFilterNew = slot.isFilterNew && isHeld;
        if (slot.judgeAs.Index() == index) {
            slot.asksFilter = slot.asksFilter && isHeld;
        }
    });
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection) {
            connection->asksFilters = false;
        }
    }

    filters_.FinishPass(filterPass_);
    isCustomStale_ = false;
}

void NetServerReplication::AskFilters(Connection& connection, uint32 worker,
                                      uint64 nowMs) const noexcept {
    const uint32 number = connection.number;
    const bool asksAll =
        connection.asksFilters || !interest_.HasJudged(number) || interest_.HasJumped(number);
    const bool isTimed = NetFilterSet::IsTimed(filterPass_, number);
    // 재는 동안 이어서 물은 필터 하나와 그 수다. 필터가 바뀌거나 묻지 않는 객체를 만날 때만 시계를
    // 읽는다. 묻지 않고 지나는 시간은 필터의 것이 아니다.
    uint32 timed = 0;
    uint32 timedAsked = 0;
    uint64 startNs = 0;
    const auto stopTimer = [&]() noexcept {
        if (timedAsked != 0) {
            NetFilterSet::Tally& tally = filters_.TallyOf(worker, timed);
            tally.timedAsked += timedAsked;
            tally.timedNs += platform::MonotonicNanoseconds() - startNs;
            timedAsked = 0;
        }
    };

    VisitCustoms([&](uint32 index) noexcept {
        const Slot& slot = slots_[index];
        const NetFilterSet::Entry& entry = filters_.At(slot.custom);
        if (slot.judgeAs.Index() != index || entry.filter == nullptr || interest_.IsHeld(index) ||
            HasFailed(number)) {
            stopTimer();
            return;
        }

        const bool isDue = asksAll || slot.asksFilter || interest_.HasLeft(number, index, nowMs) ||
                           SlicePassesLeft(filterPass_, number, index, entry.slicePasses) == 0;
        if (!isDue) {
            stopTimer();
            return;
        }

        if (isTimed) {
            if (timed != slot.custom) {
                stopTimer();
                timed = slot.custom;
            }

            if (timedAsked++ == 0) {
                startNs = platform::MonotonicNanoseconds();
            }
        }

        ++filters_.TallyOf(worker, slot.custom).asked;
        const bool hasDelay =
            entry.usesLeaveDelay && !slot.isFilterNew && interest_.LeaveDelayMs() != 0;
        TakeAnswer(connection, index,
                   entry.filter->Allows(FilterConnectionOf(connection), FilterObjectOf(index)),
                   hasDelay, nowMs);
    });
    stopTimer();
}

void NetServerReplication::TakeAnswer(Connection& connection, uint32 index, bool allows,
                                      bool hasDelay, uint64 nowMs) const noexcept {
    const uint32 number = connection.number;
    const bool wasAllowed = IsAllowed(connection, index);
    const bool wasLeaving = interest_.IsLeaving(number, index);
    if (allows) {
        if (wasLeaving) {
            interest_.SetLeaving(number, index, false);
        }

        if (!wasAllowed) {
            SetAllowed(connection, index, true);
        }

        return;
    }

    if (!wasAllowed) {
        return;
    }

    if (hasDelay && !wasLeaving) {
        interest_.SetLeaving(number, index, true, nowMs);
    } else if (!hasDelay || interest_.HasLeft(number, index, nowMs)) {
        interest_.SetLeaving(number, index, false);
        SetAllowed(connection, index, false);
    }
}

void NetServerReplication::SetAllowed(Connection& connection, uint32 index,
                                      bool isAllowed) const noexcept {
    PutAllowed(connection, index, isAllowed);
    interest_.Mark(connection.number, index);
    if (isAllowed) {
        interest_.NoteOpened(connection.number, index); // 의존한 것이 같은 패스에 간다
    } else {
        connection.checksRequired =
            connection.checksRequired || IsRequired(slots_[index], connection, index);
    }
}

void NetServerReplication::BorrowAnswers(Connection& connection) const noexcept {
    const uint32 number = connection.number;
    VisitCustoms([&](uint32 index) noexcept {
        const Slot& slot = slots_[index];
        const uint32 judge = slot.judgeAs.Index();
        if (judge == index || filters_.At(slot.custom).filter == nullptr) {
            return;
        }

        if (!CanBorrow(slot)) {
            interest_.SetLeaving(number, index, false);
            return;
        }

        if (interest_.IsHeld(judge)) {
            return;
        }

        const bool isAllowed = IsAllowed(connection, judge);
        interest_.CopyLeaving(number, judge, index);
        if (isAllowed != IsAllowed(connection, index)) {
            SetAllowed(connection, index, isAllowed);
        }
    });
}

Result<void> NetServerReplication::TryReserveJudges(uint32 workers) noexcept {
    if (auto reserved = interest_.TryReserveJudges(workers); !reserved) {
        return reserved;
    }

    return filters_.TryReserveWorkers(workers);
}

void NetServerReplication::CloseFilter(uint32 index) noexcept {
    Slot& slot = slots_[index];
    interest_.SetHeld(index, false);
    slot.asksFilter = false;
    slot.isFilterNew = false;
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        Connection* connection = ConnectionOf(number);
        if (connection != nullptr && IsAllowed(*connection, index)) {
            interest_.SetLeaving(number, index, false);
            SetAllowed(*connection, index, false);
        }
    }

    // 0은 이름을 적을 메모리가 없던 것이고 부른 쪽이 안다.
    if (slot.custom == 0 || filters_.At(slot.custom).isTold) {
        return;
    }

    filters_.SetTold(slot.custom);
    StringBuilder<> name(NetAllocator());
    AppendFilterName(name, *registry_, filters_.At(slot.custom).name);
    Log::Error(LogNetRepl,
               "No filter is registered as {Filter}, which object {Index} of {Type} uses. Objects "
               "that use it are only sent to the connection that owns them",
               name.View(), index, table_->At(slot.parts[0].schema)->Schema().Name());
}

void NetServerReplication::SetPrioritizer(const NetPrioritizer* prioritizer) noexcept {
    RequireNotSending();
    isWeightTold_ = isWeightTold_ && prioritizer == prioritizer_;
    prioritizer_ = prioritizer;
}

double NetServerReplication::Weigh(Connection& connection, uint32 index,
                                   const NetPriorityObject& of) const noexcept {
    const double weight = prioritizer_->Weigh(FilterConnectionOf(connection), of);
    if (math::IsFinite(weight)) {
        return weight;
    }

    // 함께 도는 다른 연결도 같은 것을 볼 수 있다. 알리는 것은 TakeNotes가 연결 순으로 한다.
    if (connection.oddWeight == 0) {
        connection.oddWeight = index;
        connection.oddWeightSchema = slots_[index].parts[0].schema;
    }

    return of.engineWeight;
}

void AppendFilterName(StringBuilderBase& out, ObjectRegistry& registry, Name name) noexcept {
    const auto lease = registry.Names()->Acquire(name);
    AppendQuoted(out, lease ? lease.Value().View() : StringView{});
}

} // namespace rocks::net
