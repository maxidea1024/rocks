#pragma once

#include "NetActorDependencies.h"
#include "NetComponentWriter.h"
#include "NetInterestSource.h"
#include "NetOwnerTree.h"
#include "NetPlacedValues.h"
#include "NetPlacedObjects.h"
#include "NetPlacedParts.h"
#include "NetPlacementSource.h"
#include "NetPlacementWriter.h"
#include "NetReplicatedTypes.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetLevelRoster.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateText.h>
#include <World/ActorObserver.h>
#include <World/ActorReplication.h>
#include <World/WorldTypes.h>

namespace rocks::net {

// 서버 World 하나의 복제다(Docs/Design/GameNetworking 6.23절). World의 Actor 알림을 듣고
// NetServerReplication에 등록하고 푼다. 세션은 모른다. 연결은 NetServerHost가 넘긴다.
//
// 게임 스레드에서만 쓴다. World보다 먼저 없앤다. 없앤 뒤에는 World의 알림을 받지 않는다.
//
// 사용 예:
//   NetWorldReplication replication(world, &stats);
//   if (auto opened = replication.TryOpen({}); !opened) { return opened; }
//   auto connection = replication.AddConnection(link.NextPacketNumber());
//   ...
//   // 송신 때마다
//   replication.Prepare();
//   replication.SyncPlayer(connection.Value(), controller, pawn);
//   replication.Capture(tick, {.nowMs = now, .tickMs = 16.7});
//   replication.SendMessages(connection.Value(), sender);
//   // 그다음 세션의 송신이 WriteState를 부른다
class ROCKS_NETGAME_API NetWorldReplication {
public:
    // stats는 이것보다 오래 산다. 없으면 세지 않는다.
    NetWorldReplication(World& world, NetStatBlock* stats) noexcept;
    ~NetWorldReplication() noexcept;
    NetWorldReplication(const NetWorldReplication&) = delete;
    NetWorldReplication& operator=(const NetWorldReplication&) = delete;

    // 한 번 부른다. 이미 시작한 Actor는 다음 Prepare가 등록한다. 레벨에 놓인 Actor는 이 뒤에 올린
    // 레벨의 것만 복제한다. 그래서 맵을 올리기 앞에 부른다. 오류: NetReplicatedTypes::TryBuild,
    // NetServerReplication::TryInitialize, World::AddActorObserver, World::AddLevelListener의 오류.
    // 실패하면 없앤다.
    Result<void> TryOpen(const NetServerReplicationDesc& desc) noexcept;

    // NetServerReplication의 같은 이름 함수다. 오류: 그 오류와 OutOfMemory.
    Result<uint32> AddConnection(uint64 firstPacket) noexcept;
    void RemoveConnection(uint32 connection) noexcept;

    // 연결의 PlayerController와 그 Pawn이다. 없으면 null이다. 송신마다 부른다. 바뀐 것만 적고,
    // 메모리가 없어 못 적은 것은 다음에 다시 한다.
    // predicted는 함께 예측하는 다른 Actor들이다. NetMaxControlledObjects개까지 쓴다.
    void SyncPlayer(uint32 connection, ObjectHandle controller, ObjectHandle pawn,
                    Span<const ObjectHandle> predicted = {}) noexcept;

    // actor를 이 그룹에 든 연결에만 보낸다. 붙은 것의 배치도 다시 정하므로 NetServerReplication의
    // 것 대신 이것을 부른다. 아직 등록하지 않았으면 등록할 때 쓴다. 딸린 것은 붙은 곳이 없을 때
    // 쓴다. 오류: 살아 있는 Actor가 아니면 NotFound, 없는 그룹이면 InvalidArgument, OutOfMemory.
    Result<void> SetActorGroup(ObjectHandle actor, NetGroupId group) noexcept;
    // 그룹을 없앤다. 방금 푼 그룹을 딸린 것이 아직 따르고 있을 수 있으므로 NetServerReplication의
    // 것 대신 이것을 부른다. 오류: NetServerReplication::RemoveGroup의 오류. 딸린 것을 맞출
    // 메모리가 없었을 때와, 등록을 기다리는 것에 붙은 딸린 것이 앞의 그룹을 지키고 있을 때도
    // Busy다.
    Result<void> RemoveGroup(NetGroupId group) noexcept;

