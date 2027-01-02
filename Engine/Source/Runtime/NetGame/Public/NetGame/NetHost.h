#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <NetGame/NetHostTypes.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class GameInstance;
class World;
struct MapDesc;
struct TickContext;
} // namespace rocks

namespace rocks::net {

namespace detail {
struct NetHostTestAccess;
} // namespace detail

class NetClientHost;
class NetClientJob;
class NetClientReplication;
class NetFilter;
class NetPrioritizer;
class NetServerHost;
class NetServerReplication;
class NetSessionClient;
class NetSessionServer;
class NetWorldReceiver;
struct NetGroupId;
struct NetHostShared;

// 게임 하나의 네트워크다(Docs/Design/GameNetworking 5.11절). GameInstance마다 하나이고 World를 넘어
// 산다. NetInstanceSubsystem이 소유한다.
//
// - 전용 서버(NetMode::DedicatedServer)는 첫 World를 열 때 저절로 듣기 시작한다.
// - 클라이언트는 TryConnect로 접속한다. 받아들여지면 서버의 월드를 열고, 끝나면 기본 맵으로
//   돌아온다. 까닭은 LastEnd에 남는다.
//
// 사용 예(메뉴의 접속 단추):
//   auto& host = game.GetSubsystem<net::NetInstanceSubsystem>()->Host();
//   net::NetConnectDesc desc;
//   desc.host = "play.example.com";
//   desc.playerName = "Kim";
//   if (auto started = host.TryConnect(desc); !started) { ShowError(started.Error()); }
//   // 결과는 NetHostHandler::OnHostStateChanged로 온다.
//
// 게임 스레드에서 쓴다. 상태를 바꾸는 함수는 World Tick 안에서도 부를 수 있다. 실제 일은 다음
// frame의 OnInstanceTick과 World의 NetReceive·NetSend 단계에서 한다.
class ROCKS_NETGAME_API NetHost {
public:
    NetHost() noexcept;
    ~NetHost() noexcept;

    NetHost(const NetHost&) = delete;
    NetHost& operator=(const NetHost&) = delete;

    // 게임의 값을 정한다. GameInstance::OnPostInit에서 부른다. 오류: 세션이 있거나 준비 중이면
    // Busy, 글이 길거나 제어 문자가 있거나 port가 65535를 넘거나
    // bindAddress가 IP가 아니면 InvalidArgument, OutOfMemory.
    Result<void> TryConfigure(NetHostDesc desc) noexcept;

    // 서버에 접속하기 시작한다. 메뉴 World는 받아들여질 때까지 그대로 돈다. 오류: 전용 서버거나
    // 주소, 이름, 옵션이 규칙에 어긋나거나 token과 password를 함께 주면 InvalidArgument, 이미
    // 접속 중이거나 취소한 접속의 이름 풀기가 여럿 남아 있으면 Busy, 공개키가 없고 묻는 것도
    // 금지됐으면 PermissionDenied, 소켓이나 스레드를 만들지 못한 오류, OutOfMemory. 그 뒤의 실패는
    // OnHostStateChanged(Offline)와 LastEnd로 온다.
    Result<void> TryConnect(const NetConnectDesc& desc) noexcept;

    // 서버에 알리고 나간다(또는 준비를 그만둔다). 접속하지 않았으면 아무것도 하지 않는다.
    void Disconnect() noexcept;

    NetHostState State() const noexcept;

    // 마지막 접속이 끝난 까닭이다. 다음 접속이 끝날 때까지 그대로다.
    const NetHostEnd& LastEnd() const noexcept;

    // 듣던 소켓이 죽어 엔진을 끝내려 하는 서버면 그 오류다. 아니면 None이다. 서버를 띄운 쪽이
    // Engine::Run 뒤, Engine::Shutdown 앞에 읽어 프로세스의 종료 코드를 정한다.
    ErrorCode ServerFailure() const noexcept;

