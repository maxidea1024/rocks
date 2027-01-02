#pragma once

#include "NetPlacedObjects.h"
#include "NetPlacementTrack.h"
#include "NetPrefabStore.h"
#include "NetReplicatedTypes.h"
#include "NetUntouchedCheck.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/UniquePtr.h>
#include <NetGame/NetComponentState.h>
#include <NetGame/NetTransform.h>
#include <NetPrediction/NetInputPieces.h>
#include <NetReplication/NetClientLevels.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetMessageSender.h>
#include <NetReplication/NetObjectHost.h>
#include <World/ActorObserver.h>
#include <World/World.h>

namespace rocks::net {

// 클라이언트 World 하나의 복제다(Docs/Design/GameNetworking 6.24절). 서버의 상태를 읽어 World에
// Actor를 만들고 고치고 없앤다. 세션은 모른다. frame과 메시지는 NetClientHost가 넘긴다. 접속이
// 끝나도 World가 끝날 때까지 산다.
//
// 게임 스레드에서만, World의 hook 밖에서 부른다. World보다 먼저 없앤다. 받은 Actor는 World에
// 남는다.
//
// 사용 예:
//   NetWorldReceiver receiver(world);
//   if (auto opened = receiver.TryOpen(desc); !opened) { return opened; }
//   ...
//   // 세션이 State frame을 넘길 때
//   auto read = receiver.ReadState(reader, &stats);
//   // 수신 단계마다 한 번, 받은 것이 없어도
//   receiver.Settle(&stats, nowNs);
class ROCKS_NETGAME_API NetWorldReceiver final : private NetObjectHost {
public:
    explicit NetWorldReceiver(World& world) noexcept;
    ~NetWorldReceiver() noexcept;
    NetWorldReceiver(const NetWorldReceiver&) = delete;
    NetWorldReceiver& operator=(const NetWorldReceiver&) = delete;

    // 한 번 부른다. 오류: NetReplicatedTypes::TryBuild와 World::AddActorObserver의 오류,
    // OutOfMemory. 실패하면 없앤다.
    Result<void> TryOpen(const NetClientReplicationDesc& desc) noexcept;

    // NetClientReplication의 같은 이름 함수다. stats가 null이면 세지 않는다.
    Result<void> ReadState(NetBitReader& reader, NetStatBlock* stats) noexcept;
    Result<void> ReadMessage(Span<const uint8> message, NetStatBlock* stats) noexcept;

    // 못 만든 객체와 못 쓴 값을 다시 하고, 받은 켜짐·숨김의 효과를 지금 낸다. nowNs는
    // NetClientReplication::ApplyPending의 것이다. 세션이 끝난 뒤에도 같은 시계여야 한다.
    void Settle(NetStatBlock* stats, uint64 nowNs) noexcept;

    // 조종하지 않는 것을 보는 시각이다(9.25절). Settle 앞에 부른다. 이것이 있으면 새 자리를 바로
    // 놓지 않고 Interpolate가 그 시각의 자리에 놓는다. IsValid가 거짓이면 밀린 것을 이번 Settle이
    // 모두 놓고, 그 뒤로는 받은 대로 바로 놓는다.
    void SetView(const NetViewTime& view, const NetTrackSettings& settings) noexcept;
    // EngineStage::NetInterpolate에서 frame마다 부른다. elapsedSeconds는 앞의 것부터 지난 실제
    // 시간이다.
    void Interpolate(double elapsedSeconds) noexcept;

    // 자리가 밀려 있거나 아직 움직이는 객체의 수다.
    usize TrackedCount() const noexcept {
        return tracks_.Count();
    }

    // NetClientReplication의 같은 이름 함수다. 앞은 EngineStage::NetStarted에서 부른다.
    void RunRpcs(NetStatBlock* stats) noexcept;
    void EndRpcs(NetStatBlock* stats, NetRpcDrop why) noexcept;

    // 올리고 내린 레벨을 서버에 알리고, 서버가 다시 올리라고 한 레벨을 올린 곳에 부탁한다. 서버가
    // 이 World의 메시지를 받을 때부터, 수신 단계마다 Settle 뒤에 부른다. ready는 시작하는 데 필요한
    // 레벨을 다 올렸는지다(IsReadyToStart). 처음 참일 때 한 번만 서버에 알린다.
    void SendLevelReports(NetMessageSender& sender, bool ready) noexcept;