    // source를 받는 연결은 target도 거리와 무관하게 받는다(NetHost::AddDependency). 등록과 무관하게
    // 어느 한쪽이 없어질 때까지 남는다. 오류: NetActorDependencies::TryAdd의 것.
    Result<void> AddDependency(ObjectHandle source, ObjectHandle target) noexcept {
        return dependencies_.TryAdd(source, target);
    }

    void RemoveDependency(ObjectHandle source, ObjectHandle target) noexcept {
        dependencies_.Remove(source, target);
    }

    usize DependencyCount() const noexcept {
        return dependencies_.Count();
    }

    // 못 한 등록과 알림이 오지 않는 소유 변경을 처리한다. Capture 앞에 부른다.
    void Prepare() noexcept;
    // 움직인 Actor의 배치를 쓰고, 바뀐 상태를 읽고, 거리로 받을 연결을 정한다. 소유와 조종, 연결의
    // 시점과 고정(NetInterest::SetViews·SetPins)을 적은 뒤에 부른다. 실패해도 담긴 것은 보낼 수
    // 있다.
    void Capture(uint32 serverTick, const NetInterestPass& pass,
                 NetJobRunner* jobs = nullptr) noexcept;
    // 등록한 객체의 1/portion에서 표시 없이 바뀐 필드를 찾아 알린다(net.debug.verify_dirty). 0이면
    // 하지 않는다. Capture 뒤에 부른다.
    void VerifyDirty(uint32 portion) noexcept;

    // 등록하지 않은 actor가 왜 복제되지 않는지 한 구절로 쓴다(net.object).
    void WhyNotReplicated(ObjectHandle actor, StringBuilderBase& out) const noexcept;

    // 레벨마다 등록과 연결의 상태를 적는다(net.levels). 오류: out의 것.
    Result<void> DescribeLevels(const NetObjectTextOptions& options,
                                StringBuilderBase& out) const noexcept;

    // 내보낸 레벨의 명단(TryListLevels)이 그것을 마지막으로 읽은 뒤에 바뀌었을 수 있다. 처음에는
    // 참이다.
    bool HaveLevelsChanged() const noexcept {
        return levelsChanged_;
    }

    // 내보낸 레벨과 번호를 기다리는 레벨의 수, 더 나올 것이 없는지를 담는다(7.58절). 나머지 칸은
    // 그대로 둔다. 오류면 다시 불러야 한다: OutOfMemory.
    Result<void> TryListLevels(NetLevelRoster& out) noexcept;

    // 번호를 보내고 있는 레벨이다. 같은 레벨을 둘 올렸으면 이어진 쪽이다. 없으면 null이다.
    ObjectHandle FindReplicatedLevel(const Guid& key) const noexcept;

    // 이 연결이 올렸다고 한 레벨 가운데 이쪽이 아직 등록하는 중인 것이 있는지다. 곧 그 번호를
    // 보낸다. 이쪽에 없거나, 거절했거나, 번호의 자리를 기다리는 것은 세지 않는다. 언제 될지 모르기
    // 때문이다. name이 있으면 그런 레벨 하나를 적는다.
    bool IsRegisteringLevelOf(uint32 connection, StringBuilderBase* name = nullptr) const noexcept;

    // 레벨의 번호와 큰 레코드다. 레벨이 먼저다.
    void SendMessages(uint32 connection, NetMessageSender& sender) noexcept;
    bool WriteState(uint32 connection, NetPacketWriter& packet) noexcept;
    // NetServerReplication의 같은 이름과 같다. 연결을 쓰는 작업이 부르고, 송신이 끝나면
    // FinishWrites로 센 것을 합친다.
    bool WriteStateAs(uint32 worker, uint32 connection, NetPacketWriter& packet) const noexcept;
    bool WriteControlledAs(uint32 worker, uint32 connection, NetPacketWriter& packet,
                           usize reservedBytes) const noexcept;
    void FinishWrites() noexcept;

    NetServerReplication& Replication() noexcept {
        return replication_;
    }

    const NetServerReplication& Replication() const noexcept {
        return replication_;
    }

    // 등록하지 않은 object가 앞으로 등록될 수 있으면 그것이 속할 Actor이고, 아니면 null이다
    // (NetRpcOutboxHost::PendingRootOf). object는 Actor, component, 함께 복제할 객체다. 거의 언제나
    // 다음 Prepare까지 등록된다.
    ObjectHandle PendingRootOf(ObjectHandle object) noexcept;
    // 등록하지 않은 object에 앞으로 번호가 생길 수 있는지다. 딸린 Actor도 번호는 있다.
    bool WillHaveNumber(ObjectHandle object) noexcept;
    // object(Actor, component, 함께 복제할 객체)가 내리는 중인 Level의 것인지다.
    bool IsInLeavingLevel(ObjectHandle object) const noexcept;