    // 로그인한 접속자(NetPlayer)다. 들어온 차례다. 서버가 아니면 0이다.
    uint32 PlayerCount() const noexcept;
    // 범위 밖이면 null handle이다.
    ObjectHandle PlayerAt(uint32 index) const noexcept;

    // 접속자를 내보낸다. text는 그 사람에게 보이고 NetMaxCloseTextBytes까지만 간다. 로그아웃은 다음
    // 수신 때 한다. 오류: 서버가 아니거나 그 번호의 참가한 사람이 없으면 NotFound.
    Result<void> TryKick(uint32 connectionId, StringView text = {}) noexcept;

    // 형태, 월드, 속도, 접속자를 여러 줄로 적는다(net.status). 오류: OutOfMemory.
    Result<void> DescribeStatus(StringBuilderBase& out) noexcept;

    // 클래스의 복제 schema를 여러 줄로 적는다(net.schema). typeName은 타입의 도구 이름이다.
    // 접속하지 않아도 된다. 없는 타입이거나 복제할 수 없으면 그 이유를 적고 성공한다. 오류:
    // OutOfMemory.
    Result<void> DescribeSchema(StringView typeName, StringBuilderBase& out) const noexcept;

    // 복제를 들여다본다(Docs/Design/GameNetworking 6.42–6.44절). 서버나 접속한 클라이언트의 World가
    // 없으면 그렇게 적고 성공한다. 연결 번호는 NetPlayer::ConnectionId이고 0이면 주지 않은 것이다.
    // 서버에서만 줄 수 있다. 공통 오류: OutOfMemory.

    // 객체 하나의 설정과 값, 연결마다 아는 정도(서버), 기다리는 까닭(클라이언트)을 적는다
    // (net.object). target은 번호("12", "#12.3")이거나 Actor의 표시 이름이나 클래스 이름이다.
    // 큰따옴표로 묶으면("\"12\"") 수로 보여도 이름이다. 이름이 여럿이면 목록을, 복제하지 않는
    // Actor면 그 까닭을 적는다.
    //
    // 사용 예:
    //   StringBuilder<> text(allocator);
    //   host.DescribeObject("Main Door", 0, text);
    Result<void> DescribeObject(StringView target, uint32 connectionId,
                                StringBuilderBase& out) noexcept;
    // 아래 넷은 누가 무엇을 왜 받는지다(7.31절). 서버만 안다. 클라이언트면 그렇게 적는다.

    // 객체를 왜 받거나 받지 않는지를 적는다(net.why). target은 DescribeObject와 같다. 연결을 주면
    // 막는 것과 가깝게 하는 것을 모두, 보내는 일이 어디까지 갔는지와 그 연결의 시점과 함께 적고,
    // 0이면 연결마다 결론만 적는다.
    //
    // 사용 예:
    //   host.DescribeWhy("Main Door", 3, text);
    Result<void> DescribeWhy(StringView target, uint32 connectionId,
                             StringBuilderBase& out) noexcept;
    // 연결이 받는 것을 클래스와 까닭마다 세고, 막힌 까닭마다의 수, 가장 오래 기다린 것, 최근에 들고
    // 난 것을 적는다(net.scope). 객체를 아직 모를 때 여기서 시작한다.
    Result<void> DescribeScope(uint32 connectionId, StringBuilderBase& out) noexcept;
    // 거리로 거르는 Actor가 격자에 어떻게 퍼졌는지를 적는다(net.grid). 한곳에 몰렸거나 반경이 너무
    // 큰 것을 찾는다.
    Result<void> DescribeGrid(StringBuilderBase& out) noexcept;
    // 사용자 필터(AddFilter)마다 쓰는 Actor와 물은 수, 한 번에 걸린 시간을 적는다(net.filters).
    Result<void> DescribeFilters(StringBuilderBase& out) noexcept;
    // 이 World에서 복제할 수 있는 클래스를 한 줄씩 적는다(net.schemas).
    Result<void> DescribeSchemas(StringBuilderBase& out) noexcept;
    // 지난 1초에 가장 많이 보낸 것을 적는다(net.top). view는 "schemas", "objects", "fields"다. 뒤의
    // 둘과 연결을 준 것은 net.stats.fields를 켠 뒤에 있다. 오류: 다른 view면 InvalidArgument.
    Result<void> DescribeTraffic(StringView view, uint32 connectionId,
                                 StringBuilderBase& out) noexcept;
    // 이 World가 시작한 뒤 RPC마다 보낸 수, 돈 수, 버린 수와 까닭, byte를 많은 것부터
    // 적는다(net.rpcs). name을 주면 이름이 그것으로 시작하는 RPC마다 까닭별 수와 지금 남아 있는
    // 흐름, 기다리는 까닭까지 적는다.
    //
    // 사용 예:
    //   host.DescribeRpcs("", text);
    //   host.DescribeRpcs("Door::Open", text);
    Result<void> DescribeRpcs(StringView name, StringBuilderBase& out) noexcept;
    // 받았거나 그 연결이 받았어야 할 상태를 NetHostDesc::stateDirectory에 파일로 쓰고 경로를 적는다
    // (net.dump_state). 서버와 클라이언트의 파일은 앞의 세 줄만 다르면 같은 상태다. 쓰지 못하면 그
    // 까닭을 적고 성공한다.
    Result<void> DumpState(uint32 connectionId, StringBuilderBase& out) noexcept;

