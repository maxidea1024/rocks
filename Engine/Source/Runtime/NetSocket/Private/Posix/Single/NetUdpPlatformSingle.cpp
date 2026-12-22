#include "NetUdpPlatform.h"

namespace rocks::net {

int ReceiveMessages(int descriptor, Span<msghdr> messages, Span<usize> sizes) noexcept {
    usize count = 0;
    while (count < messages.Size()) {
        const ssize_t received = recvmsg(descriptor, &messages[count], MSG_DONTWAIT);
        if (received < 0) {
            break;
        }

        sizes[count++] = static_cast<usize>(received);
    }

    return count == 0 ? -1 : static_cast<int>(count);
}

int SendMessages(int descriptor, Span<msghdr> messages) noexcept {
    usize count = 0;
    while (count < messages.Size() && sendmsg(descriptor, &messages[count], MSG_DONTWAIT) >= 0) {
        ++count;
    }

    return count == 0 ? -1 : static_cast<int>(count);
}

bool SupportsPortSharing() noexcept {
    return false; // Apple의 SO_REUSEPORT는 datagram을 소켓들에 나누지 않는다.
}

bool EnablePortSharing(int) noexcept {
    return false;
}

void EnableOverflowReports(int) noexcept {
}

bool ReadOverflowTotal(msghdr&, uint32&) noexcept {
    return false;
}

int UsableBufferBytes(int reported) noexcept {
    return reported;
}

bool DisableFragmentation(int descriptor, int family) noexcept {
    const int enabled = 1;
    const bool v4 = setsockopt(descriptor, IPPROTO_IP, IP_DONTFRAG, &enabled, sizeof(enabled)) == 0;
    const bool v6 = family == AF_INET6 && setsockopt(descriptor, IPPROTO_IPV6, IPV6_DONTFRAG,
                                                     &enabled, sizeof(enabled)) == 0;
    return v4 || v6;
}

} // namespace rocks::net
