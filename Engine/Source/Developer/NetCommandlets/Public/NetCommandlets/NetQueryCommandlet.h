#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <NetSession/NetServerBrowser.h>

namespace rocks::net {

// 서버 상태 하나를 사람이 읽는 몇 줄로 쓴다. 오류: OutOfMemory.
ROCKS_NETCOMMANDLETS_API Result<void> AppendServerStatusText(const NetFoundServer& server,
                                                             StringBuilderBase& out) noexcept;

// net-query <주소[:port]> [--format text|json]
// net-query --lan [--port <port>] [--port-count <수>] [--format text|json]
//
// 서버의 상태를 묻거나 LAN의 서버를 찾아 표준 출력에 쓴다(Docs/Design/GameNetworking 5.9·10.10절).
// JSON은 서버 객체의 배열이다. 주소에 호스트 이름을 써도 된다. 포트의 기본값은
// NetDefaultGamePort다. 종료 코드는 하나라도 찾으면 0, 답이 없거나 물을 수 없으면 1, 사용법 오류는
// 2다. context는 쓰지 않는다.
ROCKS_NETCOMMANDLETS_API Result<int32>
RunNetQueryCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks::net