    // 서버가 쓴 prefab 가운데 이 클라이언트가 읽는 중인 것과 쓸 수 없는 것을 적는다(net.assets).
    // 오류: out의 것.
    Result<void> DescribeAssets(StringBuilderBase& out) noexcept;

    // 복제하는 Actor가 놓인 레벨을 적는다(net.levels). target이 비면 레벨마다의 상태다. 서버는
    // 연결마다 어디까지 아는지도 적는다. 연결 번호를 주면 그 연결의 것만 적는다. target이 레벨의
    // 이름이나 key면 그 명단을 차례대로 적는다. 두 쪽의 명단이 다르면 접속이 ContentMismatch로
    // 끝나고, 두 쪽 모두 이 명단을 NetHostDesc::stateDirectory에 파일로 남긴다.
    //
    // 사용 예:
    //   host.DescribeLevels("", 0, text);
    //   host.DescribeLevels("Cell_1", 0, text);
    Result<void> DescribeLevels(StringView target, uint32 connectionId,
                                StringBuilderBase& out) noexcept;

    // 플레이어의 PlayerController·PlayerState·Pawn과 GameState가 이어진 상태를 적는다(net.player).
    // 서버는 접속자마다, 연결 번호를 주면 그 접속자만 적는다. 클라이언트는 자기 것을 적고, 받은
    // 것과 게임이 아는 것이 다르면 그 차이도 적는다. 계정은 적지 않는다.
    Result<void> DescribePlayers(uint32 connectionId, StringBuilderBase& out) noexcept;

    // 접속한 서버의 콘솔에서 line을 돌려 달라고 한다(net.server.exec). 서버는 이 계정의 권한을 보고
    // 돌리고, 출력을 로그로 돌려준다. 보냈는지, 보내지 않았으면 왜인지를 out에 쓴다. 오류: out의
    // 것.
    //
    // 사용 예:
    //   StringBuilder<> text(allocator);
    //   host.SendServerLine("net.kick 3 Too many team kills", text);
    Result<void> SendServerLine(StringView line, StringBuilderBase& out) noexcept;

    // 서버의 net.tick.* 통계를 읽을 곳이다. tick마다 부른다. null이면 뗀다. context는 NetHost보다
    // 오래 살거나 먼저 뗀다. DedicatedServer가 부르므로 스스로 루프를 돌리는 서버만 쓴다.
    void SetTickStatsSource(NetTickStatsSource source, void* context) noexcept;

    // 지금 세션이다. 없으면 null이다. 포인터를 남기지 않는다.
    NetSessionServer* ServerSession() noexcept;
    NetSessionClient* ClientSession() noexcept;

