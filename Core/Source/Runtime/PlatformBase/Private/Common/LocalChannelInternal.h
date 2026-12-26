#pragma once

#include <Platform/LocalChannel.h>

// 로컬 채널의 이름 규칙이다. 두 backend가 "<접두>-<프로세스 ID>"를 같은 규칙으로 만들고 읽는다.
namespace rocks::platform::detail {

// 접두, '-', uint32 십진수 10자리, NUL이 들어가는 크기다.
inline constexpr usize LocalChannelNameCapacity = MaxLocalChannelPrefixBytes + 1u + 10u + 1u;

struct LocalChannelName {
    char text[LocalChannelNameCapacity]{};
    usize bytes = 0;
};

// 접두가 규칙에 맞는지다.
bool IsLocalChannelPrefix(const char* prefix, usize bytes) noexcept;

// 규칙에 맞는 접두로 채널 이름을 만든다.
LocalChannelName MakeLocalChannelName(const char* prefix, usize prefixBytes,
                                      uint32 processId) noexcept;

// name이 이 접두의 채널 이름이면 프로세스 ID, 아니면 0이다. MakeLocalChannelName이 만들지 않는
// 표기(앞의 0, uint32를 넘는 수)는 받지 않는다.
uint32 ParseLocalChannelName(const char* prefix, usize prefixBytes, const char* name,
                             usize nameBytes) noexcept;

} // namespace rocks::platform::detail
