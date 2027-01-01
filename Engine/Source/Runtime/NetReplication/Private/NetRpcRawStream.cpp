#include <NetReplication/NetRpcRawStream.h>

#include "NetRpcArguments.h"
#include "NetRpcWire.h"

#include <Core/Move.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetTypeSchema.h>
#include <NetTransport/NetPacketWriter.h>

namespace rocks::net {

static_assert(NetRpcRawStream::MaxReliable < (uint32{1} << 16));
static_assert(NetRpcRawStream::MaxArgumentBytes * NetBitsPerByte <= NetRpcMaxArgumentBits);

namespace {

// 값을 담거나 쓸 때 NetReferenceCodec이 필요한 인자가 있는지다.
bool NeedsReferences(const NetSchema& arguments) noexcept {
    for (const NetValueNode& node : arguments.Nodes()) {
        switch (node.form) {
        case NetValueForm::Name:
        case NetValueForm::Object:
        case NetValueForm::Asset:
        case NetValueForm::Class:
        case NetValueForm::SoftObject:
            return true;
        default:
            break;
        }
    }

    return false;
}

} // namespace

void NetRpcRawStream::Open(NetRpcRawTarget target) noexcept {
    target_ = Move(target);
    target_.worldEpoch &= NetWorldEpochMask;
    next_ = 0;
    reliable_.Clear();
    unreliable_.Clear();
}

Result<void> NetRpcRawStream::TryCall(uint32 rpc, Span<const void* const> arguments) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const NetRpcSchema> rpcs = target_.type->Rpcs();
    if (rpc >= rpcs.Size() || rpcs[rpc].Net().target != RpcTarget::Server) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (NeedsReferences(*rpcs[rpc].arguments)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const bool isReliable = rpcs[rpc].Net().reliable;
    if (isReliable && reliable_.Size() == MaxReliable) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    NetRpcArguments values;
    StringView failed;
    if (auto taken = values.TryCapture(rpcs[rpc], arguments, {}, failed); !taken) {
        return taken;
    }

    Call call;
    NetBitWriter writer{Span<uint8>(call.bits)};
    values.Write(writer, {});
    if (writer.HasOverflowed()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    call.length = static_cast<uint32>(writer.BitPosition());
    call.number = static_cast<uint8>(rpc);
    if (isReliable) {
        call.sequence = next_;
        auto added = reliable_.TryPushBack(call);
        next_ += added ? 1 : 0;
        return added;
    }

    if (unreliable_.Size() == MaxUnreliable) {
        (void)unreliable_.TryRemoveAt(0);
    }

    return unreliable_.TryPushBack(call);
}

bool NetRpcRawStream::TryWrite(NetPacketWriter& packet, const Call& call,
                               bool isReliable) const noexcept {
    if (isReliable && packet.RemainingItems() == 0) {
        return false;
    }

    NetBitWriter& writer = packet.Bits();
    const NetBitMark mark = writer.Mark();
    WriteRpcItem(writer,
                 NetRpcItem{.object = target_.object,
                            .stream = target_.stream,
                            .reliable = isReliable,
                            .sequence = call.sequence,
                            .number = call.number,
                            .length = call.length},
                 target_.indexBits);
    WriteRpcBits(writer, Span<const uint8>(call.bits), call.length);
    // 끝을 알리는 1 bit가 남아야 한다.
    if (writer.HasOverflowed() || writer.RemainingBits() == 0) {
        writer.RollBack(mark);
        return false;
    }

    if (isReliable) {
        packet.Track(NetRpcItemOf(target_.object, call.sequence, target_.stream));
    }

    return true;
}

bool NetRpcRawStream::WriteFrames(NetPacketWriter& packet) noexcept {
    // 앞의 것이 확정되지 않은 채 보내는 수에는 상한이 있다.
    const auto isDue = [&](const Call& call) noexcept {
        return !call.isInFlight &&
               static_cast<uint16>(call.sequence - reliable_[0].sequence) < NetRpcWindow;
    };
    bool isAnyDue = !unreliable_.IsEmpty();
    for (Call& call : reliable_) {
        call.isWritten = false;
        isAnyDue = isAnyDue || isDue(call);
    }

    if (!isAnyDue) {
        return false;
    }

    WriteRpcHeader(packet.BeginFrame(NetFrameKind::Rpc), target_.worldEpoch, target_.indexBits);
    bool isFull = false;
    usize reliableCount = 0;
    for (usize index = 0; index < reliable_.Size() && !isFull; ++index) {
        Call& call = reliable_[index];
        if (isDue(call)) {
            call.isWritten = TryWrite(packet, call, true);
            reliableCount += call.isWritten ? 1 : 0;
            isFull = !call.isWritten;
        }
    }

    // 장부가 찼거나 자리가 조금 남았으면 작은 비신뢰 RPC는 들어갈 수 있다.
    usize unreliableCount = 0;
    while (unreliableCount < unreliable_.Size() &&
           TryWrite(packet, unreliable_[unreliableCount], false)) {
        ++unreliableCount;
    }

    isFull = isFull || unreliableCount < unreliable_.Size();
    if (reliableCount + unreliableCount == 0) {
        packet.CancelFrame();
        return isFull && packet.HasLedgerSpace();
    }

    packet.Bits().WriteBool(false);
    if (!packet.EndFrame()) {
        return packet.HasLedgerSpace();
    }

    for (Call& call : reliable_) {
        call.isInFlight = call.isInFlight || call.isWritten;
    }

    // 비신뢰는 잃어도 다시 보내지 않는다.
    (void)unreliable_.TryRemoveAt(0, unreliableCount);
    return isFull && packet.HasLedgerSpace();
}

void NetRpcRawStream::OnPacketFate(const NetPacketFate& fate) noexcept {
    for (const NetPacketItem& item : fate.items) {
        if (item.kind != NetRpcItemKind) {
            continue;
        }

        for (usize index = 0; index < reliable_.Size(); ++index) {
            Call& call = reliable_[index];
            const NetPacketItem mine = NetRpcItemOf(target_.object, call.sequence, target_.stream);
            if (mine.id != item.id || mine.first != item.first || mine.second != item.second) {
                continue;
            }

            call.isInFlight = false;
            if (fate.delivered) {
                (void)reliable_.TryRemoveAt(index);
            }

            break;
        }
    }
}

} // namespace rocks::net