    // World가 시작했고, 이 연결의 PlayerController가 왔고, 그 둘레의 레벨을 다 읽었는지다(6.67절).
    // 앞의 것이 참이라고 알린 뒤로는 묻지 않고 참이다.
    bool IsReadyToStart() const noexcept;

    // 이것 없이는 접속을 이어 갈 수 없는 객체다(6.66절).
    enum class Essential : uint8 {
        None,
        GameState,
        PlayerController,
        PlayerState, // 이 연결의 것이다
    };

    // 그 가운데 만들지 못하고 포기한 첫 번째다. 까닭은 이미 Error로 남았다.
    Essential FailedEssential() const noexcept {
        return failedEssential_;
    }

    // controller의 PlayerState를 서버가 알렸지만 그 객체가 아직 이쪽에 없는지다.
    bool IsPlayerStateMissing(ObjectHandle controller) const noexcept;

    // 레벨에 저장된 객체의 이름이다. RPC 인자가 쓴다.
    NetPlacedDirectory& Placed() noexcept {
        return placedObjects_;
    }

    // NetClientReplication의 같은 이름 함수다.
    void SetApplyLog(bool on) noexcept {
        replication_->SetApplyLog(on);
    }

    // 서버가 쓴 prefab을 이만큼 읽고 있으면 알린다(net.repl.asset_wait_warn).
    void SetAssetWaitWarn(uint32 milliseconds) noexcept {
        assetWaitWarnMs_ = milliseconds;
    }

    // World의 AssetManager 대신 여기서 원형을 받는다(시험). source는 이것보다 오래 산다.
    void SetPrefabSource(NetPrefabSource& source) noexcept {
        prefabs_ = &source;
    }

    NetObjectId TakeMismatch() noexcept {
        return replication_->TakeMismatch();
    }

    void ReturnMismatch(NetObjectId id) noexcept {
        replication_->ReturnMismatch(id);
    }

    const NetClientReplication& Replication() const noexcept {
        return *replication_;
    }

    // 이쪽이 조종하며 루트를 옮기는 Actor다(NetSteppable::MovesRoot). 여기 있는 동안 서버의 월드
    // 자리를 따르지 않고, 빠지면 서버의 자리로 돌아간다. 스텝마다 부른다.
    // NetMaxInputMembers개까지다.
    void SetSelfMoved(Span<const ObjectHandle> actors) noexcept;

    // 예측을 바로잡을 때 쓴다(NetClientPrediction).
    NetClientReplication& PredictedReplication() noexcept {
        return *replication_;
    }

    // 서버가 이쪽에 만들게 한 Actor의 번호다. 그런 Actor가 아니거나 서버가 놓았으면 null이다.
    NetObjectId Find(ObjectHandle actor) const noexcept;

    // 서버가 놓아 이쪽에 남은 Actor인지다. 그 뒤로 이쪽 코드가 하는 일은 알리지 않는다.
    bool IsReleased(ObjectHandle actor) const noexcept;

    const NetReplicatedTypes& Types() const noexcept {
        return types_;
    }

    // NetReplicatedTypes의 같은 이름 함수다.
    const SharedPtr<const NetCaptureNames>& CaptureNames() noexcept {
        return types_.CaptureNames();
    }

    // 서버가 쓴 prefab 가운데 읽는 중인 것과 쓸 수 없는 것을 적는다(net.assets). 오류: out의 것.
    Result<void> DescribeAssets(StringBuilderBase& out) const noexcept {
        return prefabStore_.Describe(*replication_, out);
    }

    // 올린 레벨마다 상태를 적는다(net.levels). 오류: out의 것.
    Result<void> DescribeLevels(StringBuilderBase& out) const noexcept;
    // 받지 않은 actor가 왜 서버를 따르지 않는지 한 구절로 쓴다(net.object).
    void WhyNotReplicated(ObjectHandle actor, StringBuilderBase& out) const noexcept;

private:
    // 이쪽에 루트가 없어 놓지 못한 것이다. 둘이 같으면 자기의 루트다.
    struct RootlessPlace {
        ObjectHandle actor{};
        ObjectHandle rootless{};
    };