    // 레벨에 저장된 객체의 이름이다. RPC 인자가 쓴다.
    NetPlacedDirectory& Placed() noexcept {
        return placed_;
    }

    const NetReplicatedTypes& Types() const noexcept {
        return types_;
    }

    // NetReplicatedTypes의 같은 이름 함수다.
    const SharedPtr<const NetCaptureNames>& CaptureNames() noexcept {
        return types_.CaptureNames();
    }

    // actor를 소유한 연결이다. 없거나 아직 등록하지 않았으면 0이다.
    uint32 OwnerConnectionOf(ObjectHandle actor) noexcept {
        return owners_.FindConnection(actor);
    }

    const NetOwnerTree& Owners() const noexcept {
        return owners_;
    }

    // 움직였지만 붙은 곳을 다시 찾지 않은 횟수다(MovedActor::isRelinked).
    uint64 FollowsSkipped() const noexcept {
        return followsSkipped_;
    }

    // NetPlacementWriter, NetComponentWriter, NetInterestSource의 SetReadsAtOnce다.
    void SetReadsAtOnce(bool atOnce) noexcept {
        placements_.SetReadsAtOnce(atOnce);
        componentStates_.SetReadsAtOnce(atOnce);
        interestSource_.SetReadsAtOnce(atOnce);
    }

    const NetInterestSource& InterestSource() const noexcept {
        return interestSource_;
    }

    NetPlacementWriter& Placements() noexcept {
        return placements_;
    }

    const NetComponentWriter& Components() const noexcept {
        return componentStates_;
    }

private:
    // 연결 하나에 마지막으로 적은 값이다.
    struct PlayerLink {
        ObjectHandle controller{};
        // 이 연결이 조종하게 한 것들이다.
        NetObjectId controlled[NetMaxControlledObjects + 1] = {};
        uint32 controlledCount = 0;
    };

    // 편입을 끝낸, 명단이 있는 Level 하나다.
    struct PlacedLevel {
        ObjectHandle level{};
        NetServerLevelId id{};
        // 등록할 때까지 기다리는 동안 다시 계산하지 않는다.
        NetLevelFacts facts;
        // 여기까지 등록했거나 끝난 것으로 적었다.
        uint32 nextMember = 0;
        usize nextRemoved = 0;
        bool published = false;
        bool refused = false;
        bool toldFull = false;
        // 번호가 모자라 켜지 못한 Actor가 있다. 다음 Prepare가 이 레벨만 다시 맞춘다.
        bool resync = false;

        // 번호의 자리가 나기를 기다린다. 언제 날지 모른다.
        bool WaitsForRoom() const noexcept {
            return toldFull && id.IsNull() && !refused;
        }
    };

    // 등록하지 않은 채 없어진, 레벨에 놓인 Actor다. 클라이언트의 것도 없애야 한다.
    struct GoneActor {
        ObjectHandle level{};
        Guid entity{};
        // 재생성하느라 끝난 것이면 그 Actor다. 새 Actor가 생기지 않았을 때만 알린다.
        ObjectHandle regenerated{};
    };

    // prefab마다, 까닭마다 한 번 알린 거절이다.
    struct PrefabTold {
        Guid prefab{};
        // prefab을 모를 때의 World::GetActorLedgerEntry다.
        uint32 entry = 0;
        // WhyPrefabRefused가 준 글이다. 사라지지 않는다.
        StringView why{};

        bool operator==(const PrefabTold&) const noexcept = default;
    };

    static void OnActor(void* context, World& world, const ActorNotice& notice) noexcept;
    static void OnLevel(void* owner, World& world, ObjectHandle level, LevelChange change) noexcept;

    // --- 레벨에 놓인 Actor(NetWorldReplicationLevels.cpp) ---

