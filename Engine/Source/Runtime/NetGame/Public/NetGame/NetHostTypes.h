#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Crypto/Channel.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetMemory.h>
#include <NetPrediction/NetPredictionPlan.h>
#include <NetPrediction/NetTickSettings.h>
#include <NetPrediction/NetViewClock.h>
#include <NetReplication/NetInterest.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetSendSettings.h>
#include <NetSession/NetAuthProvider.h>
#include <NetSession/NetServerStatus.h>
#include <NetSession/NetSessionMessages.h>
#include <NetTransport/NetProtocol.h>

namespace rocks::net {

class NetHost;
class NetMemoryNetwork;

// 이 게임의 네트워크 상태다(Docs/Design/GameNetworking 5.11절).
enum class NetHostState : uint8 {
    Offline,
    Listening, // 서버다. 접속을 받는다
    // 아래는 클라이언트의 순서다.
    Preparing,  // 이름을 풀거나, 서버의 공개키를 묻거나, 비밀번호로 키를 만든다
    Connecting, // 서버의 응답을 기다린다
    Joining,    // 접속 요청의 답을 기다린다
    Loading,    // 받아들여졌다. 서버의 월드를 연다
    Syncing,    // 처음 상태를 받는다
    Playing,    // 서버가 시작해도 된다고 했다. PlayerController와 에셋을 기다린다
    Started,    // 플레이어가 이어졌다. 로딩 화면을 내린다
    Closing,    // 나가는 중이다. 서버에 알리고 있다
};

ROCKS_NETGAME_API const char* NetHostStateName(NetHostState state) noexcept;

// 접속이 끝난 까닭이다. NetHost::LastEnd가 돌려준다.
struct NetHostEnd {
    // 세션을 열기 전에 이 기기에서 난 실패다: 이름이 없으면 NotFound, 이름 서버나 서버의 답이
    // 없으면 IoError. 세션 중에 소켓을 쓸 수 없게 됐으면 그 오류다. 그 밖에는 None이다.
    ErrorCode error = ErrorCode::None;
    NetCloseReason reason = NetCloseReason::None;
    // 플레이어에게 보일 수 있는 글이다(서버가 적은 거절 문구, 월드를 열지 못한 까닭).
    String text{NetAllocator()};
    // 개발 빌드의 서버가 적은 설명이다.
    String detail{NetAllocator()};
    // 응답이 없어 끝났을 때 서버가 평문으로 알린 것이다. 인증되지 않았으므로 표시에만 쓴다.
    NetRejectReason handshakeReject = NetRejectReason::None;
    bool byServer = false;
    // 참가하기 전에 끝났는지다.
    bool beforeJoin = false;
};

// 서버 루프가 잰 값이다(전용 서버의 ServerLoopStats). 횟수는 루프가 시작한 뒤의 합이다.
struct NetTickStats {
    uint64 droppedTicks = 0;
    // 작업이 tick 간격보다 길었던 tick 수다.
    uint64 overrunTicks = 0;
    // 마지막으로 끝난 tick의 작업 시간이다(기다린 시간은 뺀다).
    uint64 lastTickNs = 0;
    // 최근 1초에 실제로 돈 초당 tick 수다. 아직 재지 않았으면 0이다.
    double measuredHz = 0.0;
};

using NetTickStatsSource = NetTickStats (*)(void* context) noexcept;

// 게임이 구현하는 알림이다(선택). 게임 스레드에서 불린다.
class NetHostHandler {
public:
    // 상태가 바뀌었다. World Tick 밖(OnInstanceTick의 끝)이라 World를 열거나 TryConnect를 다시
    // 불러도 된다. 한 frame 안에 지나간 상태는 알리지 않는다. 접속이 끝난 것은
    // 언제나 알린다.
    virtual void OnHostStateChanged(NetHost&, NetHostState) noexcept {
    }

    // 상태 질의에 답하려 한다. NetSessionServerHandler::DescribeServer와 같다.
    virtual void DescribeServer(NetServerStatus&) noexcept {
    }

protected:
    ~NetHostHandler() = default;
};

// NetHost::AddView가 더한 시점 하나다. 0이면 없음이다. 다시 쓰지 않는다.
struct NetViewId {
    uint64 value = 0;