    // 딸린 것을 마지막으로 놓은 곳이다. 이쪽 객체로 적는다. 부모가 새로 생기면 번호가 같아도
    // 다르다.
    struct CompanionPlace {
        uint8 follows = 0;
        NetPlacementMode mode = NetPlacementMode::None;
        NetPlacementTarget target = NetPlacementTarget::Root;
        uint16 declared = 0;
        ObjectHandle parent{};
        ObjectHandle part{};
        Name socket{};

        static CompanionPlace Of(const NetPlacement& placement) noexcept;
        friend bool operator==(const CompanionPlace&, const CompanionPlace&) noexcept = default;
    };

    struct Received {
        // follows의 처음 값이다. 받은 값과 언제나 다르다.
        static constexpr uint8 NoFollows = 0xFF;

        NetObjectId id{};
        // 서버가 놓았지만 World에 적을 메모리가 없었다. 다음 Settle이 다시 한다.
        bool releasing = false;
        // 놓은 뒤에도 DropKeptParts까지 부분을 쥔다.
        bool keepsParts = false;

        // 아래는 배치다(NetWorldReceiverPlacement.cpp). 위치를 나르는 NetTransform이다.
        ObjectHandle transform{};
        // Spawn이 만들었거나 Bind가 이은 부분의 수다. 뒤의 것은 실행 중에 더한 것이다.
        uint32 baseParts = 0;
        // Bind가 이은, 레벨에 놓인 것이다. 처음에는 저장된 설정대로 움직인다.
        bool bound = false;
        // 아직 받은 구성에 맞추지 않았다(SettleSavedParts).
        bool settlesParts = false;
        // 서버가 만들고 없애기만 하는 것이다(NetObjectOrigin::companion). 처음 자리에 놓은 뒤로는
        // 이쪽이 움직인다.
        bool companion = false;
        CompanionPlace companionPlace;
        // Place를 마친 적이 있다.
        bool placed = false;
        // 붙을 곳이 오지 않아 서버가 끝낼 때의 월드 자리를 쓴다.
        bool usesFinalPlace = false;
        // 마지막으로 적용한 NetPlacement의 값이다.
        uint8 follows = NoFollows;
        uint8 teleports = 0;
        // 마지막으로 옮긴 루트와 그것을 붙인 component, 옮긴 뒤의 월드 자리, 그때의 서버 tick이다.
        ObjectHandle root{};
        ObjectHandle parent{};
        Vec3d location{};
        uint32 tick = 0;
        // 앞의 두 자리로 어림한 빠르기다(cm/s). 속도를 보내지 않고 옮기는 승강기에 쓴다.
        double speed = 0.0;
        // 마지막으로 놓은 표본이다. link는 지금 붙어 있는 모양이다.
        NetPlaceSample sample;
        // 받은 배치 그대로 놓았다. 잃은 대상 대신 루트에 붙인 것 따위면 거짓이고 보간하지 않는다.
        bool exact = false;
        // 조종이 끝났다. 다음에 놓을 때 지금 자리에서 이어 간다.
        bool resumes = false;
    };

    // NetTransform에서 읽은 것이다.
    struct ReceivedState {
        NetPlacement placement;
        Vec3d velocity{};
    };

    // 이쪽에 올라온 레벨 하나다. 명단이 있는 것만 적는다.
    struct ReceivedLevel {
        explicit ReceivedLevel(Allocator& allocator) noexcept : unreleased(allocator) {
        }

        ObjectHandle level{};
        // NetClientLevels의 번호다. 서버에 알리지 않을 레벨이면 0이다.
        uint32 serial = 0;
        // 번호를 받기 전에 서버가 놓았지만 World에 적을 메모리가 없던 구성원이다. 명단만큼 자리를
        // 잡아 둔다.
        Array<ObjectHandle> unreleased;
    };

    // 받은 배치가 가리키는 붙을 곳이다.
    struct Destination {
        // 지금 붙일 수 있다. 붙지 않는 배치면 언제나 참이다.
        bool ready = true;
        // 가리킨 component가 이쪽에 없고 오지도 않는다. component는 부모의 루트이거나 null이다.
        bool lost = false;
        // ready가 아니어도 알면 있다.
        ObjectHandle component{};
        // 부모 Actor의 번호다. 모르면 null이다.
        NetObjectId blocker{};
        // 아직 시작하지 않은 component에 붙으면 NetPlacementAnswer::blockerPart와 같은 번호다.
        // ready여도 있을 수 있다.
        uint32 blockerPart = 0;
    };

