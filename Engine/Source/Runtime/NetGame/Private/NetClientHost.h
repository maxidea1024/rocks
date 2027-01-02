#pragma once

#include "NetClientCalls.h"
#include "NetClientPrediction.h"
#include "NetClientJob.h"
#include "NetClientStart.h"
#include "NetSchemaDigest.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetGame/NetHostTypes.h>
#include <NetPrediction/NetClientTicks.h>
#include <NetPrediction/NetViewClock.h>
#include <NetSession/NetServerBrowser.h>
#include <NetSession/NetSessionClient.h>
#include <World/CheatSystem.h>

namespace rocks {
class GameInstance;
class ObjectRegistry;
class World;
} // namespace rocks

namespace rocks::net {

class NetWorldReceiver;
struct NetHostShared;

// 클라이언트 쪽 NetHost다: 접속 한 번(Docs/Design/GameNetworking 5.11.3절). 주소와 공개키, 비밀번호
// 키를 차례로 준비한 뒤 세션을 열고, 받아들여지면 서버의 월드를 연다. 끝나면(IsDone) 버린다.
class NetClientHost final : private NetSessionClientHandler,
                            private NetServerBrowserHandler,
                            private CheatForwarder,
                            private NetStepDriver {
public:
    explicit NetClientHost(NetHostShared& shared) noexcept;
    ~NetClientHost() noexcept;

    NetClientHost(const NetClientHost&) = delete;
    NetClientHost& operator=(const NetClientHost&) = delete;

    // 오류는 NetHost::TryConnect와 같다.
    Result<void> TryStart(const NetConnectDesc& desc) noexcept;

    // 나간다. 준비하는 중이면 바로 끝난다.
    void Disconnect() noexcept;

    // 닫기 알림을 그 자리에서 보낸다. 더 기다릴 수 없을 때 Disconnect 뒤에 부른다.
    void FlushClose() noexcept;

    // OnInstanceTick에서 부른다. World에 붙어 있으면 송수신은 하지 않는다.
    void Tick(GameInstance& game) noexcept;

    // 서버에서 돌려 달라고 콘솔 줄을 보낸다. 보냈는지, 아니면 왜인지를 out에 쓴다. 답은 나중에
    // 로그로 온다(PlayerController::ShowServerReply). 오류: out의 것.
    Result<void> SendServerLine(StringView line, StringBuilderBase& out) noexcept;

    // 세션 World의 NetReceive·NetSend에서 부른다.
    void Receive() noexcept;
    void Send() noexcept;

    // 세션 World를 여는 중인지다. 이때 여는 World에만 붙는다.
    bool IsOpeningWorld() const noexcept {
        return openingWorld_;
    }

    // 고정 스텝을 서버의 tick rate에 맞추고 World의 복제를 연다. 연 것은 부른 쪽이 갖고, 없애기
    // 전에 ReleaseReceiver를 부른다. 접속을 청한 뒤 복제하는 타입이 바뀌었으면 닫고 NotReady다. 그
    // 밖의 오류: GameClock::SetPolicy, NetWorldReceiver::TryOpen, NetSchemaDigest::TryBuild의 것.
    Result<UniquePtr<NetWorldReceiver>> AttachWorld(World& world) noexcept;
    // World가 끝나기 시작한다. 그 뒤에 온 상태는 읽지 않고 RPC도 보내지 않는다.
    void ReleaseReceiver() noexcept;

    // world의 단계가 이 접속을 돌리는지다. 아니면 UpdateSession이 돌린다.
    bool IsAttachedTo(const World& world) const noexcept {
        return world_ == &world;
    }

    bool HasReceiver() const noexcept {
        return receiver_ != nullptr;
    }

    // 수신 단계의 끝이다. 못 한 적용을 다시 하고, 이 접속으로는 이어 갈 수 없으면 닫는다.
    void SettleReceiver() noexcept;

    // 받은 것을 객체에 옮긴 바로 뒤다. 예측이 서버와 다르면 바로잡는다. 게임 코드가 돈다.
    void Reconcile() noexcept;

    // 바로잡은 바로 뒤다. 조종하지 않는 것을 보는 시각의 자리에 놓는다. 게임 코드가 돌 수 있다.
    void Interpolate() noexcept;

    // 시작 처리 바로 뒤다. 대상이 시작하기를 기다린 RPC를 돌린다. 게임 코드가 돈다.
    void RunStarted() noexcept;

    // World가 끝났다. 붙은 World가 아니면 아무것도 하지 않는다(앞 접속의 것일 수 있다). 여는 데
    // 실패한 것이 아니면 게임이 세션을 떠난 것이다.
    void DetachWorld(GameInstance& game, World& world) noexcept;

    // 메뉴로 돌아갈 World를 열어야 하는지다. 게임이 스스로 떠났으면 아니다.
    bool NeedsDefaultMap(const GameInstance& game) const noexcept;

    bool IsDone() const noexcept {
        return phase_ == Phase::Done;
    }

    NetHostState State() const noexcept;

    // 시작하기까지 무엇을 기다리는지 한 줄로 쓴다(net.player). 시작했거나 World가 없으면 아무것도
    // 쓰지 않는다. 오류: out의 것.
    Result<void> DescribeStart(StringBuilderBase& out) const noexcept;

    NetSessionClient* Session() noexcept {
        return session_.Get();
    }

    // 이쪽에서 부른 RPC다. World를 붙이지 않았으면 null이다.
    const NetClientRpcs* CalledRpcs() const noexcept {
        return calls_ ? &calls_->Rpcs() : nullptr;
    }

    // IsDone이 참이 된 뒤에 부른다.
    NetHostEnd TakeEnd() noexcept;
    // 취소했을 때 아직 끝나지 않은 일이다. 없으면 null이다.
    UniquePtr<NetClientJob> TakeJob() noexcept;

private:
    enum class Phase : uint8 {
        Resolving,
        AskingKey,
        DerivingSecret,
        InSession,
        Done,
    };

    void OnJoinAccepted(const NetJoinAccepted& accepted) noexcept override;
    void OnPlayerStart(const NetPlayerStart& start) noexcept override;
    void OnSessionClosed(const NetSessionEnd& end) noexcept override;
    bool ListSchemaTypes(Array<NetSchemaListType>& types) noexcept override;
    void OnSchemaDiff(const NetSchemaDiff& diff) noexcept override;
    NetFrameOutcome OnFrame(NetConnection& connection, NetFrameKind kind,
                            NetBitReader& reader) noexcept override;
    bool WriteFrames(NetConnection& connection, NetPacketWriter& packet,
                     uint32 worker) noexcept override;
    void OnMessageDelivered(NetConnection& connection, uint32 sequence) noexcept override;
    void OnPacketFate(NetConnection& connection, const NetPacketFate& fate) noexcept override;
    NetFrameOutcome OnMessage(NetConnection& connection,
                              Span<const uint8> message) noexcept override;
    void OnServerFound(uint32 query, const NetFoundServer& server) noexcept override;
    void OnQueryFinished(uint32 query, uint32 serverCount) noexcept override;

    Result<void> ForwardCheat(StringView line, StringBuilderBase& out) noexcept override {
        return SendServerLine(line, out);
    }

    // 붙은 World의 Authority 치트를 이쪽으로 받거나 그만 받는다.
    void ForwardCheats(bool enabled) noexcept;
    // 붙은 World의 고정 스텝을 맡거나 놓는다.
    void DriveSteps(bool enabled) noexcept;
    void RunStep(NetStepSubsystem& steps, const TickContext& context) noexcept override;
    void EndStep(NetStepSubsystem& steps, const TickContext& context) noexcept override;
    // 받은 것을 놓기 앞에, 이 frame에 보는 시각을 정한다.
    void UpdateView() noexcept;
    // function(NetClientPrediction::Scene&)을 부른다.
    template <class Function>
    void WithPrediction(NetStepSubsystem& steps, Function&& function) noexcept;

    // 상태를 읽은 결과를 세션에 돌려줄 답으로 바꾼다. 틀린 내용이면 접속을 닫게 적어 둔다.
    NetFrameOutcome Judge(const Result<void>& read) noexcept;
    // 상태의 합이 서버와 달랐던 객체의 전체 상태를 청한다(6.39절).
    void RequestMismatched() noexcept;
    // 올리고 내린 레벨을 알린다(6.54절).
    void ReportLevels() noexcept;
    // 서버와 내용이 달라 닫힌다. 이쪽의 명단을 파일로 한 번 남긴다(6.57절).
    void WriteRosters() noexcept;
    NetStatBlock* Stats() noexcept;

    void UpdateResolving() noexcept;
    void UpdateAskingKey() noexcept;
    void UpdateDerivingSecret() noexcept;
    void UpdateSession(GameInstance& game) noexcept;
    // 세션 World가 있는 동안 frame마다 부른다. 플레이어를 시작한다(6.66절).
    void UpdateStart(GameInstance& game) noexcept;
    // 없으면 접속이 성립하지 않는 것을 만들지 못했으면 닫고 참이다.
    bool CloseWithoutEssential() noexcept;
    // 받는 쪽이 만든 표가 접속을 청할 때의 표와 같은지다. 다르면 까닭을 남기고 닫는다.
    Result<void> CheckSchema(const NetWorldReceiver& receiver, ObjectRegistry& objects) noexcept;

    // 주소를 알았다. 필요한 다음 준비로 넘어간다.
    void StartAskingKey() noexcept;
    void StartAttempt() noexcept;
    void StartSession(SharedPtr<const NetSharedSecret> secret) noexcept;
    Result<void> TryStartSession(SharedPtr<const NetSharedSecret> secret) noexcept;
    void ReleaseSession() noexcept;

    void OpenSessionWorld(GameInstance& game) noexcept;
    Result<void> TryOpenSessionWorld(GameInstance& game, const char*& failure) noexcept;
    void ReturnToStandalone(GameInstance& game) noexcept;
    void CloseSession(NetCloseReason reason, StringView text) noexcept;
    // 닫히기 시작했거나 닫혔다. 두 방향의 RPC를 버리고 더 받지 않는다.
    void EndCalls(NetCloseReason reason) noexcept;
    // 비정상으로 끝날 때 서버가 받았다고 알리지 않은 신뢰 RPC를 남긴다.
    void ReportUnconfirmed() const noexcept;
    // 서버가 시작해도 된다고 했고 그 tick을 들었으면 이쪽의 tick을 놓는다(9.18절).
    void StartTicks() noexcept;
    // 이 frame의 송신이 끝났다. 들은 것으로 World의 시계를 조절한다.
    void UpdateTicks() noexcept;
    // 더 따라갈 서버가 없다. World의 시계를 그대로 돌게 놓아 준다.
    void ReleaseTicks() noexcept;
    // 보낼 RPC를 고른다. 신뢰 RPC를 지킬 수 없게 됐으면 닫는다.
    void PrepareCalls() noexcept;

    // 세션 없이 끝낸다.
    void Fail(ErrorCode error, StringView text) noexcept;
    void HandleSocketFailure(ErrorCode error) noexcept;

    NetHostShared& shared_;
    Phase phase_ = Phase::Resolving;
    NetHostEnd end_;

    NetAddress addresses_[NetClientJob::MaxAddresses];
    uint32 addressCount_ = 0;
    // 지금 시도하는 주소다.
    uint32 address_ = 0;
    crypto::ChannelPublicKey serverKey_;
    NetSecretText password_;
    // 접속을 청할 때의 복제하는 타입이다. 서버의 것과 견주는 것이 이것이다.
    NetSchemaDigest schema_;
    // 접속 요청이다. 시도할 때마다 다시 읽는다.
    Array<uint8> request_{NetAllocator()};

    UniquePtr<NetClientJob> job_;
    UniquePtr<NetServerBrowser> browser_;
    uint32 pendingQueries_ = 0;

    UniquePtr<NetSessionClient> session_;
    World* world_ = nullptr;
    // World가 끝나기 시작할 때까지다.
    NetWorldReceiver* receiver_ = nullptr;
    // 붙은 World에서 부른 RPC다. 세션과 받는 쪽보다 먼저 없앤다.
    UniquePtr<NetClientCalls> calls_;
    NetClientStart start_;
    // World를 붙일 때부터 접속이 닫히거나 World가 끝날 때까지다.
    UniquePtr<NetClientTicks> ticks_;
    // ticks_와 함께 만든다. 스텝이 접속을 끊어도 그 스텝이 끝까지 쓰므로 다음 World를 붙일 때까지
    // 남긴다.
    UniquePtr<NetInputHistory> inputs_;
    UniquePtr<NetClientPrediction> prediction_;
    // 조종하지 않는 것을 보는 시각이다. 이 World에서 들은 것만 쓴다.
    NetViewClock view_;
    uint64 interpolatedNs_ = 0;
    NetClientTickCounts countedTicks_;
    NetPredictionCounts countedPrediction_;
    // 마지막으로 돌린 고정 스텝의 길이다.
    double stepSeconds_ = 0.0;
    // 이 frame에 겹쳐 보낼 입력의 수다.
    uint32 redundancy_ = 0;
    // 이쪽의 마지막 고정 스텝의 tick이다. 시작하기 전에는 서버에서 들은 것이다.
    NetTick tick_{1};
    // 세션이 살아 있는 동안의 마지막 수신 단계다. 닫힌 뒤에는 기다림을 세지 않는다.
    uint64 settledNs_ = 0;
    // 로컬에서 닫을 때 적은 글이다. 세션은 상대에게만 보낸다.
    String closeText_{NetAllocator()};
    NetCloseReason closeReason_ = NetCloseReason::None;
    // 읽을 수 없던 상태의 오류다.
    ErrorCode stateError_ = ErrorCode::None;
    bool handshakeDone_ = false;
    bool sessionClosed_ = false;
    bool retries_ = false;
    bool accepted_ = false;
    bool mayPlay_ = false; // 서버가 시작해도 된다고 했다
    bool openingWorld_ = false;
    bool triedWorld_ = false;
    bool leftByGame_ = false;
    bool closing_ = false;
    bool wroteRosters_ = false;
};

} // namespace rocks::net
