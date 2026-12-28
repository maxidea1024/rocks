#include "NetRpcHold.h"
#include "NetRpcOutboxTarget.h"
#include "NetRpcWire.h"

#include <Core/Move.h>
#include <NetBase/NetBitWriter.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerReplication.h>
#include <NetTransport/NetPacketWriter.h>

// 서버가 아직 보낼 수 없는 호출을 쥐는 부분이다(Docs/Design/GameNetworking 8.11절의 "쥐기").
namespace rocks::net {
namespace {

constexpr uint64 NsPerMs = 1'000'000;

} // namespace

// 쥔 호출 하나를 지금 어떻게 할지다.
enum class NetRpcOutbox::Verdict : uint8 {
    Wait,
    Send,
    Unregistered, // 대상이 이제 등록될 수 없다
    Expired,      // 대상을 기다리는 동안 낡았다
};

void NetRpcOutbox::SetHost(NetRpcOutboxHost* host) noexcept {
    replication_->RequireNotSending();
    if (host_ != host) {
        EndHeld(NetRpcDrop::WorldEnded);
        host_ = host;
        references_->SetHost(host);
    }
}

NetRpcSubmit NetRpcOutbox::Hold(const Target& target, ObjectHandle object, uint32 rpc,
                                NetRpcArguments&& values, NetRpcLiterals&& literals,
                                uint64 nowNs) noexcept {
    const NetRpcSchema& schema = target.type->Rpcs()[rpc];
    const bool reliable = schema.Net().reliable;
    // 보낼 수 없는 크기는 부른 자리에서 가린다. 기다리는 객체는 null로 잰다.
    uint8 encoded[NetGuaranteedContentBytes];
    NetBitWriter writer{Span<uint8>(encoded)};
    references_->Begin(stats_, literals);
    values.Write(writer, {.references = references_.Get()});
    if (writer.HasOverflowed() || writer.BitPosition() > NetStateRpcMaxArgumentBits) {
        return {.drop = NetRpcDrop::TooLarge};
    }

    const usize bytes = writer.View().Size();
    const NetRpcHold::Line* line = hold_->Find(target.root);
    const usize calls = line != nullptr ? line->calls.Size() : 0;
    const usize held = line != nullptr ? line->bytes : 0;
    // 준비된 대상의 것은 초기화가 끝나지 않은 부분의 호출 뒤에 섰을 때만 이만큼 쌓인다.
    if (calls >= (target.ready ? MaxStreamCalls : MaxHeldCalls) ||
        held + bytes > (target.ready ? MaxStreamBytes : MaxHeldBytes)) {
        if (target.ready && reliable) {
            FailReceivers(target, schema, NetRpcOutboxFailure::Overflow);
        }

        return {.drop = NetRpcDrop::TooEarly};
    }

    auto made = UniquePtr<NetHeldRpc>::TryMake(NetAllocator(), Move(values), Move(literals));
    if (made) {
        NetHeldRpc& call = *made.Value();
        call.object = object;
        call.type = target.type;
        call.number = rpc;
        call.calledNs = nowNs;
        call.bytes = bytes;
    }

    if (!made || !hold_->TryAdd(target.root, Move(made.Value()))) {
        if (target.ready && reliable) {
            FailReceivers(target, schema, NetRpcOutboxFailure::Memory);
        }

        return {.drop = NetRpcDrop::NoMemory};
    }

    if (target.ready && (calls + 1 >= MaxHeldCalls / 2 || held + bytes >= MaxHeldBytes / 2)) {
        DeliverHeld(target.root, nowNs, true);
        hold_->Trim();
    }

    ReportHeld();
    return {.held = true};
}

NetRpcOutbox::Verdict NetRpcOutbox::Judge(const NetHeldRpc& call, const Target& target,
                                          uint64 nowNs, bool release) const noexcept {
    if (target.drop != NetRpcDrop::None) {
        return Verdict::Unregistered;
    }

    const bool reliable = call.Schema().Net().reliable;
    const uint64 lifeNs = settings_.unreliableLifeMs * NsPerMs;
    const uint64 ageNs = nowNs - call.calledNs;
    if (!target.ready) {
        return !reliable && call.waited && ageNs >= lifeNs ? Verdict::Expired : Verdict::Wait;
    }

    const uint64 patienceNs = reliable ? MaxArgumentWaitMs * NsPerMs : lifeNs;
    return !release && ageNs < patienceNs && references_->MustWait(call.literals) ? Verdict::Wait
                                                                                  : Verdict::Send;
}

void NetRpcOutbox::DeliverHeld(ObjectHandle root, uint64 nowNs, bool release) noexcept {
    bool blocked = false;
    hold_->Sift(*hold_->Find(root), [&](NetHeldRpc& call) noexcept {
        const bool reliable = call.Schema().Net().reliable;
        const Target target = FindTarget(call.object, call.number);
        Verdict verdict = Judge(call, target, nowNs, release);
        if (verdict == Verdict::Send && reliable && blocked) {
            verdict = Verdict::Wait; // 신뢰 RPC는 부른 순서로 돈다
        }

        NetRpcSubmit result;
        switch (verdict) {
        case Verdict::Wait:
            blocked = blocked || reliable;
            call.waited = call.waited || !release;
            return false;
        case Verdict::Send:
            result.drop = MissingAudience(target, call.number);
            if (result.drop == NetRpcDrop::None) {
                result = Deliver(target, call.number, call.values, call.literals, call.calledNs);
            }

            break;
        case Verdict::Unregistered:
            result.drop = NetRpcDrop::NotRegistered;
            break;
        case Verdict::Expired:
            result.drop = NetRpcDrop::UnreliableExpired;
            break;
        }

        host_->OnHeldCall(call.object, call.Schema(), result);
        return true;
    });
}

void NetRpcOutbox::EndHeld(NetRpcDrop why) noexcept {
    if (!hold_ || hold_->Count() == 0) {
        return;
    }

    for (usize line = 0; line < hold_->Lines(); ++line) {
        hold_->Sift(hold_->At(line), [&](NetHeldRpc& call) noexcept {
            host_->OnHeldCall(call.object, call.Schema(), {.drop = why});
            return true;
        });
    }

    hold_->Trim();
    ReportHeld();
}

usize NetRpcOutbox::HeldCalls() const noexcept {
    return hold_->Count();
}

void NetRpcOutbox::ReportHeld() const noexcept {
    if (stats_ != nullptr) {
        stats_->Set(StatRpcHolding, static_cast<double>(hold_->Count()));
    }
}

} // namespace rocks::net
