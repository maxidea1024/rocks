#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NetBase/NetAddress.h>

namespace rocks::net {

inline constexpr usize NetMaxHostNameBytes = 253;

// 호스트 이름을 주소로 푼다(OS resolver). addresses를 OS가 권하는 순서로 채우고 개수를 돌려준다.
// 앞의 것부터 접속해 본다. IPv4 literal도 이 함수로 푼다. IPv6만 있는 망(NAT64)에서는 OS가 쓸 수
// 있는 합성 주소로 바꿔 준다.
//
// 이름 서버를 기다리는 막히는 호출이다(수 초일 수 있다). 게임 스레드에서 부르지 말고 I/O task에서
// 부른다.
//
// 사용 예:
//   NetAddress addresses[8];
//   auto count = TryResolveNetHost("play.example.com", 7777, addresses);
//
// 오류: 이름이 비었거나 너무 길거나 ASCII가 아니거나 port가 0이거나 addresses가 비면
// InvalidArgument, 없는 이름은 NotFound, 이름 서버에 닿지 못하면 IoError.
ROCKS_NETSOCKET_API Result<uint32> TryResolveNetHost(StringView host, uint16 port,
                                                     Span<NetAddress> addresses) noexcept;

struct NetTarget {
    StringView host;
    uint16 port = 0;
};

// 호스트 이름 글("play.example.com:7777")을 풀지 않고 나눈다. 포트가 없으면 defaultPort다. 막히지
// 않으므로 TryResolveNetHost를 다른 스레드에 맡기기 전에 틀린 글을 거르는 데 쓴다. host는 text를
// 가리킨다. 오류: 이름이 TryResolveNetHost가 받지 않는 것이거나 포트가 틀리면 InvalidArgument.
ROCKS_NETSOCKET_API Result<NetTarget> TrySplitNetTarget(StringView text,
                                                        uint16 defaultPort) noexcept;

// 사람이 적은 서버 글("203.0.113.7:7777", "[2001:db8::1]", "play.example.com:7777")을 주소로
// 바꾼다. IP 주소면 풀지 않고 바로 돌아온다. 포트가 없으면 defaultPort다. 이름이면 막히는 호출이고
// 오류도 TryResolveNetHost와 같다. 포트가 틀리면 InvalidArgument다.
//
// 막히는지 먼저 알려면 NetAddress::TryParse(text, defaultPort)를 본다.
ROCKS_NETSOCKET_API Result<uint32> TryResolveNetTarget(StringView text, uint16 defaultPort,
                                                       Span<NetAddress> addresses) noexcept;

} // namespace rocks::net
