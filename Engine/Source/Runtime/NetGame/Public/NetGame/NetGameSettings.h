#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetGame/NetHostTypes.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// 전용 서버가 자기 프로세스에서 봇을 돌릴 수 있는지다(net.bots.count). 배포 서버에는 정원을 가짜로
// 채우는 길을 두지 않는다.
#if ROCKS_BUILD_RELEASE
#define ROCKS_WITH_NET_BOTS 0
#else
#define ROCKS_WITH_NET_BOTS 1
#endif

// 게임 네트워킹의 CVar다(Docs/Design/GameNetworking 5.11.5절). 쓰는 법과 스레드 규칙은
// NetTransportSettings.h와 같다.
namespace rocks::net {

// 모듈 RegisterSettings가 부르고, 설정 문맥을 직접 만드는 시험도 부른다. 같은 문맥에 다시 불러도
// 된다.
ROCKS_NETGAME_API Result<void> RegisterNetGameSettings(config::ConfigContext& context) noexcept;

// 지금 net.server.port 값이다. 0이면 OS가 고른다.
ROCKS_NETGAME_API uint16 NetServerPortSetting() noexcept;

// NetAuthNone으로 서버를 열어도 되는지다(net.server.allow_unverified_players).
ROCKS_NETGAME_API bool NetAllowUnverifiedPlayersSetting() noexcept;

inline constexpr uint32 NetMaxServerBots = 10'000;

// 전용 서버가 스스로 돌릴 봇의 수다(net.bots.count). ROCKS_WITH_NET_BOTS가 0이면 그 설정이 없고 늘
// 0이다.
ROCKS_NETGAME_API uint32 NetServerBotsSetting() noexcept;

// 상태 질의에 답하는 이름이다(net.server.name). 글은 다음 설정 sync까지 유효하다.
ROCKS_NETGAME_API StringView NetServerNameSetting() noexcept;

// net.open과 net.connect로 접속할 때의 이름이다(net.player.name).
ROCKS_NETGAME_API StringView NetPlayerNameSetting() noexcept;

// 기본 맵을 연 뒤 접속할 서버다(net.connect). 비었으면 접속하지 않는다.
ROCKS_NETGAME_API StringView NetConnectSetting() noexcept;

// 클라이언트가 시작하기를 기다리는 시한(ms)이다(net.client.start_timeout_ms). 0이면 없다.
ROCKS_NETGAME_API uint32 NetStartTimeoutSetting() noexcept;

// 서버가 접속자의 시작을 기다리는 시한(ms)이다(net.session.start_timeout_ms). 0이면 없다.
ROCKS_NETGAME_API uint32 NetServerStartTimeoutSetting() noexcept;

// 화면에 띄울 네트워크 정보의 단계(0–3)다(net.overlay — Docs/Design/GameNetworking 10.7절).
ROCKS_NETGAME_API uint32 NetOverlaySetting() noexcept;

// 서버가 스스로 알린 공개키를 믿고 접속해도 되는지다(net.dev.trust_any_key).
ROCKS_NETGAME_API bool NetTrustAnyKeySetting() noexcept;

// 콘텐츠가 다른 상대도 받는지다(net.dev.skip_content_check). 배포 빌드에는 그 설정이 없고 늘
// 거짓이다.
ROCKS_NETGAME_API bool NetSkipContentCheckSetting() noexcept;

// 복제의 상한과 검증이다(net.repl.max_objects 등과 net.debug.* —
// Docs/Design/GameNetworking 6.40절).
ROCKS_NETGAME_API NetReplicationSettings NetReplicationSetting() noexcept;

} // namespace rocks::net
