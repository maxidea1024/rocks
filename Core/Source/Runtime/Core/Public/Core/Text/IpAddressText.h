#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// IP 주소 literal을 읽는 엄격한 해석 함수다. URI(Core/Text/Uri.h)와 네트워크 주소가 같이 쓴다.
//
// 사용 예:
//   auto address = TryParseIpv4Text("203.0.113.7");     // bytes = {203, 0, 113, 7}
//   auto literal = TryParseIpv6Text("2001:db8::1");     // 대괄호·scope(%…) 없이 주소만
//   if (!literal) { Report("주소가 아니다"); }
//
// 공통 규칙: 문자열 전체가 주소여야 한다. 앞뒤 공백·포트·대괄호·scope 번호는 호출자가 먼저 떼어
// 낸다. 틀린 표기는 InvalidArgument다. 이름 풀기(DNS)는 하지 않는다.
namespace rocks {

inline constexpr usize Ipv4ByteCount = 4;
inline constexpr usize Ipv6ByteCount = 16;

// network byte 순서(표기의 왼쪽이 bytes[0])다.
struct Ipv4Bytes {
    uint8 bytes[Ipv4ByteCount] = {};
};

struct Ipv6Bytes {
    uint8 bytes[Ipv6ByteCount] = {};
};

// 점으로 나눈 10진수 넷이다. 각 값은 0–255이고 앞자리 0("01")은 8진수로 읽는 구현이 있어
// 거절한다(RFC 3986 dec-octet).
ROCKS_CORE_API Result<Ipv4Bytes> TryParseIpv4Text(StringView text) noexcept;

// RFC 4291 표기다: 16진 조각 여덟, "::" 한 번, 끝의 IPv4 표기("::ffff:1.2.3.4"). 대소문자를 가리지
// 않는다.
ROCKS_CORE_API Result<Ipv6Bytes> TryParseIpv6Text(StringView text) noexcept;

} // namespace rocks
