#include <NetTransport/NetFrameReader.h>

#include "NetWire.h"

namespace rocks::net {

bool NetFrameReader::ReadPadding() noexcept {
    while (reader_.RemainingBits() != 0) {
        if (reader_.ReadBits(NetBitsPerByte) != 0) {
            reader_.MarkFailed();
        }
    }

    return false;
}

bool NetFrameReader::Next(NetFrameView& frame) noexcept {
    if (reader_.RemainingBits() == 0) {
        return false;
    }

    frame = NetFrameView{};
    const usize start = reader_.BitPosition();
    const uint8 kind = static_cast<uint8>(reader_.ReadBits(NetFrameKindBits));
    frame.kind = static_cast<NetFrameKind>(kind);
    frame.byteOffset = static_cast<uint32>(start / NetBitsPerByte);
    if (kind >= NetFrameKindCount) {
        unknownKind_ = true;
        reader_.MarkFailed();
        return false;
    }

    switch (frame.kind) {
    case NetFrameKind::Padding:
        return ReadPadding();
    case NetFrameKind::Ack:
        frame.ack = NetAckFrame::Read(reader_);
        break;
    case NetFrameKind::Open:
        frame.receiverIndex = static_cast<uint32>(reader_.ReadBits(NetReceiverIndexBits));
        frame.protocolVersion = static_cast<uint32>(reader_.ReadBits(NetProtocolVersionBits));
        break;
    case NetFrameKind::Close:
        frame.closeReason = static_cast<uint8>(reader_.ReadBits(NetCloseReasonBits));
        frame.closeText =
            reader_.TakeBytes(static_cast<usize>(reader_.ReadBits(NetCloseTextLengthBits)));
        break;
    case NetFrameKind::Ping:
    case NetFrameKind::Pong:
        frame.nonce = reader_.ReadBits(NetPingNonceBits);
        break;
    default:
        frame.content = reader_.TakeBytes(static_cast<usize>(reader_.ReadBits(NetFrameLengthBits)));
        break;
    }

    if (reader_.HasFailed()) {
        return false;
    }

    frame.byteCount = static_cast<uint32>((reader_.BitPosition() - start) / NetBitsPerByte);
    return true;
}

} // namespace rocks::net