    PlacedLevel* FindLevel(ObjectHandle level) noexcept;
    const PlacedLevel* FindLevel(ObjectHandle level) const noexcept;
    // 편입을 끝낸 level의 등록을 시작한다. 명단이 없으면 아무것도 하지 않는다.
    void AddLevel(ObjectHandle level) noexcept;
    void RemoveLevel(ObjectHandle level) noexcept;
    void RescanLevels() noexcept;
    // 메모리나 번호가 없어 멈춘 등록을 잇는다.
    void AdvanceLevels() noexcept;
    void AdvanceLevel(PlacedLevel& entry) noexcept;
    // 보내기 시작한 level의 Actor마다 등록과 바라는 복제가 다르면 맞춘다.
    void SyncLevel(ObjectHandle level) noexcept;
    Result<void> TryAddLevel(PlacedLevel& entry) noexcept;
    // 이 레벨을 복제하지 않는다. 다시 올려야 풀린다.
    void RefuseLevel(PlacedLevel& entry, StringView why, ErrorCode error) noexcept;
    // 구성원 하나를 등록하거나 끝난 것으로 적는다. 다음에 다시 해야 하면 거짓이다.
    bool RegisterMember(PlacedLevel& entry, uint32 member) noexcept;
    // 번호가 모자란다고 레벨마다 한 번 알린다.
    void ReportFull(PlacedLevel& entry) noexcept;
    // 명단의 자리다. 명단에 없으면 NetLateMemberDesc::NotInRoster다.
    uint32 MemberOf(ObjectHandle level, const Guid& entity) const noexcept;
    // 등록한 레벨의 Actor에 복제를 켰다.
    void RegisterPlaced(ObjectHandle actor) noexcept;
    Result<void> StartPlaced(const PlacedLevel& entry, ObjectHandle actor, uint32 member,
                             bool late) noexcept;
    // 등록하지 않은 actor가 없어지거나 클라이언트에서만 없앤다. 클라이언트의 것도 없애야 하면
    // 적는다. 다음 Prepare가 알린다.
    void NoteGone(ObjectHandle actor, bool regenerated) noexcept;
    void SendGone() noexcept;
    // 알렸거나 알릴 까닭이 없어졌다. 거짓이면 다음에 다시 본다.
    bool TrySendGone(const GoneActor& gone) noexcept;

    // 놓인 actor의 저장된 값을 담아 둔다. 담지 못하면 그 Actor는 언제나 보낸다.
    void KeepPlaced(ObjectHandle actor) noexcept;
    // World가 저장된 연결로 referrer의 path 자리를 채우기 바로 앞이다. 복제하는 자리면 그 Actor는
    // 손댄 것이 된다. 언제나 채우게 한다.
    static bool OnEntityLink(void* owner, World& world, ObjectHandle referrer,
                             Span<const PathStep> path) noexcept;
    // 새로 등록한 구성원이 저장된 그대로인지 가린다. 배치와 상태를 쓴 뒤, BeginPass 바로 앞에
    // 부른다.
    void JudgePlaced() noexcept;

    // --- prefab으로 만든 Actor(NetWorldReplicationPrefabs.cpp) ---

    // prefab으로 만든 actor를 클라이언트가 만들 수 없는 까닭이다. 만들 수 있거나 prefab의 것이
    // 아니면 비어 있다.
    StringView WhyPrefabRefused(ObjectHandle actor) const noexcept;
    // actor를 다시 등록하지 않게 한다. prefab마다, 까닭마다 한 번 알린다. why는 사라지지 않아야
    // 한다.
    void RefusePrefab(ObjectHandle actor, StringView why) noexcept;
    // 클라이언트에 알릴 출처다. prefab으로 만든 것이 아니면 비어 있다. companion은 정하지 않는다.
    // 다음에 부를 때까지 유효하다. 오류: OutOfMemory.
    Result<NetObjectOrigin> OriginOf(ObjectHandle actor) noexcept;
    // 등록한 actor가 클라이언트에서 다르게 보일 까닭이 있으면 알린다. 기본 부분은 baseParts_다.
    void CheckPrefabActor(ObjectHandle actor) noexcept;
    // 레벨 인스턴스 안에 만든 actor가 SoftEntityId를 복제하는지 본다.
    void CheckEntityFields(ObjectHandle actor) noexcept;

    // --- 딸린 Actor(NetWorldReplicationCompanions.cpp) ---

    // 딸린 것으로 등록했는지다.
    bool IsCompanion(ObjectHandle actor) const noexcept {
        return replication_.IsCompanion(replication_.Find(actor));
    }

