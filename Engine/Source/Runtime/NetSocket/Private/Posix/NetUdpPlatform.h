#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

#include "SocketApi.h"

namespace rocks::net {

// POSIX 가운데 플랫폼마다 다른 부분이다. Batch(Android·Linux)와 Single(macOS·iOS) 폴더의 소스가
// 하나씩 정의한다.

// 부가 정보(control message)를 받는 자리의 크기다.
inline constexpr usize UdpControlBytes = 64;

// messages를 앞에서부터 받아 길이를 sizes에 쓰고 받은 수를 돌려준다. 하나도 못 받았으면 -1이고
// errno가 까닭이다. 기다리지 않는다.
int ReceiveMessages(int descriptor, Span<msghdr> messages, Span<usize> sizes) noexcept;

// 앞에서부터 보내고 보낸 수를 돌려준다. 첫 것부터 실패하면 -1이고 errno가 까닭이다.
int SendMessages(int descriptor, Span<msghdr> messages) noexcept;

// 여러 소켓이 같은 포트를 나눠 받게 한다. 지원하지 않으면 false다.
bool EnablePortSharing(int descriptor) noexcept;
bool SupportsPortSharing() noexcept;

// 수신 버퍼가 넘쳐 버린 누적 수를 메시지마다 붙여 받게 한다. 지원하지 않는 플랫폼은 아무것도 하지
// 않는다.
void EnableOverflowReports(int descriptor) noexcept;

// message에 붙은 누적 버림 수를 읽는다. 없으면 false다.
bool ReadOverflowTotal(msghdr& message, uint32& total) noexcept;

// getsockopt가 알려 준 버퍼 크기 가운데 datagram에 쓰는 크기다.
int UsableBufferBytes(int reported) noexcept;

// IP 조각 나눔을 끈다. IPv4와 IPv6 가운데 하나라도 되면 true다.
bool DisableFragmentation(int descriptor, int family) noexcept;

} // namespace rocks::net
