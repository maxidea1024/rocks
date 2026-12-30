#pragma once

#include "NetRpcWait.h"
#include "NetRpcWire.h"
#include "NetStateWire.h"

#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetTypeSchema.h>
#include <NetTransport/NetSendLedger.h>

// NetRpcOutbox의 안쪽 자료다. NetRpcOutbox*.cpp만 쓴다.
namespace rocks::net {

// 호출 하나다. 받을 연결이 함께 쓰고 바뀌지 않는다.
struct NetRpcOutbox::Call {
    explicit Call(Allocator& allocator) noexcept : bits(allocator), targets(allocator) {
    }

    const NetRpcSchema& Schema() const noexcept {
        return type->Rpcs()[number];
    }

    StringView Name() const noexcept {
        return Schema().FullName();
    }

    SharedPtr<const NetTypeSchema> type;
    Array<uint8> bits; // 인자의 bit다
    // 신뢰 RPC의 인자가 번호로 가리키는 다른 객체다.
    Array<NetObjectReference> targets;
    // 레코드에 들어가지 않아 메시지로 간다.
    bool IsLarge() const noexcept {
        return length > NetStateRpcMaxArgumentBits;
    }

    uint32 length = 0;
    uint32 part = 0; // NetObjectReference::part
    uint8 number = 0;
    bool reliable = false;
    uint64 calledNs = 0;
};

struct NetRpcOutbox::Entry {
    bool IsLive() const noexcept {
        return static_cast<bool>(call);
    }

    bool IsLarge() const noexcept {
        return IsLive() && call->IsLarge();
    }

    SharedPtr<const Call> call; // null이면 빈 순번이다
    uint16 sequence = 0;
    bool waited = false; // 비신뢰 RPC가 송신 패스 하나를 지났다
    bool inFlight = false;
    bool sent = false; // 한 번이라도 실었다
    // 인자가 가리키는 객체를 더 기다리지 않는다. 신뢰 RPC만 본다.
    bool cleared = false;
};

// 회차는 복제의 기록에 있다(Record::stream).
struct NetRpcOutbox::Stream {
    explicit Stream(uint32 slot) noexcept
        : index(slot), reliable(NetAllocator()), unreliable(NetAllocator()) {
    }

    bool IsEmpty() const noexcept {
        return reliable.IsEmpty() && unreliable.IsEmpty();
    }

    // 창 안에 있고 가는 중이 아닌 것을 앞에서부터 본다. visit가 거짓을 내면 멈춘다.
    template <class Visit>
    void VisitReady(Visit&& visit) const noexcept {
        for (uint32 at = 0; at < reliable.Size(); ++at) {
            const auto ahead = static_cast<uint16>(reliable[at].sequence - reliable[0].sequence);
            if (ahead >= NetRpcWindow) {
                return; // 앞의 것이 확정돼야 간다
            }

            if (reliable[at].IsLive() && !reliable[at].cleared) {
                return; // 인자가 가리키는 객체를 기다린다. 뒤의 것도 순서를 지킨다
            }

            // 큰 것은 레코드에 싣지 않는다. 뒤의 것은 먼저 가도 받는 쪽이 붙잡는다.
            if (!reliable[at].inFlight && !reliable[at].IsLarge() && !visit(at)) {
                return;
            }
        }
    }

    // reliable[at] 바로 뒤의 순번이 먼저 확정됐는지다. 큰 것이 기다리는 동안 뒤의 작은 것이 앞서
    // 간다.
    bool HasPassed(usize at) const noexcept {
        const uint16 following = at + 1 < reliable.Size() ? reliable[at + 1].sequence : next;
        return following != static_cast<uint16>(reliable[at].sequence + 1);
    }

    bool IsReady() const noexcept {
        bool ready = !unreliable.IsEmpty();
        VisitReady([&](uint32) noexcept {
            ready = true;
            return false;
        });
        return ready;
    }

    uint32 index; // 복제의 자리다
    uint16 next = 0;
    // 확정되지 않은 것이다. 순번 순서다.
    Array<Entry> reliable;
    Array<Entry> unreliable; // 부른 순서다
    usize bytes = 0;         // reliable의 인자의 byte 수. 큰 것은 빼고 센다
    bool warned = false;     // 상한의 절반을 넘은 것을 알렸다
    bool listed = false;     // Peer::busy에 있다
    uint8 crowded = 0;       // 필드에 이어서 밀린 정도다(NoteCrowded)
    NetRpcHeadWatch watch{}; // 신뢰 RPC의 맨 앞이 막혔는지 본다
    bool waiting = false;    // cleared가 아닌 것이 있다
    bool sealed = false;     // 객체가 없어진다. 파괴 레코드가 나른다
    bool ended = false;      // 상대가 이 흐름을 더 받지 않는다. 다시 쓰면 풀린다
};

struct NetRpcOutbox::Peer {
    explicit Peer(uint32 connection) noexcept
        : number(connection), streams(NetAllocator()), busy(NetAllocator()),
          messages(NetAllocator()) {
    }

    // 도착을 기다리는 메시지 하나다.
    struct Message {
        uint32 sequence = 0;
        NetPacketItem item{};
    };

    uint32 number;
    // 기록이 있는 동안 남는다. 다음 순번을 잊으면 받는 쪽이 새것을 중복으로 본다.
    HashMap<uint32, UniquePtr<Stream>> streams;
    // 내용이 있을 수 있는 흐름이다. BeginPass가 이것만 훑는다.
    Array<Stream*> busy;
    Array<Message> messages;
    uint32 nextMessage = 0; // SendMessages가 이 번호의 객체부터 본다
    usize pendingBytes = 0;
    bool warned = false;
    bool silent = false; // 이 연결에서 아무것도 오지 않는다(SetSilent)
    NetRpcStallLimit stalls{};
    NetRpcOutboxFailure failure = NetRpcOutboxFailure::None;
};

} // namespace rocks::net