    // 딸린 것이 될 수 있는 actor를 줄에 넣는다. 될 수 없거나 아직 때가 아니면 아무 일도 하지
    // 않는다.
    void QueueCompanion(ObjectHandle actor) noexcept;
    // 줄에 넣는다. 메모리가 없으면 다음 Prepare가 모두 다시 본다.
    void Enqueue(ObjectHandle actor) noexcept;
    // actor를 스스로 복제하는 것으로 등록했다. 함께 만든 것 가운데 딸린 것을 줄에 넣는다.
    void NotePrefabReplicated(ObjectHandle actor) noexcept;
    // 줄에 있는 것을 등록한다. 못 한 것은 남는다.
    void AdvanceCompanions() noexcept;
    // 등록했거나 등록할 일이 없어졌으면 참이다. 딸린 것에 붙었으면 그것을 먼저 등록한다.
    bool TryAddCompanion(ObjectHandle actor) noexcept;
    // 남은 번호가 없다. 한 번 알리고 이 패스의 나머지를 미룬다.
    void NoteNumbersFull() noexcept;
    Result<void> RegisterCompanion(ObjectHandle actor) noexcept;
    // actor를 딸린 것에서 빼고 prefab마다, 까닭마다 한 번 알린다. why는 사라지지 않아야 한다.
    void RefuseCompanion(ObjectHandle actor, StringView why) noexcept;
    // 등록한 딸린 것을 World가 바라는 대로 맞춘다. 스스로 복제하기 시작했으면 바꿔 등록한다.
    void SyncCompanion(ObjectHandle actor, NetObjectId object) noexcept;
    // actor가 붙은 곳에서 위로 가며 처음 만나는, 스스로 복제하는 Actor다. 아직 등록되지 않은
    // 것일 수 있다. 그런 것이 없으면 루트끼리 이어진 맨 위의 딸린 것(등록을 기다리는 것도
    // 든다)이고, 그것도 없으면 null이다.
    ObjectHandle LeaderOf(ObjectHandle actor) const noexcept;
    // 딸린 것으로 등록되었거나 등록될 것인지다.
    bool IsOrBecomesCompanion(ObjectHandle actor) const noexcept;
    // 복제를 켰고 등록될 길이 있는지다. 끝내는 중인 것(stopping_)도 참이다.
    bool CanReplicate(ObjectHandle actor) const noexcept;
    // actor가 등록되지 않은 채 CanReplicate가 거짓이 되었다. 등록을 기다리던 딸린 것이 그 위의 것을
    // 따르게 한다.
    void NoteCannotLead(ObjectHandle actor) noexcept;
    // 딸린 actor를 받는 연결과 묶음을 붙은 곳의 것과 맞춘다. 바뀌었으면 참이다. 오류: OutOfMemory.
    Result<bool> FollowAudience(ObjectHandle actor, NetObjectId object) noexcept;
    // 묶음이 바뀌었는지다. 함께 뿌리가 된 것이 있으면 거기에 붙은 것도 다시 정하게 한다.
    bool NoteFollowed(const NetInterestSource::Followed& followed) noexcept;
    // 움직인 것 모두의 묶음(7.15절)과 딸린 것의 받는 연결을 맞춘다. 배치를 쓰기 앞에 부른다.
    // 메모리가 없어 못 한 것은 표시가 남아 다음에 다시 한다.
    bool FollowAudiences() noexcept;
    // 끝까지 맞췄으면 참이다. 못 맞추는 것은 딸린 것뿐이고 component의 배치는 딸린 것을 가리키지
    // 않는다. 그래도 그 패스는 앞에 쓴 것을 믿지 않는다.
    bool TryFollowAudiences() noexcept;
    // 디버그 빌드에서, 꺼낸 것 모두의 묶음과 받는 연결이 다시 구한 것과 같은지 본다. 다시 정하라고
    // 적는 곳이 빠지면 여기서 드러난다.
    void CheckFollowed() const noexcept;
    // 살아 있는데 복제를 잃은 것이 있으면 등록한 모든 Actor를 다시 정하게 한다. 거기에 붙은 것이
    // 무엇인지는 이미 알 수 없다.
    void RecheckAfterLoss() noexcept;
    // actor를 클라이언트에 남기며 끝내기 앞이다. LeaderOf가 actor인 딸린 것을 가장 아래의 것부터
    // 같은 방식으로 끝낸다.
    void StopCompanionsOf(ObjectHandle actor) noexcept;
    // component 아래의 것이다. component의 LeaderOf도 stopping_이어야 한다.
    void StopCompanionsUnder(ObjectHandle component) noexcept;
    // 등록하지 않은 actor가 딸린 것이 될 수 있으면 아직 아닌 까닭이고, 아니면 비어 있다.
    StringView WhyNoCompanion(ObjectHandle actor) const noexcept;

