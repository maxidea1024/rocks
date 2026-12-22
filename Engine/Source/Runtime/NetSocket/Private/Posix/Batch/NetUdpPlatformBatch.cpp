#include <Platform/Memory.h>

#include "NetUdpPlatform.h"

namespace rocks::net {
namespace {

constexpr usize SystemBatchCount = 64;

} // namespace

int ReceiveMessages(int descriptor, Span<msghdr> messages, Span<usize> sizes) noexcept {
    mmsghdr batch[SystemBatchCount] = {};
    const usize count = messages.Size() < SystemBatchCount ? messages.Size() : SystemBatchCount;
    for (usize index = 0; index < count; ++index) {
        batch[index].msg_hdr = messages[index];
    }

    const int received =
        recvmmsg(descriptor, batch, static_cast<unsigned int>(count), MSG_DONTWAIT, nullptr);
    for (int index = 0; index < received; ++index) {
        const usize slot = static_cast<usize>(index);
        messages[slot] = batch[slot].msg_hdr;
        sizes[slot] = batch[slot].msg_len;
    }

    return received;
}

int SendMessages(int descriptor, Span<msghdr> messages) noexcept {
    mmsghdr batch[SystemBatchCount] = {};
    const usize count = messages.Size() < SystemBatchCount ? messages.Size() : SystemBatchCount;
    for (usize index = 0; index < count; ++index) {
        batch[index].msg_hdr = messages[index];
    }

    return sendmmsg(descriptor, batch, static_cast<unsigned int>(count), MSG_DONTWAIT);
}

bool SupportsPortSharing() noexcept {
    return true;
}

bool EnablePortSharing(int descriptor) noexcept {
    const int enabled = 1;
    return setsockopt(descriptor, SOL_SOCKET, SO_REUSEPORT, &enabled, sizeof(enabled)) == 0;
}

void EnableOverflowReports(int descriptor) noexcept {
    const int enabled = 1;
    (void)setsockopt(descriptor, SOL_SOCKET, SO_RXQ_OVFL, &enabled, sizeof(enabled));
}

bool ReadOverflowTotal(msghdr& message, uint32& total) noexcept {
    for (cmsghdr* control = CMSG_FIRSTHDR(&message); control != nullptr;
         control = CMSG_NXTHDR(&message, control)) {
        if (control->cmsg_level == SOL_SOCKET && control->cmsg_type == SO_RXQ_OVFL) {
            platform::MemoryCopy(&total, CMSG_DATA(control), sizeof(total));
            return true;
        }
    }

    return false;
}

int UsableBufferBytes(int reported) noexcept {
    return reported / 2; // kernel이 관리 자료 몫으로 요청의 두 배를 잡고 그 값을 알려 준다.
}

bool DisableFragmentation(int descriptor, int family) noexcept {
    // PROBE는 DF를 켜되 kernel이 기억한 경로 MTU로 송신을 막지 않는다.
    const int v4Mode = IP_PMTUDISC_PROBE;
    const bool v4 =
        setsockopt(descriptor, IPPROTO_IP, IP_MTU_DISCOVER, &v4Mode, sizeof(v4Mode)) == 0;
    const int v6Mode = IPV6_PMTUDISC_PROBE;
    const bool v6 = family == AF_INET6 && setsockopt(descriptor, IPPROTO_IPV6, IPV6_MTU_DISCOVER,
                                                     &v6Mode, sizeof(v6Mode)) == 0;
    return v4 || v6;
}

} // namespace rocks::net
