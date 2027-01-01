#include "NetSendBacklog.h"

#include <Platform/Memory.h>

namespace rocks::net {

bool NetSendBacklog::TryPush(const NetSendDatagram& datagram) noexcept {
    if (count_ == Capacity) {
        return false;
    }

    platform::MemoryCopy(bytes_[count_], datagram.bytes.Data(), datagram.bytes.Size());
    datagrams_[count_].address = datagram.address;
    datagrams_[count_].bytes = Span<const uint8>(bytes_[count_], datagram.bytes.Size());
    ++count_;
    return true;
}

Result<uint32> NetSendBacklog::TrySend(NetSocket& socket, NetStatBlock& stats) noexcept {
    if (count_ == 0) {
        return Result<uint32>::Success(0);
    }

    auto sent = socket.TrySend(Span<const NetSendDatagram>(datagrams_, count_), stats);
    if (!sent || sent.Value() == 0) {
        return sent;
    }

    const uint32 left = count_ - sent.Value();
    for (uint32 index = 0; index < left; ++index) {
        const NetSendDatagram& from = datagrams_[index + sent.Value()];
        const usize byteCount = from.bytes.Size();
        platform::MemoryCopy(bytes_[index], from.bytes.Data(), byteCount);
        datagrams_[index].address = from.address;
        datagrams_[index].bytes = Span<const uint8>(bytes_[index], byteCount);
    }

    count_ = left;
    return sent;
}

} // namespace rocks::net
