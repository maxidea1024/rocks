#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/IpAddressText.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::net {

enum class NetAddressKind : uint8 {
    None,
    Ipv4,
    Ipv6,
    Memory,   // 메모리 소켓의 노드 번호(시험·프로세스 안 연결)
    Provider, // 플랫폼 provider의 peer 식별자(내용을 해석하지 않는 byte)
};

// 회선에서 datagram 앞에 붙는 IP와 UDP 머리의 byte다. 메모리 망도 IPv4처럼 센다. 그래야 가상 망에서
// 잰 회선의 양을 실제와 견줄 수 있다. 이더넷의 몫은 들어 있지 않다.
constexpr uint32 NetWireHeaderBytes(NetAddressKind kind) noexcept {
    constexpr uint32 UdpBytes = 8;
    return kind == NetAddressKind::Ipv6 ? 40 + UdpBytes : 20 + UdpBytes;
}

enum class NetAddressText : uint8 {
    Full,
    // IPv4의 마지막 octet과 IPv6의 뒤 80 bit, provider 식별자의 앞 4 byte 뒤를 가린다. 로그
    // 기본이다 (net.log.mask_address).
    Masked,
};

// datagram을 주고받는 상대의 주소다(Docs/Design/GameNetworking 3.1절). 값 타입이고 할당하지 않는다.
//
// 같은 상대는 언제나 같은 값이다. IPv4-mapped IPv6 주소(::ffff:a.b.c.d)는 만들 때 IPv4로 바꾼다.
//
// 사용 예:
//   auto server = NetAddress::TryParse("203.0.113.7:7777");
//   const NetAddress local = NetAddress::Ipv4Loopback(7777);
//   if (slot.address == server.Value()) { ... }
//   Log::Info(LogNetConn, "Connected to {Address:masked}", server.Value());
class ROCKS_NETBASE_API NetAddress {
public:
    // provider 식별자의 최대 byte 수다.
    static constexpr usize MaxProviderBytes = 32;

    constexpr NetAddress() noexcept = default;

    // address.bytes는 network byte 순서다(203.0.113.7이면 {203, 0, 113, 7}).
    static NetAddress Ipv4(const Ipv4Bytes& address, uint16 port) noexcept;

    // scope는 link-local 주소의 망 번호다. 그 밖의 주소에서는 버린다. mapped 주소면 결과의 종류가
    // Ipv4다.
    static NetAddress Ipv6(const Ipv6Bytes& address, uint16 port, uint32 scope = 0) noexcept;

    static NetAddress Ipv4Loopback(uint16 port) noexcept;
    static NetAddress Ipv6Loopback(uint16 port) noexcept;

    // 메모리 망의 노드다. node는 0이 아니어야 한다(0이면 빈 주소다).
    static NetAddress Memory(uint32 node) noexcept;

    // provider는 등록한 provider의 번호다. identifier가 비었거나 MaxProviderBytes보다 길면
    // InvalidArgument다.
    static Result<NetAddress> TryProvider(uint32 provider, Span<const uint8> identifier) noexcept;

    // "203.0.113.7:7777", "[2001:db8::1]:7777", "[fe80::1%3]:7777"을 읽는다. 포트가 없으면
    // defaultPort를 쓴다. 둘 다 없거나(0) 표기가 틀리면 InvalidArgument다. 호스트 이름은 풀지
    // 않는다 (NetSocket의 TryResolveNetHost).
    static Result<NetAddress> TryParse(StringView text, uint16 defaultPort = 0) noexcept;

    constexpr NetAddressKind Kind() const noexcept {
        return kind_;
    }

    constexpr bool IsValid() const noexcept {
        return kind_ != NetAddressKind::None;
    }

    constexpr bool IsIp() const noexcept {
        return kind_ == NetAddressKind::Ipv4 || kind_ == NetAddressKind::Ipv6;
    }

    // IP가 아니면 0이다.
    constexpr uint16 Port() const noexcept {
        return port_;
    }

    // IPv6의 scope, 메모리 노드 번호, provider 번호다(종류에 따라).
    constexpr uint32 Number() const noexcept {
        return number_;
    }

    // 주소 byte다: IPv4는 4, IPv6은 16, provider는 식별자 길이, 그 밖은 빈 범위.
    Span<const uint8> Bytes() const noexcept {
        return Span<const uint8>(bytes_, byteCount_);
    }

    // 같은 주소에 포트만 다른 값이다. IP가 아니면 자기 자신이다.
    NetAddress WithPort(uint16 port) const noexcept;

    // 이 기계 안의 주소인지(127.0.0.0/8, ::1). 메모리 노드도 참이다.
    bool IsLoopback() const noexcept;

    // 표시 문구를 덧붙인다. IPv6은 RFC 5952 축약 표기다. 빈 주소는 "none"이다.
    Result<void> AppendText(StringBuilderBase& out,
                            NetAddressText style = NetAddressText::Full) const noexcept;

    friend ROCKS_NETBASE_API bool operator==(const NetAddress& left,
                                             const NetAddress& right) noexcept;

private:
    NetAddressKind kind_ = NetAddressKind::None;
    uint8 byteCount_ = 0;
    uint16 port_ = 0;
    uint32 number_ = 0;
    uint8 bytes_[MaxProviderBytes] = {}; // 쓰지 않는 뒤쪽은 0이다
};

// 외부에서 온 주소가 키인 표에 쓰는 해시다. 상대가 같은 bucket으로 몰리는 주소를 고를 수 없게
// seed를 넣는다.
ROCKS_NETBASE_API uint64 HashNetAddress(HashSeed seed, const NetAddress& address) noexcept;

} // namespace rocks::net

namespace rocks {

template <>
struct SeededHash<net::NetAddress> : SeededHashBase {
    using SeededHashBase::SeededHashBase;

    SeededHash() noexcept = default;

    uint64 operator()(const net::NetAddress& value) const noexcept {
        return net::HashNetAddress(Seed(), value);
    }
};

// "{}"는 전체 주소, "{:masked}"는 가린 주소다.
template <>
struct Formatter<net::NetAddress> {
    static constexpr bool IsValidSpec(StringView spec) noexcept {
        return spec.IsEmpty() || spec == StringView("masked");
    }

    static Result<void> Format(StringBuilderBase& out, const net::NetAddress& value,
                               StringView spec) noexcept {
        if (!IsValidSpec(spec)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return value.AppendText(out, spec.IsEmpty() ? net::NetAddressText::Full
                                                    : net::NetAddressText::Masked);
    }
};

} // namespace rocks