    // 서버 World의 복제다. 서버가 아니거나 World가 없거나 끝나고 있으면 null이다. 포인터를 남기지
    // 않는다. 복제 그룹을 만들고 상태를 읽는 데 쓴다. 등록과 해제, 연결, 소유자는 NetHost가
    // 한다(Actor::SetReplicated·SetOwner를 쓴다).
    //
    // 사용 예:
    //   NetServerReplication& replication = *host.ServerReplication();
    //   auto red = replication.AddGroup("RedTeam");
    //   const uint32 link = host.ReplicationLinkOf(player.ConnectionId());
    //   replication.SetGroupMember(red.Value(), link, true);
    NetServerReplication* ServerReplication() noexcept;
    // actor를 이 그룹에 든 연결에만 보낸다. null이면 풀어 준다. 거기에 붙은, 스스로는 복제하지 않는
    // prefab의 Actor도 따라간다. actor가 없어질 때까지 남으므로 만들자마자 정할 수 있고, 복제를
    // 껐다 켜도 그대로다. NetServerReplication의 것을 바로 부르면 그렇지 않다. 오류:
    // ServerReplication이 null이면 NotReady, 살아 있는 Actor가 아니면 NotFound, 없는 그룹이면
    // InvalidArgument, OutOfMemory.
    //
    // 사용 예:
    //   auto flag = world.SpawnActor<Flag>();
    //   host.SetActorGroup(flag.Value(), red.Value()); // 빨간 편에게만 보인다
    //   host.SetActorGroup(flag, {});
    Result<void> SetActorGroup(ObjectHandle actor, NetGroupId group) noexcept;
    // 그룹을 없앤다. 오류: ServerReplication이 null이면 NotReady, 없는 그룹이면 InvalidArgument,
    // 쓰는 Actor나 필드가 남았거나, 붙은 것이 아직 풀리지 않았으면(메모리가 없거나 붙은 곳의 등록을
    // 기다린다) Busy다. 다음 송신 뒤에 다시 부른다. 없어지는 중인 Actor도 OnDestroy가 끝날 때까지는
    // 쓰는 것이다. 그 안에서 부른 RPC가 이 그룹에 간다. 그래서 마지막 Actor의 OnDestroy에서 부르면
    // Busy다.
    Result<void> RemoveGroup(NetGroupId group) noexcept;

    // source를 받는 연결은 target이 멀어도 받는다. 거리만 이긴다. 그룹, OwnerOnly, 게임이 더한
    // 필터, 올리지 않은 레벨이 막는 것은 여전히 가지 않는다. 등록하지 않은 Actor도 되고, 복제를
    // 껐다 켜도 남는다. 어느 한쪽이 없어지거나 World가 끝나면 함께 없어진다. 레벨을 다시 올리거나
    // Actor를 재생성하면 새 Actor이므로 다시 더한다.
    //
    // 누가 받는지는 source가 정한다. 한 사람에게만 보이려면 그 사람의 PlayerController를 source로
    // 쓴다. Pawn을 쓰면 그 Pawn을 보는 적에게도 target이 간다.
    //
    // 이미 있으면 성공이다. 오류: ServerReplication이 null이면 NotReady, 어느 쪽이든 살아 있는
    // Actor가 아니면 NotFound, 둘이 같으면 InvalidArgument, source의 것이
    // 16개(NetMaxInterestTargets)를 넘으면 CapacityExceeded, OutOfMemory.
    //
    // 사용 예:
    //   host.AddDependency(myController, partyMember); // 파티원은 멀어도 보인다
    //   host.RemoveDependency(myController, partyMember);
    Result<void> AddDependency(ObjectHandle source, ObjectHandle target) noexcept;
    // 없으면 아무것도 하지 않는다.
    void RemoveDependency(ObjectHandle source, ObjectHandle target) noexcept;
    // 접속자가 볼 자리를 더한다. 그 둘레의 Spatial Actor도 그 접속자에게 간다. 카메라가 보는 대상과
    // 조종하는 Pawn은 저절로 들어 있으므로, 서버가 모르는 것만 더한다: 감시 카메라 화면,
    // 클라이언트만 바꾼 카메라. 접속자마다 NetMaxAddedViews개까지다. actor면 그 눈의 위치를
    // 따라가고, actor가 없어지면 시점도 없어진다. 접속이나 World가 끝나도 없어진다. 오류: 서버의
    // World가 없으면 NotReady, 그런 접속자나 actor가 없으면 NotFound, 루트가 없는 actor나 유한하지
    // 않은 자리면 InvalidArgument, 넘으면 CapacityExceeded.
    //
    // 사용 예:
    //   auto view = host.AddView(player.ConnectionId(), securityCamera);
    //   ...
    //   host.RemoveView(view.Value()); // 화면을 껐다
    Result<NetViewId> AddView(uint32 connectionId, ObjectHandle actor) noexcept;
    Result<NetViewId> AddView(uint32 connectionId, const Vec3d& place) noexcept;
    // 더한 시점을 옮긴다. actor를 따라가던 것에 자리를 주면 그 자리에 멈춘다. 오류: AddView와 같다.
    // 없어진 view면 NotFound다.
    Result<void> SetView(NetViewId view, ObjectHandle actor) noexcept;
    Result<void> SetView(NetViewId view, const Vec3d& place) noexcept;
    // 이미 없어진 view면 아무것도 하지 않는다.
    void RemoveView(NetViewId view) noexcept;

