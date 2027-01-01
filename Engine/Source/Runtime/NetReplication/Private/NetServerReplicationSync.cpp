#include "NetStateTextParts.h"

#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Text/StringBuilder.h>
#include <NetReplication/NetServerReplication.h>
#include <Platform/PlatformMath.h>

// 연결의 초기 집합이다(Docs/Design/GameNetworking 6.68절). 찍은 레코드가 모두 끝나면 상대가 처음
// 상태를 받은 것이다. 레코드의 상태를 바꾸는 곳은 NetServerReplication.cpp와
// NetServerReplicationSend.cpp에 있다.
namespace rocks::net {

bool NetServerReplication::NeedsInitial(const Record& record, const Slot& slot) noexcept {
    if (record.paused || record.blocked) {
        return false;
    }

    switch (record.state) {
    case NetRecordState::Creating:
        return true;
    case NetRecordState::Present:
        // 저장된 그대로인 것에는 갈 것이 없다. 순번으로 보지 않는다. 처음 상태를 아직 담지 못한
        // 것도 순번이 0이다.
        return record.acked == 0 && !slot.untouched;
    case NetRecordState::Binding:
        // 번호가 도착하면 OpenBinding이 다시 가린다. 끝난 것은 번호와 함께 알렸다.
        return record.end == NotEnded;
    case NetRecordState::None:
    case NetRecordState::Paused:
    case NetRecordState::Destroying:
        break;
    }

    return false;
}

void NetServerReplication::EndInitial(Connection& connection, Record& record) noexcept {
    if (record.initial) {
        record.initial = false;
        --connection.initial.remaining;
    }
}

void NetServerReplication::BeginInitialSync(uint32 connection) noexcept {
    RequireNotSending();
    Connection* target = ConnectionOf(connection);
    if (target == nullptr) {
        return;
    }

    target->initial = NetInitialSync{};
    for (usize word = 0; word < target->known.Size(); ++word) {
        for (uint64 bits = target->known[word]; bits != 0; bits &= bits - 1) {
            const uint32 index = static_cast<uint32>(word * WordBits) +
                                 platform::PlatformMath::CountTrailingZeros64(bits);
            Record& record = RecordOf(*target, index);
            record.initial = NeedsInitial(record, slots_[index]);
            target->initial.objects += record.initial ? 1 : 0;
        }
    }

    target->initial.remaining = target->initial.objects;
}

NetInitialSync NetServerReplication::InitialSyncOf(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    RequireReadable(target);
    if (target == nullptr) {
        return {};
    }

#if ROCKS_BUILD_DEBUG
    // 어긋나면 접속이 끝나지 않거나 너무 일찍 끝난다. 끌 곳을 빠뜨린 자리에서 바로 멈추게 한다.
    uint32 remaining = 0;
    for (uint32 index = 1; index < slots_.Size(); ++index) {
        const Record* record = FindRecord(*target, index);
        if (record != nullptr && record->initial) {
            ++remaining;
            ROCKS_ASSERT(NeedsInitial(*record, slots_[index]));
        }
    }

    ROCKS_ASSERT(remaining == target->initial.remaining);
#endif
    NetInitialSync sync = target->initial;
    for (uint32 index = 1; target->blocked != 0 && index < slots_.Size(); ++index) {
        const Record* record = FindRecord(*target, index);
        // 한 번이라도 받은 것은 상대에게 있다. 그 뒤의 변경만 가지 못한다.
        sync.blocked += record != nullptr && record->blocked && record->acked == 0;
    }

    return sync;
}

bool NetServerReplication::HasOrAwaits(uint32 connection, NetObjectId id) const noexcept {
    const Connection* target = ConnectionOf(connection);
    if (target == nullptr || !IsRegistered(id)) {
        return false;
    }

    const Record* record = FindRecord(*target, id.Index());
    if (record == nullptr || record->paused || (record->blocked && record->acked == 0)) {
        return false;
    }

    return record->state == NetRecordState::Creating || record->state == NetRecordState::Present ||
           record->state == NetRecordState::Binding;
}

Result<void> NetServerReplication::DescribeInitialSync(uint32 connection,
                                                       StringBuilderBase& out) const noexcept {
    if (IsSending()) {
        return out.TryAppend(NetJudgingText);
    }

    constexpr uint32 MaxTypes = 3;
    struct Counted {
        uint32 schema = 0;
        uint32 objects = 0;
    };
    Counted types[MaxTypes];
    uint32 known = 0;
    uint32 others = 0;
    const Connection* target = ConnectionOf(connection);
    for (uint32 index = 1; target != nullptr && index < slots_.Size(); ++index) {
        const Record* record = FindRecord(*target, index);
        if (record == nullptr || !record->initial || slots_[index].parts.IsEmpty()) {
            continue;
        }

        const uint32 schema = slots_[index].parts[0].schema;
        uint32 at = 0;
        while (at < known && types[at].schema != schema) {
            ++at;
        }

        if (at == MaxTypes) {
            ++others;
            continue;
        }

        known = at == known ? known + 1 : known;
        types[at].schema = schema;
        ++types[at].objects;
    }

    for (uint32 at = 0; at < known; ++at) {
        out.AppendFormat("{}{} {}", StringView(at == 0 ? "" : ", "), types[at].objects,
                         table_->At(types[at].schema)->Schema().Name());
    }

    if (others != 0) {
        out.AppendFormat(", {} others", others);
    }

    return out.Status();
}

} // namespace rocks::net