    // --- Actor ---

    NetValueContext Context() const noexcept;
    // actor의 등록을 World가 바라는 대로 맞춘다. 등록한 것이면 거르기만 다시 적는다.
    void SyncActor(ObjectHandle actor) noexcept;
    void Register(ObjectHandle actor) noexcept;
    // 다시 해도 같은 까닭으로 등록하지 못했다. 적고 알린다.
    void RefuseActor(ObjectHandle actor, ErrorCode error) noexcept;
    // baseParts_를 기본 부분으로 쓴다.
    NetObjectDesc DescOf(ObjectHandle actor, const ActorReplication& settings) noexcept;
    // 정하지 않았으면 null이다.
    NetGroupId GroupOf(ObjectHandle actor) const noexcept;
    void Unregister(ObjectHandle actor) noexcept;
    // 등록을 풀고 NetTransform과 상태 객체를 놓는다. 등록하지 않은 것이면 아무것도 하지 않는다.
    // withLevel이면 받는 쪽도 그 레벨을 내린다. 남은 RPC를 보내지 않는다.
    void EndObject(ObjectHandle actor, bool withLevel = false) noexcept;
    void StopObject(ObjectHandle actor) noexcept;
    // actor의 복제를 끝내고 클라이언트에 남긴다. 거기에 붙은 딸린 것도 함께 끝낸다. 등록한 적이
    // 없으면 클라이언트에 남을 것도 없으므로 딸린 것은 그 위의 것을 따른다.
    void LeaveOnClients(ObjectHandle actor) noexcept;
    // 정리 hook이 돌기 앞이다. 그 안에서 부른 RPC도 가도록 등록은 그대로 둔다.
    void OnEnding(ObjectHandle actor) noexcept;
    void OnEnded(ObjectHandle actor) noexcept;
    // 모든 component를 SyncComponent로 맞추고 게임이 더한 객체 가운데 아직 없는 것을 더한다.
    // 클래스가 선언한 component의 상태 객체를 메모리가 없어 만들지 못했으면 거짓이다. 다음
    // Prepare가 다시 한다.
    bool SyncParts(ObjectHandle actor, NetObjectId object) noexcept;
    // component와 그 상태 객체(NetComponentState)를 지금 설정대로 더하거나 뺀다. 둘은 같은 패스에
    // 더한다. 메모리가 없어 못 했으면 거짓이다.
    bool SyncComponent(ObjectHandle actor, NetObjectId object, ObjectHandle component) noexcept;
    void AddPart(ObjectHandle actor, NetObjectId object, ObjectHandle part) noexcept;
    void RemovePart(ObjectHandle part) noexcept;
    // 등록하지 않은 actor가 등록될 수 있는지다. 딸린 것은 아니다.
    bool MayRegister(ObjectHandle actor) noexcept;
    // 등록하지 않은 component가 actor의 부분이 될 수 있는지다.
    bool MayAddComponent(ObjectHandle actor, ObjectHandle component) noexcept;
    // object가 속한 Actor다. Actor면 자신이고, 없으면 null이다.
    ObjectHandle ActorOf(ObjectHandle object) const noexcept;
    // 부분 하나를 더하지 못했다. 다시 하면 될 수 있으면 다음 Prepare가 하게 하고 참이다. 아니면 한
    // 번 알린다.
    bool NoteRefusal(ObjectHandle actor, ObjectHandle part, ErrorCode error) noexcept;
    // 복제 필드가 있는데 표에 없는 타입을 한 번 알린다.
    void ReportUnlisted(const TypeLease& type) noexcept;
    // World의 Actor를 모두 다시 맞춘다.
    void Sweep() noexcept;
    // 위치를 복제하지 않는 Actor의 배치를 처음 한 번만 싣게 하고, 배치를 다시 쓰게 한다. 메모리가
    // 없으면 Sweep이 다시 한다. 등록하지 않은 Actor면 아무 일도 하지 않는다.
    void RestartPlacement(ObjectHandle actor) noexcept;
    // 설정대로 받을 연결을 정하는 값이다. 붙은 곳은 보지 않는다.
    NetObjectAudience AudienceOf(ObjectHandle actor, const ActorReplication& settings,
                                 uint32 owner) const noexcept;
    // Actor::SetReplicationFilterData가 같은 값을 다시 정했다.
    void AskFilterAgain(ObjectHandle actor) noexcept;
    // 클라이언트의 레벨에도 있지만 명단이 없어 가리킬 수 없는 Actor인지다.
    bool IsInUnknownLevel(ObjectHandle actor) const noexcept;
    // 등록할 수 없는 자리의 Actor면 한 번 알리고 참이다. 다시 묻지 않게 한다.
    bool IsUnsupported(ObjectHandle actor) noexcept;
    // 부분 하나를 뺀 까닭을 아직 알리지 않았는지다. 기억할 메모리가 없으면 다음에도 참이다.
    bool IsFirstRefusal(ObjectHandle part) noexcept;

