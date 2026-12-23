#pragma once

#include <Core/Result.h>
#include <NetSession/NetServerBrowser.h>
#include <NetSession/NetSessionServer.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// 세션의 CVar다(Docs/Design/GameNetworking 3.9·5.1·5.2절). 쓰는 법과 스레드 규칙은
// NetTransportSettings.h와 같다.
namespace rocks::net {

// net.tick.rate의 범위다(2.5절).
inline constexpr int32 NetMinTickRate = 10;
inline constexpr int32 NetMaxTickRate = 240;

// 모듈 RegisterSettings가 부른다. 같은 문맥에 다시 불러도 된다.
ROCKS_NETSESSION_API Result<void>
RegisterNetSessionSettings(config::ConfigContext& context) noexcept;

// 지금 net.tick.rate 값이다. 서버는 시작할 때 한 번 읽고 도는 동안 그 값을 지킨다.
ROCKS_NETSESSION_API uint16 NetTickRateSetting() noexcept;

// 지금 CVar 값을 desc에 넣는다. 전용 서버는 그 뒤 desc.tickRate를 자기 루프의 값으로 바꾼다
// (루프가 시작한 뒤 CVar가 바뀌었을 수 있다). serverKey가 있으면 먼저 넣어 둔다(끝점의 값이 서버
// 것이 된다).
ROCKS_NETSESSION_API void ApplyNetSessionSettings(NetSessionServerDesc& desc) noexcept;

// net.lan.*의 지금 값을 desc에 넣는다.
ROCKS_NETSESSION_API void ApplyNetServerBrowserSettings(NetServerBrowserDesc& desc) noexcept;

} // namespace rocks::net