    // --- 게임이 정하는 필터와 우선순위(Docs/Design/GameNetworking 7.25–7.27절) ---
    // 서버를 열기 전에도 되고 World가 바뀌어도 남는다. NetFilter와 NetPrioritizer의 함수 안에서
    // 그룹, 의존, 시점, 필터, 우선순위를 바꾸거나 TryKick을 부르면 프로세스를 끝낸다.

    // Actor가 고를 필터를 더한다(ActorReplication::filterName). filter는 RemoveFilter까지 살아
    // 있어야 한다. 그 이름을 이미 쓰는 Actor에는 다음 송신에 묻는다. 오류: 빈 이름이거나
    // SlicePasses가 1–NetMaxSlicePasses 밖이면 InvalidArgument, 이미 있는 이름이면 AlreadyExists,
    // OutOfMemory, 게임이 끝났으면 NotReady.
    //
    // 사용 예(같은 팀에만 보인다. 0은 정하지 않은 것이다):
    //   class TeamFilter final : public net::NetFilter {
    //       bool Allows(const net::NetFilterConnection& connection,
    //                   const net::NetFilterObject& object) const noexcept override {
    //           return object.filterData != 0 && object.filterData == connection.filterData;
    //       }
    //   };
    //   host.AddFilter(teamName, teamFilter_);                   // 게임이 시작할 때
    //   host.SetFilterData(player.ConnectionId(), teamNumber);   // 팀을 정했다
    //   marker.SetReplicationFilter(NetFilterKind::Custom, teamName);
    //   marker.SetReplicationFilterData(teamNumber);
    Result<void> AddFilter(Name name, const NetFilter& filter) noexcept;
    Result<void> AddFilter(Name name, const NetFilter&& filter) = delete;
    // 필터를 뺀다. 돌아오면 바로 지워도 된다. 그 이름을 쓰는 Actor는 다시 더할 때까지 소유한
    // 연결에만 간다. 없는 이름이면 아무것도 하지 않는다.
    void RemoveFilter(Name name) noexcept;
    // 필터에 줄 접속자(NetPlayer::ConnectionId)의 값이다. 처음은 0이고 접속이 끝날 때까지 남는다.
    // 아직 World에 들지 않은 접속자에게도 된다. 같은 값이어도 그 접속자의 것을 모두 다시 묻는다.
    // 오류: 그런 접속자가 없으면 NotFound.
    Result<void> SetFilterData(uint32 connectionId, uint32 data) noexcept;
    // actor를 그것을 소유한 플레이어가 조종하는 묶음에 더한다. 그러면 그 플레이어의 입력으로 Pawn과
    // 같은 스텝에서 돈다. 든 무기처럼 Pawn이 아니면서 함께 예측할 Actor에 쓴다. 서버에서 부른다.
    // 없어지거나 뺄 때까지 남고, 소유자가 바뀌면 새 소유자의 묶음으로 간다. 소유한 플레이어가
    // 없는 동안에는 서버가 정하는 다른 Actor처럼 돈다. 그 플레이어에게 복제되는 Actor여야 한다.
    // 이미 더했으면 아무것도 하지 않는다. 오류: 살아 있는 Actor가 아니면 NotFound, 서버의 World가
    // 없으면 NotReady, OutOfMemory.
    //
    // 사용 예:
    //   weapon.SetOwner(pawn);
    //   host.AddToPredictionGroup(weapon.Handle());
    Result<void> AddToPredictionGroup(ObjectHandle actor) noexcept;
    // 더하지 않았으면 아무것도 하지 않는다.
    void RemoveFromPredictionGroup(ObjectHandle actor) noexcept;
    // 무엇부터 보낼지 정하는 것을 바꾼다. 뺄 때까지 살아 있어야 한다. null이면 엔진의 식이다.
    void SetPrioritizer(const NetPrioritizer* prioritizer) noexcept;

