#include "NetRpcHold.h"
#include "NetRpcOutboxTarget.h"
#include "NetRpcWire.h"

#include <Core/Move.h>
#include <NetBase/NetBitWriter.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetTime.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerReplication.h>
#include <NetTransport/NetPacketWriter.h>

// 서버가 아직 보낼 수 없는 호출을 쥐는 부분이다(Docs/Design/GameNetworking 8.11절의 "쥐기").
namespace rocks::net {
namespace {

// host가 없으면 버리기만 한다. 판정을 기다리는 것은 host가 없어도 쥔다.
void EndLine(NetRpcHold& hold, NetRpcHold::Line& line, NetRpcOutboxHost* host,
             NetRpcDrop why) noexcept {
    hold.Sift(line, [&](NetHeldRpc& call) noexcept {
        if (host != nullptr) {
            host->OnHeldCall(call.object, call.Schema(), {.drop = why});
        }

        return true;
    });
}

} // namespace

// 쥔 호출 하나를 지금 어떻게 할지다.
enum class NetRpcOutbox::Verdict : uint8 {
    Wait,
    Send,
    Unregistered, // 대상이 이제 등록될 수 없다
    Unfinished,   // 등록된 객체에 더하는 부분을 더 기다리지 않는다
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
                                const CallTime& called) noexcept {
    const NetRpcSchema& schema = target.type->Rpcs()[rpc];
    const bool reliable = schema.Net().reliable;
    // 보낼 수 없는 크기는 부른 자리에서 가린다. 기다리는 객체는 가장 긴 번호로 잰다.
    const auto buffer = TryTakeRpcBuffer(scratch_, settings_, reliable);
    if (!buffer) {
        if (target.captured && reliable) {
            FailReceivers(target, schema);
        }

        return {.drop = NetRpcDrop::NoMemory};
    }

    NetBitWriter writer{buffer.Value()};
    references_->Begin(stats_.Get(), literals);
    references_->SetMeasuring(true);
    values.Write(writer, {.references = references_.Get()});
    references_->SetMeasuring(false);
    const auto bits = static_cast<uint32>(writer.BitPosition());
    if (writer.HasOverflowed() ||
        !CanSendRpc(bits, NetStateRpcMaxArgumentBits, settings_, reliable)) {
        return {.drop = NetRpcDrop::TooLarge};
    }

    const bool large = bits > NetStateRpcMaxArgumentBits;
    const usize most = large ? MaxHeldLargeBytes : MaxHeldBytes;
    const usize bytes = writer.View().Size();
    const NetRpcHold::Line* line = hold_->Find(target.root);
    const usize calls = line != nullptr ? line->calls.Size() : 0;
    const usize held = line == nullptr ? 0 : large ? line->largeBytes : line->bytes;
    // 받을 연결이 정해진 객체의 줄은 아래에서 풀므로 더 쌓이지 않는다.
    if (!target.rooted && (calls >= MaxHeldCalls || held + bytes > most)) {
        return {.drop = NetRpcDrop::TooEarly};
    }

    if (!target.ready && !reliable) {
        // 신뢰 RPC의 자리를 차지하지 않는다. 줄을 일찍 풀게 하지도 않는다.
        usize unreliable = 0;
        for (usize at = 0; at < calls; ++at) {
            unreliable += line->calls[at]->Schema().Net().reliable ? 0 : 1;
        }

        if (unreliable >= MaxUnreliable) {
            return {.drop = NetRpcDrop::TooEarly};
        }
    }

    auto made = UniquePtr<NetHeldRpc>::TryMake(NetAllocator(), Move(values), Move(literals));
    if (made) {
        NetHeldRpc& call = *made.Value();
        call.object = object;
        call.type = target.type;
        call.number = rpc;
        call.calledNs = called.ns;
        call.calledAt = called.watched;
        call.bytes = bytes;
        call.large = large;
    }

    if (made && replication_->RpcLog().IsOn()) {
        NetHeldRpc& call = *made.Value();
        references_->Begin(stats_.Get(), call.literals);
        replication_->RpcLog().Write("held:", {.rpc = schema.FullName(),
                                               .object = target.reference,
                                               .handle = object,
                                               .arguments = &call.values,
                                               .references = references_.Get()});
    }

    if (!made || !hold_->TryAdd(target.root, Move(made.Value()))) {
        if (target.captured && reliable) {
            FailReceivers(target, schema);
        }

        return {.drop = NetRpcDrop::NoMemory};
    }

    // 큰 것이 넘치게 쌓이면 등록되지 않는 부분의 것까지 푼다. 두면 한꺼번에 흐름에 들어가 접속을
    // 닫는다.
    const bool halfStream =
        calls + 1 >= MaxStreamCalls / 2 || (large ? held != 0 && held + bytes > MaxHeldLargeBytes
                                                  : held + bytes >= MaxStreamBytes / 2);
    // 큰 것 하나만으로는 풀지 않는다.
    const bool halfBytes = held + bytes >= most / 2 && (!large || held != 0);
    if (target.rooted && (halfStream || calls + 1 >= MaxHeldCalls / 2 || halfBytes)) {
        WarnUnjudged(target.root, DeliverHeld(target.root, called.ns,
                                              halfStream ? Release::All : Release::Arguments));
        hold_->Trim();
    }

    ReportHeld();
    return {.held = true};
}

NetRpcOutbox::Verdict NetRpcOutbox::Judge(const NetHeldRpc& call, const Target& target,
                                          uint64 nowNs, Release release) const noexcept {
    if (target.drop != NetRpcDrop::None) {
        return Verdict::Unregistered;
    }

    const bool reliable = call.Schema().Net().reliable;
    const uint64 lifeNs = NetMsToNs(settings_.unreliableLifeMs);
    const uint64 ageNs = nowNs - call.calledNs;
    const bool isPatient = clock_.Now().NsSince(call.calledAt) < NetMsToNs(MaxArgumentWaitMs);
    const bool isLast = release == Release::All || !isPatient;
    // 판정을 더 기다리지 않으면 지금 받는 연결에 보낸다.
    if (!target.ready && !(target.captured && isLast)) {
        if (reliable && target.rooted && isLast) {
            return Verdict::Unfinished;
        }

        return !reliable && call.waited && ageNs >= lifeNs ? Verdict::Expired : Verdict::Wait;
    }

    const bool waits = reliable ? isPatient : ageNs < lifeNs;
    return release == Release::None && waits && references_->MustWait(call.literals)
               ? Verdict::Wait
               : Verdict::Send;
}

void NetRpcOutbox::ReleaseHeld(ObjectHandle object) noexcept {
    if (hold_->Find(object) != nullptr) {
        // 끝나는 객체는 판정받지 않는다. 받던 연결에 보내는 것이 맞다.
        (void)DeliverHeld(object, nowNs_, Release::All);
        hold_->Trim();
        ReportHeld();
    }
}

usize NetRpcOutbox::DeliverHeld(ObjectHandle root, uint64 nowNs, Release release) noexcept {
    bool blocked = false;
    usize unjudged = 0;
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
            call.waited = call.waited || release == Release::None;
            return false;
        case Verdict::Send:
            // 소유자에게만 가는 것은 판정이 받을 연결을 바꾸지 않는다.
            unjudged +=
                reliable && !target.ready && call.Schema().Net().target != RpcTarget::OwnerClient
                    ? 1
                    : 0;
            result.drop = MissingAudience(target, call.number);
            if (result.drop == NetRpcDrop::None) {
                result = Deliver(target, call.number, call.values, call.literals,
                                 {.ns = call.calledNs, .watched = call.calledAt});
            }

            break;
        case Verdict::Unregistered:
            result.drop = NetRpcDrop::NotRegistered;
            break;
        case Verdict::Unfinished:
            result.drop = NetRpcDrop::TooEarly;
            break;
        case Verdict::Expired:
            result.drop = NetRpcDrop::UnreliableExpired;
            break;
        }

        if (host_ != nullptr) {
            host_->OnHeldCall(call.object, call.Schema(), result);
        }

        return true;
    });
    return unjudged;
}

void NetRpcOutbox::EndHeld(NetRpcDrop why) noexcept {
    if (!hold_ || hold_->Count() == 0) {
        return;
    }

    for (usize line = 0; line < hold_->Lines(); ++line) {
        EndLine(*hold_, hold_->At(line), host_, why);
    }

    hold_->Trim();
    ReportHeld();
}

void NetRpcOutbox::DropHeld(ObjectHandle object, NetRpcDrop why) noexcept {
    if (NetRpcHold::Line* line = hold_->Find(object); line != nullptr) {
        EndLine(*hold_, *line, host_, why);
        hold_->Trim();
        ReportHeld();
    }
}

usize NetRpcOutbox::HeldCalls() const noexcept {
    return hold_->Count();
}

void NetRpcOutbox::ReportHeld() noexcept {
    if (stats_) {
        stats_->Set(StatRpcHolding, static_cast<double>(hold_->Count()));
    }
}

} // namespace rocks::net
