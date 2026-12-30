#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksDebugLink/DebugLinkConnection.h>

// 연결의 첫 메시지다(공개 API 아님): {"protocol":1,"process":12,"project":"…","kind":"…"} 또는 거절
// {"protocol":1,"process":12,"error":"…"}(프로젝트와 종류를 알면 함께). 붙지 않고 누구인지만 묻는
// 쪽은 "query":true를 싣는다. 이 모양은 버전이 바뀌어도 그대로다.

namespace rocks::sparks {

// 로컬 채널의 접두 이름이다.
inline constexpr StringView DebugLinkPrefix = "rocks-sparks";

// 인사에 쓰는 것이다. 빈 글자는 싣지 않는다.
struct DebugLinkGreeting {
    StringView project;
    StringView kind;
    StringView error;   // 있으면 거절이다
    bool query = false; // 누구인지만 묻는다
};

// 이 프로세스의 인사를 out에 쓴다.
Result<void> WriteGreeting(StringBuilderBase& out, const DebugLinkGreeting& greeting) noexcept;

// 인사를 읽는다. query는 누구인지만 묻는 인사인지다. 실패: 모양이 다르면 CorruptData, 할당 실패는
// OutOfMemory.
Result<void> ReadGreeting(StringView text, DebugLinkPeer& peer, bool& query) noexcept;

} // namespace rocks::sparks