    // 접속자(NetPlayer::ConnectionId)의 NetServerReplication 연결 번호다. 없으면 0이다.
    uint32 ReplicationLinkOf(uint32 connectionId) const noexcept;

    // 서버에서 받은 World의 복제다. 접속이 끝나도 그 World가 끝날 때까지 있다. 없으면 null이다.
    const NetClientReplication* ClientReplication() const noexcept;

private:
    friend class NetInstanceSubsystem;
    // 시험이 받은 World의 에셋을 대신 답한다(Private/NetHostTestAccess.h — Tests/ 전용).
    friend struct detail::NetHostTestAccess;

    Result<void> Initialize(GameInstance& game) noexcept;
    void Deinitialize(GameInstance& game) noexcept;
    Result<void> OpenWorld(GameInstance& game, World& world, const MapDesc& map) noexcept;
    void EndWorld(World& world) noexcept;
    void CloseWorld(GameInstance& game, World& world) noexcept;
    void Tick(GameInstance& game) noexcept;

    static Result<void> RunReceive(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunStarted(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunReconcile(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunInterpolate(World& world, const TickContext& context,
                                       void* user) noexcept;
    static Result<void> RunStepBegin(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunSend(World& world, const TickContext& context, void* user) noexcept;

    // 필터나 우선순위가 부르는 중이면 끝낸다. 세션만 바꾸는 함수는 복제를 지나지 않는다.
    void RequireNotSending() noexcept;
    void FinishClient(GameInstance& game) noexcept;
    void EndReceiver() noexcept;
    // net.connect가 있으면 접속한다. 기본 맵을 연 뒤 한 번이다.
    void ConnectAtStart() noexcept;
    void UnbindCommands() noexcept;
    void NotifyState() noexcept;

    UniquePtr<NetHostShared> shared_;
    UniquePtr<NetServerHost> server_;
    UniquePtr<NetClientHost> client_;
    // 서버의 World가 있는 동안이다. 접속보다 오래 산다.
    UniquePtr<NetWorldReceiver> receiver_;
    // 취소했지만 아직 이름 서버를 기다리는 일이다.
    Array<UniquePtr<NetClientJob>> abandoned_{NetAllocator()};
    // 엔진 단계를 등록한 World다.
    World* world_ = nullptr;
    NetHostState reportedState_ = NetHostState::Offline;
    bool ticked_ = false;
    // 접속이 끝났지만 아직 알리지 않았다.
    bool clientEnded_ = false;
};

} // namespace rocks::net