    // 붙을 곳이 자기 아래에 있을 때, 그 사이에 있는 것이다.
    struct CycleLink {
        // 서버가 정하지 않은 붙임이다. 붙을 곳에서 가장 가까운 것이고, 떼면 고리가 풀린다.
        ObjectHandle loose{};
        // 받은 배치와 다른 데 붙어 있는 객체다.
        NetObjectId misplaced{};
    };

    // 배치 부분(NetComponentState) 하나에서 읽은 것이다.
    struct ReceivedPart {
        ObjectHandle state{};
        // 이쪽에 없으면 null이다.
        ObjectHandle component{};
        // 복제 부분이 아니라 선언된 것으로 가리켰다.
        bool declared = false;
        NetPlacement placement;
        NetComponentShown shown;
    };

    // component 하나를 옮겨 본 결과다.
    enum class PartMove : uint8 {
        Done,  // 옮겼거나 할 일이 없다
        Waits, // 붙을 곳을 기다린다
        Failed // 메모리가 없다
    };

    Result<void> Spawn(const NetSpawnRequest& request, Span<ObjectHandle> parts) noexcept override;
    Result<NetFinishResult> FinishSpawn(NetObjectId id, ObjectHandle root) noexcept override;
    void Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept override;
    Result<ObjectHandle> SpawnSubobject(NetObjectId id, ObjectHandle root,
                                        TypeId type) noexcept override;
    Result<void> FinishSubobject(NetObjectId id, ObjectHandle root,
                                 ObjectHandle object) noexcept override;
    void DestroySubobject(NetObjectId id, ObjectHandle root, ObjectHandle object) noexcept override;
    void Detach(NetObjectId id, ObjectHandle root, bool keepsParts) noexcept override;
    void DropKeptParts(ObjectHandle root) noexcept override;
    bool HasStarted() const noexcept override;
    ObjectHandle FindPlaced(const NetPlacedObject& placed) const noexcept override;
    Result<void> Bind(NetObjectId id, const NetPlacedObject& placed, uint64 partsHash,
                      Span<ObjectHandle> parts) noexcept override;
    void Unbind(NetObjectId id, ObjectHandle root) noexcept override;
    void SetRole(NetObjectId id, ObjectHandle root, NetRole role, bool owned) noexcept override;
    void OnRoleChanged(NetObjectId id, ObjectHandle root, NetRole role,
                       bool owned) noexcept override;
    bool TakeSavedReference(ObjectHandle object, const Guid& field) noexcept override;
    NetObjectPhase PhaseOf(ObjectHandle root, ObjectHandle part) const noexcept override;
    bool WaitsToStart(ObjectHandle root, ObjectHandle part) const noexcept override;
    NetPlacementAnswer PlacementOf(NetObjectId id, ObjectHandle root) const noexcept override;
    bool Place(NetObjectId id, ObjectHandle root) noexcept override;
    bool Hold(NetObjectId id, ObjectHandle root) noexcept override;
    bool UseFinalPlace(NetObjectId id, ObjectHandle root) noexcept override;
    NetPartsPlaced PlaceParts(NetObjectId id, ObjectHandle root,
                              const NetFieldMask& parts) noexcept override;
    bool HasPlace(ObjectHandle object) const noexcept override;
    NetPlacementAnswer PartPlacementOf(NetObjectId id, ObjectHandle root,
                                       ObjectHandle object) const noexcept override;
    bool HoldParts(NetObjectId id, ObjectHandle root, const NetFieldMask& parts) noexcept override;
    void OnGivenUp(NetObjectId id, TypeId type, bool owned, ErrorCode error) noexcept override;

