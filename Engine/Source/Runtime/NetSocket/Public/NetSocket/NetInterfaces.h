#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetBase/NetAddress.h>

namespace rocks::net {

// 이 기계의 망에 붙은 주소 하나다. 망 하나에 주소가 여럿이면 항목도 여럿이다.
struct NetInterface {
    // 포트는 0이다. link-local IPv6 주소는 scope가 index다.
    NetAddress address;
    // 그 subnet 전체로 보내는 주소다(IPv4). 없는 망이면 빈 주소다. 포트는 0이다.
    NetAddress broadcast;
    // OS가 매긴 망 번호다. IPv6 multicast 주소의 scope로 쓴다.
    uint32 index = 0;
    bool isLoopback = false;
    bool supportsMulticast = false;
};

// 켜져 있는 망의 주소를 result의 뒤에 붙인다. LAN 찾기와 연결 후보 모으기가 쓴다. 수 ms가 걸릴 수
// 있으므로 frame마다 부르지 않는다. 아무 스레드에서나 부른다. 오류: OutOfMemory, OS 오류는
// IoError.
ROCKS_NETSOCKET_API Result<void> TryListNetInterfaces(Array<NetInterface>& result) noexcept;

} // namespace rocks::net
