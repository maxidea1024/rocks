#pragma once

#include "NetSchemaDigest.h"
#include "NetServerBots.h"
#include "NetServerCalls.h"
#include "NetServerCommands.h"
#include "NetServerControl.h"
#include "NetServerStart.h"
#include "NetServerViews.h"
#include "NetWorldReplication.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetDiagnostics/NetMetrics.h>
#include <NetGame/NetHostTypes.h>
#include <NetGame/NetPlayer.h>
#include <NetPrediction/NetServerTicks.h>
#include <NetReplication/NetServerRpcs.h>
#include <NetSession/NetSessionServer.h>
#include <Object/ObjectRefs.h>

namespace rocks {
class GameInstance;
class World;
struct MapDesc;
} // namespace rocks

namespace rocks::net {

struct NetHostShared;

// 서버 쪽 NetHost다: 세션 하나와 로그인한 접속자들(Docs/Design/GameNetworking 5.11.2절). 첫 World를
// 열 때 듣기 시작해 엔진이 끝날 때까지 산다.
class NetServerHost final : private NetSessionServerHandler,
                            private NetServerRpcHost,
                            private NetStepDriver {
public:
    explicit NetServerHost(NetHostShared& shared) noexcept;
    ~NetServerHost() noexcept;

    NetServerHost(const NetServerHost&) = delete;
    NetServerHost& operator=(const NetServerHost&) = delete;

    // 첫 World면 듣기 시작하고, 다음부터는 접속자에게 알릴 월드를 바꾼다. World의 복제를 연다.
    // 오류: NetSessionServer::TryInitialize·TrySetWorld와 NetWorldReplication::TryOpen,
    // NetSchemaDigest::TryBuild의 것, 고정 스텝이 tick rate로 맞지 않으면 InvalidArgument, 확인하지
    // 않는 서버가 금지됐으면 PermissionDenied.
    Result<void> TryOpenWorld(World& world, const MapDesc& map) noexcept;

    // World가 끝나기 시작한다. 복제를 없앤다. 부르지 않으면 CloseWorld가 한다.
    void EndWorld() noexcept;

    // 접속자를 모두 내보내고 World를 놓는다. World는 이미 끝났다.
    void CloseWorld(GameInstance& game, World& world) noexcept;

    // World가 있으면 그 tick에서, 없으면 OnInstanceTick에서 부른다.
    void Receive(GameInstance& game) noexcept;
    void Send() noexcept;

    // 세션 World의 고정 스텝이 시작한다. 번호는 TickContext::fixedStepIndex다. 받아 둔 RPC를
    // 돌린다. 게임 코드가 돈다.
    void BeginStep(uint64 fixedStepIndex) noexcept;
    // Receive 바로 뒤에 부른다. 멈춘 World는 스텝이 없으므로 받아 둔 RPC를 여기서 돌린다(8.16절).
    void RunCallsWithoutSteps() noexcept;

    bool IsListening() const noexcept {
        return listening_;
    }

    NetSessionServer& Session() noexcept {
        return session_;
    }

    // 세션이 쓰는 시계의 지금이다.
    uint64 NowNs() noexcept {
        return session_.Endpoint().NowNs();
    }

    uint32 PlayerCount() const noexcept {
        return static_cast<uint32>(players_.Size());
    }

    ObjectHandle PlayerAt(uint32 index) const noexcept {
        return index < players_.Size() ? players_[index].player.Handle() : ObjectHandle{};
    }

    // World가 없거나 끝나고 있으면 null이다.
    NetWorldReplication* Replication() noexcept {
        return replication_.Get();
    }

    // 접속자마다의 시점이다. Replication이 null이면 null이다.
    NetServerViews* Views() noexcept {
        return views_.Get();
    }

    // 이 접속자의 PlayerController다. 아직 없으면 null이다.
    ObjectHandle ControllerOf(uint32 connectionId) const noexcept;
    // 이 PlayerController로 플레이하는 접속자다. 없거나 나가는 중이면 null이다.
    NetSessionPlayer* PlayerOf(ObjectHandle controller) noexcept;
    // 세션 연결의 복제 연결 번호다. 없으면 0이다.
    uint32 ReplicationLinkOf(uint32 connectionId) const noexcept;
    // 게임이 정한 접속자의 값이다(NetHost::SetFilterData). 오류: 그런 접속자가 없으면 NotFound.
    Result<void> SetFilterData(uint32 connectionId, uint32 data) noexcept;
    // NetHost의 같은 이름의 것이다.
    Result<void> AddToPredictionGroup(ObjectHandle actor) noexcept;
    void RemoveFromPredictionGroup(ObjectHandle actor) noexcept;
    // 접속자에게서 받은 RPC다. Replication이 null이면 null이다.
    const NetServerRpcs* ReceivedRpcs() const noexcept {
        return rpcs_.Get();
    }
    // 복제 연결 번호 - 1의 자리마다 세션 연결의 번호를 채운다. 없는 자리는 0이다. 오류:
    // OutOfMemory.
    Result<void> ListConnectionIds(Array<uint32>& ids) const noexcept;
    // 이 접속자가 아직 시작하지 않았으면 무엇을 기다리는지 한 줄 쓴다(net.player). 오류: out의 것.
    Result<void> DescribeStart(uint32 connectionId, StringBuilderBase& out) noexcept;

private:
    struct Entry {
        RootRef<NetPlayer> player;
        // 세션의 번호다.
        uint32 connectionId = 0;
        // 복제의 연결 번호다. 0이면 아직 없다.
        uint32 link = 0;
        NetServerStart start;
        // link와 함께 생긴다.
        UniquePtr<NetServerTicks> ticks;
        NetServerTickCounts countedTicks;
        NetInputGroupCounts countedInputs;
        NetServerControl control;
        // 규칙을 어긴 것을 마지막으로 알린 때와 그 뒤의 수다.
        uint64 violationNs = 0;
        uint32 violations = 0;
        // 통계에 이미 더한 수와, 이벤트 이력이 마지막으로 본 때와 그때의 수다.
        NetLinkCounts counted;
        uint64 scopeNoteNs = 0;
        uint64 notedEntered = 0;
        uint64 notedLeft = 0;
        // 연결이 닫혔다. 로그아웃은 다음에 객체를 파괴할 수 있을 때 한다.
        bool left = false;
    };

    Result<void> ApproveJoin(NetSessionPlayer& player, StringBuilderBase& reason) noexcept override;
    void DescribeServer(NetServerStatus& status) noexcept override;
    Result<void> DescribeSchemaDiff(NetSessionPlayer& player, const NetSchemaList& theirs,
                                    NetSchemaDiff& diff) noexcept override;
    void OnPlayerReady(NetSessionPlayer& player) noexcept override;
    void OnPlayerLeft(NetSessionPlayer& player) noexcept override;
    // 비정상으로 끝난 접속이 받았다고 알리지 않은 신뢰 RPC를 남긴다.
    void ReportUnconfirmed(const Entry& entry, NetCloseReason reason) const noexcept;
    NetFrameOutcome OnFrame(NetSessionPlayer& player, NetFrameKind kind,
                            NetBitReader& reader) noexcept override;
    bool WriteFrames(NetSessionPlayer& player, NetPacketWriter& packet,
                     uint32 worker) noexcept override;
    void OnFramesWritten() noexcept override;
    bool WantsWholePacket(NetSessionPlayer& player) noexcept override;
    NetFrameOutcome OnMessage(NetSessionPlayer& player,
                              Span<const uint8> message) noexcept override;
    void OnMessageDelivered(NetSessionPlayer& player, uint32 sequence) noexcept override;
    void OnPacketFate(NetSessionPlayer& player, const NetPacketFate& fate) noexcept override;

    void RunStep(NetStepSubsystem& steps, const TickContext& context) noexcept override;
    void EndStep(NetStepSubsystem& steps, const TickContext& context) noexcept override;

    bool FindSender(uint32 link, NetRpcSender& sender) noexcept override;
    bool CanRun(ObjectHandle object) noexcept override;
    void OnViolation(uint32 link, StringView rpc, StringView what) noexcept override;
    void OnFlood(uint32 link, StringView rpc) noexcept override;
    void OnValidationFailed(uint32 link, StringView rpc) noexcept override;

    // 접속자가 규칙을 어겼다. rpc는 그 RPC의 이름이고 없으면 비운다.
    void ReportViolation(uint32 link, StringView rpc, StringView what, NetFrameKind kind) noexcept;
    // 이 World가 시작하고 끝날 때 고정 스텝을 맡고 놓는다.
    void DriveSteps(bool enabled) noexcept;
    // 접속자들이 조종하는 묶음을 지금의 Pawn과 등록에 맞추고 이 tick의 입력을 정한다.
    void PrepareInputs() noexcept;
    // 이 접속자가 조종하는 Actor들을 controlled_에 담는다. 상태가 한 패킷에 들지 않는 것은 뺀다.
    void ListControlled(const Entry& entry) noexcept;
    Result<void> TryListen(World& world, const MapDesc& map) noexcept;
    Result<void> TryOpenReplication(World& world) noexcept;
    // 복제의 연결 번호로 찾는다. 이미 닫힌 접속자면 null이다.
    NetSessionPlayer* PlayerOfLink(uint32 link) noexcept;
    Result<void> LoginPlayer(NetSessionPlayer& player) noexcept;
    // 처음 상태를 다 받은 접속자를 시작시키고, 시한을 넘겼거나 PlayerController를 잃은 접속자를
    // 내보낸다(6.68절). 게임 코드가 돈다.
    void StartPlayers(GameInstance& game) noexcept;
    // 참이면 이 접속자를 더 볼 것이 없고, entry는 게임 코드가 없앴을 수 있다.
    bool TryStart(GameInstance& game, Entry& entry, NetSessionPlayer& player) noexcept;
    // World의 바뀐 상태를 읽어 보낼 수 있게 한다.
    void Replicate() noexcept;
    // 연결을 쓰는 작업마다의 자리를 잡는다. 실패하면 이번에는 상태를 보내지 않고 다음에 다시 한다.
    void ReserveWriters() noexcept;
    // 상대의 것과 다른 레벨의 명단을 파일로 남긴다(6.57절). 서버가 도는 동안 레벨 하나에 한 번,
    // 모두 MaxWrittenRosters개까지다.
    void WriteRoster(const Guid& key) noexcept;
    ObjectHandle ControllerOf(const Entry& entry) const noexcept;
    // 복제에 그 사람의 PlayerController와 Pawn, 보는 자리를 알린다.
    void SyncPlayer(const Entry& entry) noexcept;
    // 연결의 범위와 송신의 수를 통계에 넣는다. 앞의 것은 판정 뒤에, 뒤의 것은 패킷을 채운 뒤에
    // 부른다.
    void PublishScope(Entry& entry, NetConnection& connection) noexcept;
    void PublishSending(Entry& entry, NetStatBlock& stats) noexcept;
    // 입력의 여유와 센 것을 통계에 넣는다.
    void PublishTicks(Entry& entry, NetStatBlock& stats) noexcept;
    void RemoveEntry(ObjectHandle player) noexcept;
    void RemoveLeftPlayers(GameInstance& game) noexcept;
    void HandleSocketFailure(ErrorCode error) noexcept;
    // 운영 지표를 켠다. 켜지 못해도 서버는 돈다.
    void StartMetrics(StringView serverName, uint32 tickRate) noexcept;
    NetMetricsState MetricsState() noexcept;
    // 이 서버가 스스로 돌리는 봇을 들이거나, 이미 있으면 새 월드로 데려온다.
    void OpenBots() noexcept;
    // 내보낸 레벨이 바뀌었으면 명단을 파일로 쓰게 하고(net.levels.file) 봇에게 준다. 월드를 열
    // 때마다 레벨이 없어도 한 번 한다. 재는 구간 밖에서 부른다.
    void PostLevels() noexcept;
    void UpdateTick() noexcept;
    void RecordTickStats() noexcept;
    // 끝점의 시계가 모은 단계의 시간을 통계에 넣고 비운다.
    void RecordStages(const AllocationStats& memory) noexcept;
    // 진단 단계가 NetStatDetailed보다 낮으면 세지 않고 0이다.
    AllocationStats CountAllocations() noexcept;
    // 이 tick의 할당 수에 before 뒤의 것을 더한다. 그사이 진단 단계가 바뀌었으면 더하지 않는다.
    void AddAllocations(const AllocationStats& before, const AllocationStats& after) noexcept;
    void ReceiveOnce(GameInstance& game) noexcept;
    void SendOnce() noexcept;

    NetHostShared& shared_;
    NetAuthNone unverified_;
    NetSessionServer session_;
    // 로그인하는 중인 사람까지다.
    Array<Entry> players_{NetAllocator()};
    // World가 끝나기 시작할 때까지다.
    UniquePtr<NetWorldReplication> replication_;
    // 셋은 replication_과 함께 있고 먼저 없앤다. 접속자의 시점, 접속자가 보낸 RPC, 이 World가 부른
    // RPC다.
    UniquePtr<NetServerViews> views_;
    UniquePtr<NetServerRpcs> rpcs_;
    UniquePtr<NetServerCalls> calls_;
    NetServerCommands commands_{*this, shared_};
    // 마지막으로 연 World가 복제하는 타입이다.
    NetSchemaDigest schema_;
    World* world_ = nullptr;
    // World가 바뀌어도 이어 센다. 앞 World의 NetViewId가 새 시점을 가리키지 않는다.
    uint64 lastView_ = 0;
    // 소유한 접속자의 묶음에 더한 Actor다(AddToPredictionGroup).
    Array<ObjectHandle> predicted_{NetAllocator()};
    // 상태가 커서 묶음에 들지 못한 까닭을 남긴 Actor다.
    Array<ObjectHandle> toldTooLarge_{NetAllocator()};
    // PrepareInputs가 쓴다.
    Array<ObjectHandle> controlled_{NetAllocator()};
    Array<Guid> writtenRosters_{NetAllocator()};
    // 세션이 콜백을 부르는 동안만 있다.
    GameInstance* game_ = nullptr;
    // 앞 World들이 실행한 고정 스텝 수다.
    uint64 tickBase_ = 0;
    NetTick tick_{1};
    // 마지막으로 시작한 고정 스텝의 tick이다. 수신 때의 tick_은 이 frame의 마지막 스텝이라 이보다
    // 앞선다.
    NetTick ranTick_;
    // 이 frame이 수신을 시작한 시각이다.
    uint64 receiveNs_ = 0;
    // Clock frame의 간격이다. 쓰는 작업이 읽으므로 송신 앞에 정한다.
    uint64 clockIntervalNs_ = 0;
    // 마지막 고정 스텝을 돌린 때다. World를 열 때부터 센다.
    uint64 lastStepNs_ = 0;
    // 통계에 이미 더한 값이다.
    NetTickStats recordedTicks_;
    // 전용 서버가 듣는 동안만 돈다. 세션의 끝점을 읽는다.
    NetMetrics metrics_;
    // 세션보다 먼저 없앤다.
    NetServerBots bots_;
    // 마지막으로 내놓은 명단의 차례와 때다. 월드가 바뀌어도 이어 센다.
    uint32 levelsSequence_ = 0;
    uint64 levelsPostedNs_ = 0;
    // 마지막 송신을 나눠 맡은 스레드 수다. 게임 스레드도 든다.
    uint32 workers_ = 1;
    // 듣기 시작할 때 정하고 접속하는 쪽에 알린 것이다.
    double tickMs_ = 0.0;
    uint16 tickRate_ = 0;
    uint32 checksumInterval_ = 0;
    bool recordGuards_ = false;
    bool listening_ = false;
    // 이번 송신의 작업이 상태를 쓸 자리가 있다.
    bool canWriteState_ = false;
    // 자리가 없다고 로그에 남겼다. 자리가 생기면 다시 끈다.
    bool isShortageTold_ = false;
};

} // namespace rocks::net