    static void OnActor(void* context, World& world, const ActorNotice& notice) noexcept;
    // 연결이 이 자리를 채워도 되는지다(World::SetEntityLinkFilter). 서버에서 받은 자리는 서버의
    // 값이 이긴다.
    static bool AllowsEntityLink(void* owner, World& world, ObjectHandle referrer,
                                 Span<const PathStep> path) noexcept;
    // 서버가 referrer의 path 자리를 정했는지다.
    bool HasServerValue(ObjectHandle referrer, Span<const PathStep> path) const noexcept;
    // 서버가 곧 놓을 Actor의 연결을 남길지다(World::DropActorEntityLinks). 서버가 정한 자리는 그
    // 값이 바로 이 대상을 기다리던 때만 남긴다.
    static bool KeepsEntityLink(void* owner, World& world, ObjectHandle referrer,
                                Span<const PathStep> path, const Guid& target) noexcept;
    // 번호를 이미 잊은 Actor의 연결을 남길지다. 복제하지 않는 자리의 것만 남긴다.
    static bool KeepsUnsentLink(void* owner, World& world, ObjectHandle referrer,
                                Span<const PathStep> path, const Guid& target) noexcept;
    // object를 가진 Actor의 번호다. 받은 것이 아니면 null이다.
    NetObjectId FindOwnerOf(ObjectHandle object) const noexcept;

    // 만든 Actor를 받은 것으로 적고 parts를 채운다.
    Result<void> Adopt(const NetSpawnRequest& request, ObjectHandle actor,
                       Span<ObjectHandle> parts) noexcept;

    // --- prefab으로 만든 Actor(NetWorldReceiverPrefabs.cpp) ---

    // request의 출처에서 Actor 하나를 만든다. 오류: NetPrefabSource::Find의 오류, 두 쪽의 prefab이
    // 다르면 TypeMismatch, 같은 Entity ID의 받은 Actor가 아직 있으면
    // AlreadyExists, OutOfMemory나 Busy,
    // DependencyFailed(알렸다).
    Result<ObjectHandle> SpawnFromPrefab(const NetSpawnRequest& request) noexcept;
    // 만든 actor의 기본 부분을 baseParts_에 모은다. 서버의 등록과 같은 순서다.
    Result<void> ReadBaseParts(const NetSpawnRequest& request, ObjectHandle actor) noexcept;

    // --- 레벨에 놓인 Actor(NetWorldReceiverLevels.cpp) ---

    static void OnLevel(void* owner, World& world, ObjectHandle level, LevelChange change) noexcept;
    ReceivedLevel* FindLevel(ObjectHandle level) noexcept;
    const ReceivedLevel* FindLevel(uint32 serial) const noexcept;
    // 편입을 마친 level을 알릴 것에 넣는다. 메모리가 없으면 표시만 남기고 RescanLevels가 다시 한다.
    void AddLevel(ObjectHandle level) noexcept;
    Result<uint32> TryAddLevel(ObjectHandle level) noexcept;
    void RemoveLevel(ObjectHandle level) noexcept;
    void RescanLevels() noexcept;
    // 앞에서 놓지 못한 구성원을 다시 놓는다.
    void ReleaseMembers() noexcept;
    // actor의 Level이 내려가는 중인지다. 그 안의 것이 없어지는 것은 알릴 일이 아니다.
    bool IsInLeavingLevel(ObjectHandle actor) const noexcept;
    // 저장된 component 가운데 서버가 더는 복제하지 않는 것을 이쪽 것으로 한다. 처음 상태를 쓴 뒤에
    // 한 번 한다.
    void SettleSavedParts(NetObjectId id, ObjectHandle root) noexcept;

    bool IsCompanion(ObjectHandle actor) const noexcept {
        const Received* entry = received_.Find(actor);
        return entry != nullptr && entry->companion;
    }

    // 딸린 것을 이미 placement대로 놓았는지다. 그 뒤로는 이쪽 게임이 옮기고 떼어도 그대로 둔다.
    static bool IsCompanionSettled(const Received& entry, const NetPlacement& placement) noexcept {
        return entry.companion && entry.placed &&
               entry.companionPlace == CompanionPlace::Of(placement);
    }

    // 이쪽이 없앤다. 게임이 없앤 것으로 알리지 않는다.
    void Discard(ObjectHandle actor) noexcept;
    void Release(ObjectHandle actor) noexcept;

