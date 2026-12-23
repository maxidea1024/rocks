#include "NetHeldPacket.h"

namespace rocks::net {

NetHeldPacket* NetHeldPacketPool::Take(const NetAddress& address,
                                       Span<const uint8> bytes) noexcept {
    if (free_ == nullptr) {
        auto created =
            UniquePtr<NetHeldPacket>::TryMake(packets_.GetAllocator(), packets_.GetAllocator());
        if (!created) {
            return nullptr;
        }

        NetHeldPacket* packet = created.Value().Get();
        if (!packets_.TryPushBack(Move(created.Value()))) {
            return nullptr;
        }

        Return(*packet);
    }

    NetHeldPacket* packet = free_;
    packet->bytes.Reset();
    if (!packet->bytes.TryAppend(bytes)) {
        return nullptr;
    }

    free_ = packet->next;
    packet->next = nullptr;
    packet->address = address;
    return packet;
}

} // namespace rocks::net
