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

// 모듈 RegisterSettings가 부른다. 같은 문맥에 다시 불러도 된다.
ROCKS_NETSESSION_API Result<void>
RegisterNetSessionSettings(config::ConfigContext& context) noexcept;

// 지금 CVar 값을 desc에 넣는다. serverKey가 있으면 먼저 넣어 둔다(끝점의 값이 서버 것이 된다).
ROCKS_NETSESSION_API void ApplyNetSessionSettings(NetSessionServerDesc& desc) noexcept;

// net.lan.*의 지금 값을 desc에 넣는다.
ROCKS_NETSESSION_API void ApplyNetServerBrowserSettings(NetServerBrowserDesc& desc) noexcept;

} // namespace rocks::net