    // 받은 배치를 읽는다. NetTransform을 잃었으면 거짓이다.
    bool ReadPlacement(const Received& entry, ReceivedState& out) const noexcept;
    // part는 placement가 있는 배치 부분의 번호다. 루트의 것이면 0이다.
    Destination FindDestination(NetObjectId id, usize part,
                                const NetPlacement& placement) const noexcept;
    // component에서 위로 가며 self를 만나기까지를 본다. 만나는 것을 먼저 확인하고 부른다.
    CycleLink InspectCycle(ObjectHandle component, ObjectHandle self) const noexcept;
    // component가 받은 배치에서 붙을 곳이다. 서버가 정하지 않는 것이면 거짓이다.
    bool FindWantedParent(ObjectHandle component, ObjectHandle& parent) const noexcept;
    // 붙을 곳이 준비된 self를 component 아래에 옮길 수 있는지다. self가 루트면 옮기지 않은 조상도
    // 본다.
    NetPlacementAnswer AskAbove(ObjectHandle component, ObjectHandle self,
                                bool isRoot) const noexcept;
    // 끝내기 전에 처음 자리와, 서버가 옮기는지를 정한다.
    void PrepareSpawn(NetObjectId id, ObjectHandle root) noexcept;
    // 루트를 받은 자리로 옮긴다. speed는 옮기기 전의 빠르기다. 다음에 다시 해야 하면 거짓이다.
    // moved는 받은 값대로 옮겼는지다. 참을 돌려주고도 거짓이면 이쪽에 루트가 아직 없다.
    bool MoveRoot(NetObjectId id, ObjectHandle actor, Received& entry,
                  const NetPlacement& placement, double speed, bool& moved) noexcept;
    // MoveTo에 넘기는 것이다.
    struct MoveRequest {
        // 배치 부분의 번호다. 루트면 0이다.
        usize part = 0;
        // 로그에 적을 객체다. 루트면 그 Actor다.
        ObjectHandle named{};
        ObjectHandle component{};
        // 앞의 자리와 이어지지 않는다.
        bool restarts = false;
        // 이보다 멀리 옮기면 이어진 이동으로 보지 않는다(cm).
        double reach = 0.0;
        // 옮긴 뒤 채운다. 붙인 component다.
        ObjectHandle parent{};
        // 받은 값대로 옮겼다. 참을 돌려주고도 거짓이면 제자리에 두었다.
        bool moved = false;
        // 가리킨 바로 그곳에 붙였다.
        bool exact = false;
    };
    // component를 받은 자리로 옮긴다. 다음에 다시 해야 하면 거짓이다.
    bool MoveTo(NetObjectId id, const NetPlacement& placement, MoveRequest& request) noexcept;
    // component가 placement와 다른 데 붙어 있으면 지금 자리에 두고 뗀다. 뗐으면 참이다.
    bool DetachMisplaced(NetObjectId id, usize part, ObjectHandle component,
                         const NetPlacement& placement) noexcept;

    // --- component의 배치(NetWorldReceiverParts.cpp) ---

    // part가 배치 부분이면 읽고 참이다.
    bool ReadPart(NetObjectId id, ObjectHandle root, usize part, ReceivedPart& out) const noexcept;
    // component의 자리를 나르는 배치 부분의 번호다. 없으면 0이다.
    usize FindPlacePart(NetObjectId id, ObjectHandle root, ObjectHandle component) const noexcept;
    // 이 객체의 부분 가운데 object의 번호다. 없으면 0이다.
    uint32 PartIndexOf(NetObjectId id, ObjectHandle object) const noexcept;
    NetPlacementAnswer AskPart(NetObjectId id, usize part,
                               const ReceivedPart& received) const noexcept;
    // 이쪽의 다른 것이 자리를 정하지 않는, 살아 있는 component의 배치인지다.
    bool IsPartPlaced(ObjectHandle root, const ReceivedPart& received) const noexcept;
    // parts 가운데 part보다 먼저 옮길 것이 있으면 그것이고, 없으면 part다. components는 부분의
    // 번호마다 그 자리를 받는 component다.
    usize FirstToMove(NetObjectId id, ObjectHandle root, usize part, const NetFieldMask& parts,
                      Span<const ObjectHandle> components) const noexcept;
    PartMove MovePart(NetObjectId id, ObjectHandle root, usize part,
                      NetPlacementAnswer& answer) noexcept;
    // 받은 보임과 켜짐이 앞에 받은 것과 다르면 쓴다. 게임 코드가 돌 수 있다.
    void WriteShown(const ReceivedPart& received) noexcept;
    // 끝내기 전에 선언된 component를 옮기고, 서버가 옮기는지를 정한다.
    void PrepareParts(NetObjectId id, ObjectHandle root) noexcept;
    // 상태 객체를 없애기 앞이다. 그 component는 이제 이쪽 것이다.
    void ReleasePart(ObjectHandle root, ObjectHandle state) noexcept;