    constexpr bool IsNull() const noexcept {
        return value == 0;
    }

    friend constexpr bool operator==(NetViewId, NetViewId) noexcept = default;
};

// 접속자 하나에 게임이 더할 수 있는 시점의 수다.
inline constexpr uint32 NetMaxAddedViews = 4;

// 복제의 상한과 검증이다(Docs/Design/GameNetworking 6.40절). 같은 이름의 CVar(net.repl.*,
// net.debug.*)가 있는 엔진에서는 CVar의 값을 쓴다.
struct NetReplicationSettings {
    // 서버가 듣기 시작할 때 읽어 접속하는 쪽에 알린다. 세션 동안 바뀌지 않는다.
    bool recordGuards = false;
    // 레코드 이만큼마다 하나에 상태의 합을 싣는다. 0이면 싣지 않는다. 65,535까지다.
    uint32 checksumInterval = 0;
    // 송신 패스마다 등록 객체의 1/N을 다시 견준다. 0이면 견주지 않는다.
    uint32 verifyDirty = 0;
    // 객체와 필드마다 보낸 bit를 잰다(net.top). 켜면 보내는 필드마다 시간이 조금 더 든다.
    bool fieldStats = false;
    // 클라이언트의 코드가 받은 필드를 쓰면 그 자리에서 경고한다. 클라이언트 World를 열 때 읽는다.
    bool warnClientWrites = false;
    // 클라이언트가 받은 것을 객체에 옮긴 순서를 로그로 남긴다. 많이 남으므로 볼 때만 켠다.
    bool logApply = false;
    // 서버 World를 열 때 읽는다. 뜻은 NetServerReplicationDesc와 같다. 객체는 1,048,576까지다.
    uint32 maxObjects = 131'072;
    uint32 maxGroups = 4096;
    uint32 maxTokens = 65'535;
    // 레벨에 놓인 Actor가 저장된 그대로면 보내지 않는다. 서버 World를 열 때 읽는다. 껐을 때 증상이
    // 없어지면 서버와 클라이언트가 로드한 값이 서로 다른 것이다.
    bool skipUntouched = true;
    // 클라이언트 World를 열 때 읽는다(NetClientReplicationDesc::maxNewNames).
    uint32 maxNewNames = 16'384;
    // 서버가 쓴 prefab을 클라이언트가 이만큼(ms) 읽고 있으면 경고한다.
    uint32 assetWaitWarnMs = 5000;
    // 거리로 거르는 일의 격자와 때다(net.interest.*). 도는 동안 바꿔도 된다.
    NetInterestSettings interest{};
    // 보내는 간격과 순서다(net.lod.*, net.priority.*). 도는 동안 바꿔도 된다.
    NetSendSettings send{};
    // RPC의 빈도와 대기의 한도다(net.rpc.*). 서버와 클라이언트가 저마다 제 값을 쓰고, 도는 동안
    // 바꿔도 된다.
    NetRpcSettings rpc{};
    // 클라이언트의 tick을 서버에 맞추는 것이다(net.clock.*, net.input.*).
    NetTickSettings ticks{};
    NetPredictionSettings prediction{};
    // 조종하지 않는 것을 얼마나 뒤의 시각으로 보는지다(net.interp.*). 도는 동안 바꿔도 된다.
    NetInterpolationSettings interpolation{};
    // RPC의 부름과 버림과 실행을 한 줄씩 로그로 남긴다. 출시 빌드에서는 남기지 않는다.
    bool logRpc = false;
    // 접속자마다의 송신을 엔진의 worker와 나눠 한다. 끄면 게임 스레드가 모두 한다. 나가는 것은
    // 같으므로, 껐을 때 증상이 없어지면 스레드의 문제다. 도는 동안 바꿔도 된다.
    bool sendParallel = true;
};

// net.client.start_timeout_ms의 기본값이다.
inline constexpr uint32 NetDefaultStartTimeoutMs = 30'000;
// net.session.start_timeout_ms의 기본값이다.
inline constexpr uint32 NetDefaultServerStartTimeoutMs = 120'000;

// 게임이 정하는 값이다. 비워 두면 개발에 맞는 기본값으로 돈다.
struct NetHostDesc {
    // 서버의 키다. 비었으면 듣기 시작할 때 새로 만든다. 그러면 클라이언트는 공개키를 미리 알 수
    // 없다.
    crypto::ChannelServerKey serverKey;
    // 접속하는 사람을 확인한다. NetHost보다 오래 산다. 없으면 NetAuthNone이고
    // net.server.allow_unverified_players가 참이어야 서버가 열린다.
    NetAuthProvider* auth = nullptr;
    // 양쪽이 같아야 붙는다. 0이면 쿠킹 manifest의 콘텐츠 해시를 쓰므로 대개 비워 둔다. 에셋을
    // 다른 길로 읽는 게임만 채운다. 복제하는 타입의 해시는 엔진이 스스로 구해 견준다.
    NetSessionHash contentHash;
    // 서버 목록에 보이는 이름(비었으면 net.server.name)과, 양쪽의 로그에 남는 빌드다.
    // TryConfigure가 복사한다.
    StringView serverName;
    StringView buildId;
    // 음수면 net.server.port다.
    int32 port = -1;
    // 서버가 듣는 IP 주소다. 비었으면 이 기계의 모든 주소다. 포트는 보지 않는다. IP가 아니면
    // TryConfigure가 InvalidArgument로 실패한다. memoryNetwork가 있으면 쓰지 않는다.
    NetAddress bindAddress;
    // 설정 문맥이 없는 엔진(시험)에서만 쓴다.
    NetReplicationSettings replication;
    // 서버가 시작해도 된다고 한 뒤 이만큼(ms) 안에 시작하지 못하면 접속을 끝낸다. 에셋만 남았으면
    // 그것 없이 시작한다. 0이면 끝내지 않는다. 설정 문맥이 없는 엔진에서만 쓰고, 있으면
    // net.client.start_timeout_ms다.
    uint32 startTimeoutMs = NetDefaultStartTimeoutMs;
    // 서버의 월드에 들어온 사람이 이만큼(ms) 안에 레벨을 읽고 처음 상태를 다 받지 못하면
    // 내보낸다. 0이면 내보내지 않는다. 배포 빌드는 0을 기본값으로 본다. 설정 문맥이 없는
    // 엔진에서만 쓰고, 있으면 net.session.start_timeout_ms다.
    uint32 serverStartTimeoutMs = NetDefaultServerStartTimeoutMs;
    // net.dump_state가 파일을 쓰는 폴더다. TryConfigure가 복사한다.
    StringView stateDirectory = "Saved/NetStates";
    // NetHost보다 오래 산다.
    NetHostHandler* handler = nullptr;
    // 있으면 OS 소켓 대신 이 망을 쓴다(시험, 프로세스 안 서버). NetHost보다 오래 산다.
    NetMemoryNetwork* memoryNetwork = nullptr;
};

// 접속할 서버와 접속하는 사람이다. 글과 범위는 TryConnect 동안만 유효하면 된다.
struct NetConnectDesc {
    // "play.example.com:7777"이나 "203.0.113.7"이다. 포트가 없으면 7777이다.
    StringView host;
    // 유효하면 host 대신 쓴다(서버 목록에서 고른 서버).
    NetAddress address;
    // 믿을 수 있는 길로 받은 서버의 공개키다. 비었으면 net.dev.trust_any_key가 참일 때만 서버에
    // 묻는다.
    crypto::ChannelPublicKey serverKey;
    StringView playerName;
    // 게임이 정한 값이다. 서버의 GameDirector가 PlayerJoinInfo::options로 받는다. key에 '?'와
    // '=', value에 '?'를 쓸 수 없다.
    NetSessionOptions options;
    // 온라인 서비스가 준 승인 토큰이다. password와 함께 쓰지 않는다.
    Span<const uint8> token;
    // NetAuthSharedSecret을 쓰는 서버의 비밀번호다.
    StringView password;
    // 받고 싶은 속도(byte/s)다. 0이면 서버가 정한다.
    uint32 rate = 0;
};

} // namespace rocks::net