    World& world_;
    NetStatBlock* stats_;
    NetReplicatedTypes types_;
    NetPlacedObjects placed_;
    NetServerReplication replication_;
    NetPlacementSource placementSource_;
    NetInterestSource interestSource_;
    uint64 followsSkipped_ = 0;
    // FollowAudiences가 끝까지 맞춘 때의 AudienceMarks다. 그 뒤로 바뀌었으면 붙은 것이 아직 모른다.
    uint64 followedMarks_ = 0;
    uint32 lostSeen_ = 0;
    NetPlacementWriter placements_;
    NetComponentWriter componentStates_;
    NetOwnerTree owners_;
    NetActorDependencies dependencies_;
    // 연결 번호 - 1의 자리다.
    Array<PlayerLink> players_;
    Array<NetBasePart> baseParts_;
    // SyncParts가 쓰는 자리다.
    Array<ObjectHandle> components_;
    // OriginOf가 쓰는 자리다.
    Array<uint32> removedParts_;
    // 등록에 실패해 복제하지 않는 Actor와 그 오류다. Actor가 끝나거나 다시 해 볼 때까지다.
    HashMap<ObjectHandle, ErrorCode> refused_;
    // SetActorGroup이 정한 것이다. 등록과 무관하게 Actor가 없어질 때까지 남는다.
    HashMap<ObjectHandle, NetGroupId> groups_;
    // 딸린 것으로 등록할 차례를 기다린다. queued_는 같은 것이다.
    Array<ObjectHandle> waiting_;
    HashSet<ObjectHandle> queued_;
    // LeaveOnClients가 끝내는 중인 것이다. World에는 이미 복제를 멈춘 것으로 적혀 있다.
    ObjectHandle stopping_;
    // 한 번 알린 것이다.
    Array<PrefabTold> toldPrefabs_;
    Array<PrefabTold> toldCompanions_;
    Array<Guid> toldCreated_;
    Array<Guid> toldOverridden_;
    Array<Guid> toldLoose_;
    Array<TypeId> toldEntityFields_;
    Array<TypeId> toldTypes_;
    Array<ObjectHandle> toldParts_;
    Array<PlacedLevel> levels_;
    Array<GoneActor> gone_;
    // gone_을 늘릴 메모리가 없을 때 쓴다.
    InlineArray<GoneActor, 32> spareGone_;
    // 놓인 Actor의 저장된 값이다. 그 레벨을 보내기 시작할 때까지 있다.
    HashMap<ObjectHandle, UniquePtr<NetPlacedValues>> kept_;
    // 다음 패스가 처음 상태를 담는 구성원이다.
    Array<ObjectHandle> fresh_;
    // 메모리가 없어 못 한 등록이 있다. 다음 Prepare가 모두 훑는다.
    bool sweep_ = true;
    // Sweep이 배치도 다시 시작해야 한다.
    bool restartPlacements_ = false;
    bool rescanLevels_ = true;
    // levels_나 rescanLevels_가 바뀌었다.
    bool levelsChanged_ = true;
    bool observing_ = false;
    bool listening_ = false;
    bool captureFailed_ = false;
    bool verifyFailed_ = false;
    bool toldPlaced_ = false;
    bool skipsUntouched_ = false;
    // TryAddCompanion이 번호나 메모리가 없어 실패했다.
    bool companionsFull_ = false;
    // 딸린 것이 번호를 기다린다고 알렸다.
    bool toldCompanionsWait_ = false;
    // 저장된 값을 담지 못한 적이 있다.
    bool lostKept_ = false;
};

} // namespace rocks::net