    // --- 보는 시각의 자리(NetWorldReceiverView.cpp) ---

    NetPlaceSample SampleOf(NetObjectId id, const ReceivedState& state) const noexcept;
    // 새 배치를 줄에 넣어도 되는지다. 놓은 뒤로 이쪽이 떼거나 루트를 바꿨으면 거짓이다.
    bool CanTrack(ObjectHandle actor, const Received& entry,
                  const NetPlacement& placement) const noexcept;
    // sample을 줄에 넣으면 지금 옮길 것이 없는지다. Track의 답을 미리 본다.
    bool OnlyTracks(ObjectHandle actor, const Received& entry,
                    const NetPlaceSample& sample) const noexcept;
    // sample이 마지막으로 받아 둔 것보다 새것인지다. 아니면 다시 놓으라는 것이다.
    bool IsNews(ObjectHandle actor, const Received& entry,
                const NetPlaceSample& sample) const noexcept;
    // sample을 줄에 넣는다. 지금 그 배치로 옮겨야 하면 거짓이다.
    bool Track(ObjectHandle actor, const Received& entry, const NetPlaceSample& sample) noexcept;
    // 보는 시각이 마지막 배치에 닿았는데 붙은 모양이 그것과 다른지다.
    static bool IsRelinkDue(const Received& entry, const NetPlacementTrack& track) noexcept;
    // 마지막 배치로 옮긴 뒤다. 줄이 그 배치까지 있으면 이어 쓰고 아니면 없앤다.
    void KeepTrack(ObjectHandle actor, const Received& entry, bool mayKeep) noexcept;
    // resumes인 것을 놓은 뒤다. here는 놓기 전의 월드 자리다.
    void ResumeTrack(ObjectHandle actor, const Received& entry, const Transform& here) noexcept;
    // 밀린 것을 버리고 마지막으로 받은 자리에 놓는다. 밀린 것이 있는데 놓지 못했으면 거짓이다.
    bool FinishTrack(ObjectHandle actor) noexcept;
    // 줄의 자리로 옮긴다. 다 닿아 줄이 필요 없으면 참이다.
    bool ShowTrack(ObjectHandle actor, NetPlacementTrack& track, double elapsedSeconds) noexcept;
    // root를 붙은 모양은 그대로 두고 shown으로 옮긴다.
    Result<void> MoveShown(ObjectHandle root, const Received& entry,
                           const NetShownPlace& shown) noexcept;

    Result<Vec3d> LocationOf(ObjectHandle component) const noexcept;
    // 옮긴 자리를 적는다. restarts면 앞의 자리와 이어지지 않는다.
    void NoteSample(Received& entry, ObjectHandle root, ObjectHandle parent, const Vec3d& location,
                    bool restarts) noexcept;
    // 루트가 바뀐 Actor를 다시 옮기게 한다.
    void RequestRerooted() noexcept;
    // actor의 배치가 rootless에 루트가 생기기를 기다린다. 메모리가 없으면 거짓이다.
    bool NoteRootless(ObjectHandle actor, ObjectHandle rootless) noexcept;

    StringView TypeNameOf(ObjectHandle object, TypeId& id) const noexcept;
    // object는 붙는 Actor나 component다.
    void ReportLostTarget(ObjectHandle object, ObjectHandle parent) noexcept;
    // loose는 고리를 풀려고 뗀 component다.
    void ReportLoosened(ObjectHandle loose, ObjectHandle moved) noexcept;
    // loose를 떼기 전에 부른다. 서버가 놓은 자리에 그대로 있던 딸린 것이면 적어 두었다가
    // ReturnLoosened가 다시 붙인다. 적을 메모리가 없으면 거짓이다.
    [[nodiscard]] bool NoteLoosenedCompanion(ObjectHandle loose) noexcept;
    // 고리를 풀려고 뗀 딸린 것 가운데 이제 고리 없이 붙일 수 있는 것을 다시 놓게 한다. 받은 값이
    // 바뀌지 않아 그대로 두면 다시 붙지 않는다.
    void ReturnLoosened() noexcept;
    void CheckSocket(ObjectHandle object, ObjectHandle component, StringView socket) noexcept;
    void ReportUnplaced(ObjectHandle object, ErrorCode error) noexcept;

    // object가 서버가 만들게 한 actor의 부분인지다.
    bool IsReceivedPart(ObjectHandle actor, ObjectHandle object) const noexcept;

    // 이쪽 코드가 더했지만 서버가 복제할 component인지다.
    bool IsLocalCopy(ObjectHandle actor, ObjectHandle component) const noexcept;
    bool IsSelfMoved(ObjectHandle actor) const noexcept;
    // SetSelfMoved에서 들거나 빠졌다.
    void FollowSelfMoved(ObjectHandle actor, bool isSelfMoved) noexcept;
    // 서버에 없는 복제 클래스와, 이쪽 코드가 없앤 받은 객체를 타입마다 한 번 알린다.
    void CheckLocal(ObjectHandle actor) noexcept;
    void WarnLocal(ObjectHandle object) noexcept;
    void WarnDestroyed(ObjectHandle object) noexcept;

    World& world_;
    NetReplicatedTypes types_;
    NetPlacedObjects placedObjects_;
    NetPrefabStore prefabStore_;
    NetPrefabSource* prefabs_ = &prefabStore_;
    // 받은 Actor다. 서버가 놓거나 없앨 때까지 있다. 이쪽 게임이 먼저 없애도 그렇다.
    HashMap<ObjectHandle, Received> received_;
    // 받은 자리가 밀려 있거나 아직 움직이는 것이다. received_에 있는 것만 있다.
    HashMap<ObjectHandle, UniquePtr<NetPlacementTrack>> tracks_;
    NetViewTime view_;
    NetTrackSettings trackSettings_;
    // Interpolate가 쓰는 자리다.
    Array<ObjectHandle> settled_;
    // SetSelfMoved의 것이다.
    ObjectHandle selfMoved_[NetMaxInputMembers];
    usize selfMovedCount_ = 0;
    // Adopt가 쓰는 자리다.
    Array<NetBasePart> baseParts_;
    // SpawnFromPrefab이 쓰는 자리다.
    Array<uint16> omitted_;
    // CheckLocal이 쓰는 자리다.
    Array<ObjectHandle> components_;
    // Settle이 쓰는 자리다. 놓는 동안의 통지에서 CheckLocal이 돈다.
    Array<ObjectHandle> toRelease_;
    // RequestRerooted가 쓰는 자리다.
    Array<ObjectHandle> rerooted_;
    Array<RootlessPlace> rootless_;
    // 고리를 풀려고 뗀, 서버가 놓은 자리에 있던 딸린 Actor다.
    Array<ObjectHandle> loosened_;
    // 서버가 놓은 딸린 것이다. 없어질 때까지 있다. 받은 Actor는 World가 기억한다.
    HashSet<ObjectHandle> releasedCompanions_;
    // NetComponentState::placement다.
    Guid partPlacementField_{};
    // Controller::playerState_다.
    Guid playerStateField_{};
    Essential failedEssential_ = Essential::None;
    Array<ReceivedLevel> levels_;
    // TryAddLevel이 쓰는 자리다.
    Array<TypeId> memberTypes_;
    Array<uint32> memberStarts_;
    Array<NetClientLevelMember> members_;
    // 한 번 알린 타입이다.
    Array<TypeId> toldLocal_;
    Array<TypeId> toldDestroyed_;
    Array<TypeId> toldLostTarget_;
    Array<TypeId> toldSocket_;
    Array<TypeId> toldUnplaced_;
    Array<TypeId> toldLoosened_;
    // 만들지 못한다고 알린 prefab이다.
    Array<Guid> toldNotSpawned_;
    // net.debug.warn_client_write가 켜져 있을 때만 있다.
    UniquePtr<NetUntouchedCheck> untouched_;
    uint32 assetWaitWarnMs_ = 5000;
    // 놓지 못한 Actor가 있다.
    bool releasing_ = false;
    // 알릴 것에 넣지 못한 레벨이 있다.
    bool rescanLevels_ = false;
    bool observing_ = false;
    bool listening_ = false;
    bool filtering_ = false;
    // 위의 것을 쓰므로 맨 뒤다. TryOpen이 만든다.
    UniquePtr<NetClientReplication> replication_;
};

} // namespace rocks::net
