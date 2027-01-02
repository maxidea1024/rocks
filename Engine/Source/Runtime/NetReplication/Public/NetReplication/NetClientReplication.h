#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetWatchedClock.h>
#include <NetReplication/NetClientLevels.h>
#include <NetReplication/NetComparedValue.h>
#include <NetReplication/NetObjectHost.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetPlacedDirectory.h>
#include <NetReplication/NetPredictedState.h>
#include <NetReplication/NetReferenceIndex.h>
#include <NetReplication/NetRole.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetRpcLog.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetStateText.h>
#include <NetReplication/NetStateStore.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

namespace rocks::net {

class NetClientReferences;
class NetClientWriteGuard;
class NetCompareReferences;
class NetRecordGuardReader;
class NetRpcInbox;
class NetSumReferences;
class NetTimedFields;
struct NetFieldChange;
struct NetFieldChanges;

struct NetClientReplicationDesc {
    // 보내는 쪽의 recordGuards와 같아야 한다.
    bool recordGuards = false;
    // 보내는 쪽의 checksumInterval이 0이 아니면 켠다.
    bool checksum = false;
    // 이보다 큰 객체 번호는 위반이다. 상대가 보낸 번호로 이쪽 메모리를 끝없이 잡지 못하게 한다.
    // 보내는 쪽의 maxObjects 이상이어야 한다.
    uint32 maxObjects = 1'048'576;
    // 상대가 보낸 이름 가운데 Registry의 이름 표에 새로 넣는 것의 수다. 이름 표는 프로세스가 함께
    // 쓰고 넣은 이름을 놓지 않으므로, 월드를 바꾸거나 Clear를 불러도 다시 세지 않는다.
    uint32 maxNewNames = 16'384;
    // 위치와 붙은 부모를 담는 기본 subobject의 타입이다. 있으면 붙을 부모가 준비될 때까지 객체를
    // 끝내지 않고, 끝낸 객체는 값이 올 때마다 host의 Place로 옮긴다(6.32절). null이면 하지 않는다.
    TypeId placementType{};
    // 다른 부분 하나의 위치와 붙은 부모를 담는 부분의 타입이다. 실행 중에 더한 것만 본다. 있으면
    // 값이 올 때마다 host의 PlaceParts로 옮기고, 새 부분은 붙을 곳이 준비될 때까지 끝내지
    // 않는다(6.35절). null이면 하지 않는다. placementType과 함께 정한다.
    TypeId partPlacementType{};
    // 이 월드의 번호다. 하위 4 bit만 본다. 다른 월드의 frame과 메시지는 건너뛴다.
    uint8 worldEpoch = 0;
    // 이쪽 코드가 받은 객체의 복제 필드를 쓰면 타입의 필드마다 한 번 경고하고
    // net.repl.client_writes에 센다(개발 도구 — net.debug.warn_client_write). 이 복제가 Registry의
    // NetDirtySink가 된다. 이미 다른 것이 걸려 있으면 알리고 경고 없이 돈다.
    bool warnClientWrites = false;
    // 있으면 레벨에 저장된 이름으로 온 참조를 이것으로 찾는다. 없으면 모두 null이다. 복제보다 오래
    // 살아야 한다.
    NetPlacedDirectory* placed = nullptr;
    // 이름으로 찾은 객체를 적용할 때마다 모두 다시 물어, 판 번호 없이 바뀐 것을 오류로 남긴다(개발
    // 도구 — net.debug.verify_dirty).
    bool verifyPlaced = false;
};

// 한 연결에서 예측하는 부분의 상한이다.
inline constexpr uint32 NetMaxPredictedParts = 16;

// 받는 쪽의 복제다(Docs/Design/GameNetworking 6.19·7.11절). State frame을 읽어 상태를 저장소에
// 쓰고, frame이 끝나면 객체에 옮긴 뒤 바뀐 것을 알린다. 상대가 보낸 bit는 모두 믿지 않는다.
//
// frame이나 메시지 하나마다 순서가 같다: 다 읽는다, 없앨 것을 없애고 새 객체를 만든다, 값과 역할을
// 쓴다, 부모부터 새 객체를 끝내고 자리로 옮긴다, 새 객체의 첫 값을 알린다(OnReplicated), 있던
// 객체의 바뀐 값을 알린다(Apply, 변경 통지, OnReplicated), 바뀐 역할을 알린다, 시작한 객체의 RPC를
// 돌린다, 복제가 끝난 객체를 놓는다. 읽는 동안에는 host도 게임 코드도 부르지 않는다. 다만 아직 놓지
// 못한 객체의 번호로 새 객체가 오면 거기까지를 먼저 끝낸다.
//
// 틀린 내용을 받으면(OutOfMemory가 아닌 오류) 그 frame의 것을 객체에 옮기지 않고 실패 상태가 된다.
// 그 뒤 읽는 함수는 같은 오류를 돌려주고 ApplyPending은 아무 일도 하지 않는다. Clear로 푼다.
//
// Registry의 소유 스레드에서만 쓴다. registry·host·table은 이것보다 오래 살아야 한다. World마다
// 하나를 만든다. 받은 이름은 Registry의 이름 표에 넣는다. 넘겨받는 context의 references는 보지
// 않는다. host의 함수와 필드 통지를 받은 코드에서 이 클래스의 바꾸는 함수를 부르거나 이것을 없애면
// Fatal이다. Registry의 통지 묶음(BeginNotifyGroup) 안에서 바꾸는 함수를 불러도 Fatal이다.
//
// 사용 예:
//   NetClientReplication replication(registry, access, host, table, {});
//   // NetConnectionClient::OnFrame
//   if (auto read = replication.ReadState(reader, context); !read) {
//       return read.Error() == ErrorCode::OutOfMemory ? NetFrameOutcome::Retry
//                                                     : NetFrameOutcome::Rejected;
//   }
//   ...
//   // NetConnectionClient::OnMessage에서 종류가 NetLargeRecordMessageKind면
//   replication.ReadMessage(message, context); // 결과는 ReadState와 같이 다룬다
//   ...
//   // 패킷이 없던 수신 단계에도
//   replication.ApplyPending(context, nowNs);
//   ...
//   // 새 객체를 시작시킨 뒤, 첫 Tick 앞에
//   replication.RunRpcs(context);
class NetClientReplication {
public:
    ROCKS_NETREPLICATION_API NetClientReplication(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  NetObjectHost& host, const NetSchemaTable& table,
                                                  const NetClientReplicationDesc& desc) noexcept;
    // 객체는 남긴다. 없애거나 남길 객체를 제대로 놓으려면 먼저 Clear를 부른다.
    ROCKS_NETREPLICATION_API ~NetClientReplication();
    NetClientReplication(const NetClientReplication&) = delete;
    NetClientReplication& operator=(const NetClientReplication&) = delete;

    // frame의 내용 하나를 읽고 객체에 쓰고 알린다. 실패한 패킷은 반드시 ACK하지 않는다. ACK하면
    // 상대가 받은 것으로 알아 그 객체가 영구히 어긋난다. 다른 월드의 frame은 건너뛰고 성공이다.
    //
    // OutOfMemory는 상대의 잘못이 아니다. 그 앞의 레코드는 적용하고, 상대는 이 패킷을 손실로 보고
    // 다시 보낸다. 나머지 오류면 실패 상태가 되므로 연결을 닫아야 한다: 틀린 내용이면 CorruptData,
    // Registry에 이름 표가 없는데 이름이 오면 Unsupported, 이름 표가 찼거나 상대가 새 이름을
    // maxNewNames보다 많이 보냈으면 CapacityExceeded.
    ROCKS_NETREPLICATION_API Result<void> ReadState(NetBitReader& reader,
                                                    const NetValueContext& context) noexcept;

    // NetLargeRecordMessageKind와 레벨의 메시지(NetLevelBlockMessageKind,
    // NetLevelClosedMessageKind, NetLevelReloadMessageKind, NetRpcMessageKind) 하나를 읽고 객체에
    // 쓴다. message는 종류까지다. 오류와 다른 월드의 처리는 ReadState와 같다. OutOfMemory면 같은
    // 메시지를 다음에 다시 넣는다.
    ROCKS_NETREPLICATION_API Result<void> ReadMessage(Span<const uint8> message,
                                                      const NetValueContext& context) noexcept;

    // 메모리가 없거나 Registry가 바빠 만들지 못한 객체와 쓰지 못한 값, 부모를 기다리느라 옮기지
    // 못한 객체를 다시 시도한다. 남은 객체의 수를 돌려준다. 받은 것이 없어도 수신 단계마다 한 번
    // 부른다. nowNs는 지금 시각이고 줄지 않는다. 5초 넘게 풀리지 않는 객체를 한 번 로그로 알린다.
    // 권한 쪽이 끝낸 객체가 오지 않을 부모를 그만큼 기다렸으면, 끝낼 때의 월드 자리에 두고 놓는다.
    ROCKS_NETREPLICATION_API usize ApplyPending(const NetValueContext& context,
                                                uint64 nowNs) noexcept;

    // 대상이 시작하기를 기다리던 RPC를 받은 순서로 돌린다(Docs/Design/GameNetworking 8.15절). 이번
    // 프레임의 시작 처리 바로 뒤에 한 번 부른다. 아직 시작하지 않은 객체의 신뢰 RPC는 남고 비신뢰
    // RPC는 버린다. 실패 상태면 아무 일도 하지 않는다.
    ROCKS_NETREPLICATION_API void RunRpcs(const NetValueContext& context) noexcept;

    // 돌리지 않은 RPC를 버리고 앞으로 오는 것도 돌리지 않는다. 접속이 닫히기 시작했거나
    // (Disconnected) World가 끝날 때(WorldEnded) 부른다. RPC의 본문이나 필드 통지 안에서 불러도
    // 된다. Clear로 푼다.
    ROCKS_NETREPLICATION_API void EndRpcs(const NetValueContext& context, NetRpcDrop why) noexcept;

    // 시작하지 않는 객체에 신뢰 RPC가 너무 많이 쌓였는지다. 도착을 알린 것을 잃었으므로
    // ReliableOverflow로 닫아야 한다. 까닭은 로그에 남겼다. Clear로 푼다.
    ROCKS_NETREPLICATION_API bool HasRpcOverflow() const noexcept;

    // 받았지만 아직 돌지 않은 RPC의 수다.
    ROCKS_NETREPLICATION_API usize WaitingRpcCount() const noexcept;

    // 화면에 보이는 서버의 tick이다(Docs/Design/GameNetworking 9.25절). NetAtViewTime 필드의 새
    // 값은 이것이 그 값을 실은 레코드의 tick에 닿은 뒤의 적용에서 객체에 쓴다. 0이면 보는 시각이
    // 없다: 받은 대로 쓰고, 기다리던 것도 다음 적용에서 모두 쓴다. 적용하기 앞에 부른다.
    ROCKS_NETREPLICATION_API void SetViewTick(uint32 tick) noexcept;

    // 이쪽이 예측하는 부분들이다(Docs/Design/GameNetworking 9.22절). NetMaxPredictedParts개까지다.
    // 받은 Predicted 필드는 저장소에만 두고 객체에 쓰지 않는다. 아직 끝나지 않은 부분의 처음 값은
    // 쓴다. 목록에서 빠진 것에는 다음 적용에서 받은 값을 쓴다. 이쪽에 아직 없는 부분은 무시하므로,
    // 생겼을 수 있을 때마다 다시 부른다.
    //
    // 사용 예:
    //   replication.SetPredicted(parts);                    // 구성이 바뀌었을 때
    //   if (replication.PredictedTick() <= tick && !IsSame(...)) {
    //       const bool isPlaced = static_cast<bool>(replication.BeginReconcile(context));
    //       if (isPlaced) { RunAgain(); }
    //       replication.EndReconcile(context);
    //   }
    ROCKS_NETREPLICATION_API void SetPredicted(Span<const NetObjectReference> parts) noexcept;
    // SetPredicted({})와 같다. 이 객체가 부른 함수(통지, RPC) 안에서도 부를 수 있고, 그때는 하던
    // 일이 끝난 뒤에 한다.
    ROCKS_NETREPLICATION_API void EndPrediction() noexcept;

    // 예측하는 부분의 Predicted 필드를 마지막으로 바꾼 상태의 서버 tick이다. 그런 것을 받은 적이
    // 없으면 0이다.
    uint32 PredictedTick() const noexcept {
        return predictedTick_;
    }

    // 저장소의 Predicted 값을 예측하는 부분의 객체에 쓴다. EndReconcile까지 그 필드의 통지가 나지
    // 않는다. 실패해도 EndReconcile을 부르고 나중에 다시 한다. 적용이나 통지 밖에서 부른다. 오류:
    // OutOfMemory, 객체가 지금 값을 받지 못하면 그 오류(일부만 썼을 수 있다).
    ROCKS_NETREPLICATION_API Result<void> BeginReconcile(const NetValueContext& context) noexcept;
    // BeginReconcile 앞과 값이 다른 필드만 한 번씩 알린다(NetApplyKind::Reconcile).
    ROCKS_NETREPLICATION_API void EndReconcile(const NetValueContext& context) noexcept;

    // 예측하는 부분의 지금 Predicted 값을 out에 담는다. 먼저 보내는 정밀도로 줄인 값을 객체에
    // 쓴다(NetTypeSchema::SettlePredicted). 결과는 그것이 객체를 바꾸었는지다. 실패하면 out은
    // 비어 있다. 오류: 예측하는 부분이 아니면 NotFound, 객체를 쓸 수 없으면 Registry의 오류,
    // OutOfMemory.
    //
    // 사용 예:
    //   auto settled = replication.CapturePredicted(part, history.At(tick, member), context);
    //   if (settled && settled.Value()) { steps.Restore(object); }
    ROCKS_NETREPLICATION_API Result<bool> CapturePredicted(const NetObjectReference& reference,
                                                           NetPredictedState& out,
                                                           const NetValueContext& context) noexcept;

    // 받은 Predicted 값 가운데 state와 다른 필드다(schema 번호). 받은 적이 없는 필드는 들지 않는다.
    // state가 비었으면 받은 것이 모두 다르다. 오류: CapturePredicted와 같다.
    ROCKS_NETREPLICATION_API Result<NetFieldMask>
    FindMispredicted(const NetObjectReference& reference, const NetPredictedState& state,
                     const NetValueContext& context) noexcept;

    // Array<uint8> 필드의 예측한 내용과 받은 내용이다. 그런 필드가 아니거나 둘 가운데 하나가 없으면
    // 거짓이다. 둘 다 다음 수신이나 state를 바꿀 때까지 유효하다.
    ROCKS_NETREPLICATION_API bool FindPredictedBytes(const NetObjectReference& reference,
                                                     usize field, const NetPredictedState& state,
                                                     Span<const uint8>& predicted,
                                                     Span<const uint8>& received) noexcept;

    // 예측하는 부분의 필드 하나를 사람이 읽는 글로 쓴다. state가 null이면 받은 값이고, 비었으면
    // "(none)"이다. 오류: 예측하는 부분이 아니면 NotFound, out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribePredicted(const NetObjectReference& reference,
                                                            usize field,
                                                            const NetPredictedState* state,
                                                            StringBuilderBase& out) noexcept;

    // 이 객체를 받은 자리로 다시 옮기게 한다. 이쪽 코드가 루트를 바꾼 때처럼 받은 배치를 잃었을 때
    // 부른다. 다음 적용(ApplyPending)에서 한다. 배치를 받은 적이 없거나 끝나지 않은 객체면 아무
    // 일도 하지 않는다.
    ROCKS_NETREPLICATION_API void RequestPlace(NetObjectId id) noexcept;

    // 마지막으로 받은 배치를 실은 레코드의 서버 tick이다(NetTick::FromWire). 받은 적이 없으면
    // 0이다.
    ROCKS_NETREPLICATION_API uint32 PlacementTick(NetObjectId id) const noexcept;

    // 받은 자리로 옮길 것이 남았는지다. 이번 적용에서 기다리지 않기로 한 객체면 거짓이다.
    // NetObjectHost::PlacementOf가 조상마다 묻는다.
    ROCKS_NETREPLICATION_API bool IsPlacePending(NetObjectId id) const noexcept;

    // 실행 중에 더한 배치 부분(partPlacementType)을 모두 다시 옮기게 한다. RequestPlace와 같은 때에
    // 부르고 규칙도 같다. 루트는 옮기지 않는다.
    ROCKS_NETREPLICATION_API void RequestPlaceParts(NetObjectId id) noexcept;

    // 지금 해 볼 부분 배치가 남았는지다. 앞의 시도 뒤로 달라진 것이 없으면 거짓이다.
    // NetPlacementAnswer::placeFirst를 찾을 때 조상마다 묻는다.
    ROCKS_NETREPLICATION_API bool WantsPartPlaces(NetObjectId id) const noexcept;

    // 이 배치 부분(StateOf의 번호)에 아직 하지 못한 옮기기가 남았는지다. 해 볼 것이 달라졌는지는
    // 보지 않는다. part가 0이면 그런 부분이 하나라도 있는지다.
    ROCKS_NETREPLICATION_API bool IsPartPlacePending(NetObjectId id, usize part = 0) const noexcept;

    // NetPlacementAnswer::partsAbove를 찾을 때 조상마다 묻는다. 참이면 그 객체에서 옮기지 못한
    // 부분(IsPartPlacePending)이 길에 있는지 본다. 위의 것을 모두 찾으려고 되풀이해 물을 때는 이미
    // 답으로 준 객체에 거짓이다.
    ROCKS_NETREPLICATION_API bool AwaitsPartPlaces(NetObjectId id) const noexcept;

    // part(StateOf의 번호)의 field가 가리키는 subobject를 이쪽에서 버렸는지다(만들거나 끝내지
    // 못함). 기다려도 오지 않는다. part가 0이면 루트의 배치 부분이고, field가 null이면 모든 필드를
    // 본다.
    ROCKS_NETREPLICATION_API bool IsPlacementPartLost(NetObjectId id, usize part = 0,
                                                      Guid field = {}) const noexcept;

    // 받은 객체를 모두 없애고 처음으로 돌아간다(재접속). 레벨에 놓인 객체는 없애지 않고 번호만
    // 푼다. 올린 레벨의 기록도 지우므로 다시 더한다(NetClientLevels::TryAdd). 월드를 바꿀 때에는
    // 새로 만든다. 권한 쪽이 남기라고 했지만 아직 놓지 못한 객체는 없애지 않고, 한 번 더 써 보고
    // 알린 뒤 놓는다. 다 쓰지 못했으면 오류를 남기고 net.repl.detached_unfinished에 더한다. 실패
    // 상태였으면 쓰지도 게임에 알리지도 않고 지금 값으로 놓으며, 아직 시작하지 않은 것은 남기지
    // 않고 같은 오류로 남긴다.
    ROCKS_NETREPLICATION_API void Clear(const NetValueContext& context) noexcept;

    // 레벨에 놓인 객체를 다룬다.
    NetClientLevels& Levels() noexcept {
        return levels_;
    }

    const NetClientLevels& Levels() const noexcept {
        return levels_;
    }

    // 이 번호의 루트다. 없거나 만들지 못했거나 이미 놓았으면(NetObjectHost::Detach) null이다. 권한
    // 쪽이 없앤 객체는 앞서 받은 RPC가 돌기를 기다리는 동안에도 없는 것으로 답한다. 아래의 것도
    // 같다.
    ROCKS_NETREPLICATION_API ObjectHandle Find(NetObjectId id) const noexcept;

    // 레벨에 놓인 객체이고 아직 받은 값이 없는지다. 권한 쪽에서 저장된 그대로이거나, 처음 상태가
    // 오는 중이다.
    ROCKS_NETREPLICATION_API bool IsAsPlaced(NetObjectId id) const noexcept;

    // 참조가 가리키는 루트나 부분이다. 없거나 만들지 못했으면 null이다. 놓은 객체도 권한 쪽이 그
    // 번호를 다시 쓸 때까지 돌려준다. 그사이 게임이 없앤 객체일 수 있다.
    ROCKS_NETREPLICATION_API ObjectHandle Find(const NetObjectReference& reference) const noexcept;

    // 지금 권한 쪽이 복제하는 루트나 부분의 번호다. 없으면 null이다. 권한 쪽이 놓았거나 놓으려는
    // 객체도 null이다. 객체 수와 무관하게 바로 찾는다.
    //
    // 사용 예:
    //   const NetObjectReference target = replication.FindLive(turret);
    //   if (target.IsNull()) { /* 서버에 이 객체가 없다 */ }
    ROCKS_NETREPLICATION_API NetObjectReference FindLive(ObjectHandle object) const noexcept;

    // FindLive가 준 부분의 schema다. 그 부분이 이제 없으면 null이다.
    ROCKS_NETREPLICATION_API SharedPtr<const NetTypeSchema>
    TypeOf(const NetObjectReference& reference) const noexcept;

    // 타입 번호의 표다.
    const NetSchemaTable& Table() const noexcept {
        return *table_;
    }

    // 권한 쪽이 객체 번호를 싣는 bit 수다. 첫 State frame을 받기 전이면 0이다.
    uint32 IndexBits() const noexcept {
        return indexBits_;
    }

    // 이 프로세스에서 맡은 역할이다. 없는 객체면 None이다.
    ROCKS_NETREPLICATION_API NetRole RoleOf(NetObjectId id) const noexcept;

    // 권한 쪽이 알린 출처다. 없으면 빈 값이다. 객체를 놓거나 없앨 때까지 유효하다.
    ROCKS_NETREPLICATION_API NetObjectOrigin OriginOf(NetObjectId id) const noexcept;

    // 이 연결이 소유하는지다. 없는 객체면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsOwned(NetObjectId id) const noexcept;

    // 이 객체의 RPC 흐름의 회차다(Docs/Design/GameNetworking 8.14절). 권한 쪽이 객체를 새로
    // 만들거나 새로 이으면 달라지고, 그때 두 방향의 순번이 처음으로 돌아간다. 없는 객체, 권한 쪽이
    // 놓으려는 객체, 첫 레코드가 아직인 레벨의 객체면 비어 있다.
    ROCKS_NETREPLICATION_API Optional<uint8> StreamOf(NetObjectId id) const noexcept;

    // 루트를 포함한 부분의 수다. 빠진 기본 subobject의 자리도 센다. 없는 객체면 0이다.
    ROCKS_NETREPLICATION_API usize PartCount(NetObjectId id) const noexcept;

    // 상태의 합이 서버와 달랐던 객체를 하나 꺼낸다. 없으면 null이다. 서버에
    // NetServerReplication::Resend를 부탁하면 다음 전체 상태에서 다른 필드를 로그로 남긴다.
    // 그때까지 같은 객체를 다시 알리지 않는다.
    ROCKS_NETREPLICATION_API NetObjectId TakeMismatch() noexcept;

    // 방금 TakeMismatch로 꺼낸 것을 되돌린다(서버에 부탁하지 못했을 때). 실패하지 않는다.
    ROCKS_NETREPLICATION_API void ReturnMismatch(NetObjectId id) noexcept;

    // 이 번호의 상태다. part 0이 루트이고 순서는 NetServerReplication::Parts와 같다. 없거나 빠진
    // 자리면 IsValid()가 거짓이다.
    ROCKS_NETREPLICATION_API NetStateRef StateOf(NetObjectId id, usize part = 0) const noexcept;
    // 참조가 가리키는 부분의 것이다.
    ROCKS_NETREPLICATION_API NetStateRef
    StateOf(const NetObjectReference& reference) const noexcept;

    // id의 루트나 부분인 object에서, path의 값을 권한 쪽에서 받은 적이 있는지다. 경로가 복제하지
    // 않는 멤버를 지나면 거짓이다. 참이면 그 자리는 권한 쪽이 정한다. 레벨이 저장한 참조를 늦게
    // 채우는 쪽이 받은 값을 덮지 않는지 볼 때 쓴다(World::SetEntityLinkFilter).
    ROCKS_NETREPLICATION_API bool HasReceived(NetObjectId id, ObjectHandle object,
                                              Span<const PathStep> path) const noexcept;

    // HasReceived와 같은 자리의 필드가, 레벨에 저장된 Entity entity(또는 그 component)를 가리키는
    // 값을 받고 그 대상이 아직 이쪽에 없어 null인지다. 필드 단위로 답한다: 다른 원소가 기다려도
    // 참이다.
    ROCKS_NETREPLICATION_API bool IsWaitingFor(NetObjectId id, ObjectHandle object,
                                               Span<const PathStep> path,
                                               const Guid& entity) const noexcept;

    // id의 루트의 필드(FieldSchema::id)가 참조이고, 권한 쪽이 가리킨 대상이 아직 이쪽에 없어
    // null인지다. 권한 쪽이 null을 보냈으면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsUnresolved(NetObjectId id, const Guid& field) const noexcept;

    // 이 객체가 에셋을 읽기를 기다려 아직 만들지 못했는지다(NetObjectHost::Spawn의 NotReady).
    // 만들었거나, 포기했거나, 권한 쪽이 없앤 번호면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsWaitingForAsset(NetObjectId id) const noexcept;

    // 지금 IsWaitingForAsset이 참인 것을 모두 out에 더한다. 오류: OutOfMemory(일부만 들어 있다).
    ROCKS_NETREPLICATION_API Result<void>
    ListWaitingForAsset(Array<NetObjectId>& out) const noexcept;

    // 받은 참조 가운데 대상이 아직 이쪽에 없어 null로 둔 것의 수다.
    usize UnresolvedReferences() const noexcept {
        return uses_.MissingCount();
    }

    // 그 가운데 복제하지 않는 레벨의 객체를 저장된 이름으로 가리킨 것의 수다. 그 레벨이 아직 없거나
    // 이쪽이 먼저 없앴다.
    usize UnresolvedPlacedReferences() const noexcept {
        return uses_.MissingPlacedCount();
    }

    uint32 ObjectCount() const noexcept {
        return liveCount_;
    }

    uint32 LastRevision() const noexcept {
        return lastRevision_;
    }

    uint32 LastServerTick() const noexcept {
        return lastServerTick_;
    }

    // 만들려던 객체의 타입이나 기본 subobject가 권한 쪽과 달랐는지다. 두 쪽의 콘텐츠가 다르다는
    // 뜻이므로 연결을 닫아야 한다. Clear로 푼다.
    bool HasTypeMismatch() const noexcept {
        return typeMismatch_;
    }

    const NetStateStore& Store() const noexcept {
        return store_;
    }

    // 진단이다(Docs/Design/GameNetworking 6.42·6.44절). 상태를 바꾸지 않고 host도 게임 코드도
    // 부르지 않는다(NetClientReplicationText.cpp).

    // 객체를 만들고 쓰고 끝내고 알린 순서를 로그로 남길지다(net.debug.log_apply). 처음에는 남기지
    // 않는다.
    void SetApplyLog(bool on) noexcept {
        logApply_ = on;
    }

    // 이 객체의 번호와 부분이다(NetObjectReference::part). 놓은 객체도 찾는다. 놓았다가 다른 번호로
    // 다시 이은 객체면 지금의 번호다. 없으면 null이다. 모든 자리를 훑으므로 진단에만 쓴다.
    ROCKS_NETREPLICATION_API NetObjectReference FindReference(ObjectHandle object) const noexcept;

    // 이 자리의 객체의 번호다. 놓은 객체도 권한 쪽이 그 번호를 다시 쓸 때까지 준다. 빈 자리면
    // null이다.
    ROCKS_NETREPLICATION_API NetObjectId IdAt(uint32 index) const noexcept;

    // 객체 하나를 어디까지 만들었고 무엇을 기다리는지와 받은 값을 여러 줄로 쓴다. 기다린 시간은
    // options.nowNs까지다(ApplyPending과 같은 시계). 오류: IdAt이 주지 않는 번호면 NotFound, out의
    // 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeObject(NetObjectId id,
                                                         const NetObjectTextOptions& options,
                                                         StringBuilderBase& out) const noexcept;

    // prefab을 다 읽기를 기다려 아직 만들지 못한 객체의 수다(NetObjectHost::Spawn의 NotReady). 모든
    // 대기 객체를 훑으므로 진단에만 쓴다.
    ROCKS_NETREPLICATION_API usize CountWaitingFor(const Guid& prefab) const noexcept;

    // RPC마다 세기 시작한다. 첫 상태를 읽을 때도 부르므로, 그 전에 부르는 RPC까지 세려면 먼저
    // 부른다. 여러 번 불러도 된다. 오류: OutOfMemory.
    Result<void> TryPrepareRpcMeter() const noexcept {
        return rpcMeter_.TryInitialize(*table_);
    }

    // RPC마다 센 것이다. 부르기, 보내기와 받기가 함께 적는다. 세는 것은 복제를 바꾸지 않는다.
    NetRpcMeter& RpcMeter() const noexcept {
        return rpcMeter_;
    }

    // 부르기, 보내기와 받기가 한 줄씩 적는 로그다. 켜고 끄는 것은 host가 한다.
    NetRpcLog& RpcLog() const noexcept {
        return rpcLog_;
    }

    // 서버가 부른 이 RPC(함수의 안정 ID)가 아직 돌지 않고 남은 흐름을 한 줄씩 쓴다. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void>
    DescribeWaitingRpcs(const Guid& rpc, StringBuilderBase& out) const noexcept;

    // 받은 상태를 모두 쓴다. NetServerReplication::DescribeState와 짝이다. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeState(StringBuilderBase& out) const noexcept;

private:
    friend class NetClientLevels;
    friend class NetRpcInbox;

    struct Part {
        NetStateRef ref{}; // 빠진 기본 subobject면 비어 있다
        uint32 serial = 0; // 실행 중에 더한 것의 번호. 기본은 0
        // 만들 타입이 schema의 타입과 다르면 그것이다. 아니면 null이다.
        TypeId type{};
        // 처음 상태를 다 받았다. 그 전에는 만들지 않는다.
        bool received = false;
        bool made = false; // host가 만든 객체가 있다
        // FinishSpawn이나 FinishSubobject를 지났다. 그 앞에 쓴 값은 첫 값이다.
        bool finished = false;
        // 만들거나 끝내지 못했다. 값은 상태에만 쌓는다.
        bool discarded = false;
        // SetPredicted가 정했다. Predicted 필드는 이쪽의 것이 앞선다.
        bool predicted = false;
        bool starting = false; // 이번에 끝내기로 정했다(FinishQueued)
        // 끝낸 객체의 배치 부분이고, 받은 자리로 옮길 것이 남았다. 표시가 있으면 객체는 언제나
        // 대기열에 있다.
        bool placePending = false;
        // 실행 중에 더한 것이고 자리를 갖는 종류다(NetObjectHost::HasPlace).
        bool hasPlace = false;
        // 위의 부분이 옮겨지기를 더 기다리지 않는다. FinishQueued 한 번 동안의 표시다.
        bool passesAbove = false;
        // 놓은 객체다(Slot::kept). 상태는 이미 버렸다.
        ObjectHandle kept{};
        // 아래 셋에서 루트의 것은 부분 0에 있다.
        // 기다림을 따라가며 지난 표시다(waitSerial_).
        uint64 waitMark = 0;
        // 새 객체를 먼저 시작해도 풀리지 않는 것을 기다린다고 안 때의 progress_다(StartUnblocks).
        uint64 stuckAt = 0;
        // 위의 부분이 옮겨지기를 기다린 때의 progress_다(WaitsForPartsAbove).
        uint64 heldAt = 0;
    };

    // 처음 상태까지 받았지만 아직 만들지 못한 부분이다.
    static bool IsUnmade(const Part& part) noexcept {
        return part.received && !part.made && !part.discarded;
    }

    // 대기열에 남은 까닭이다.
    enum class WaitReason : uint8 {
        None,
        Create, // 만들지 못했다
        Asset,  // 만들 에셋을 읽는 중이다
        Entity, // 같은 신원의 앞 객체가 아직 있다
        Write,  // 쓰지 못했다
        Place,  // 옮길 수 있는데 옮기지 못했다
        Parent, // 붙을 부모를 기다린다
        Cycle,  // 붙을 부모가 이쪽에서는 자기 아래에 있다
    };
    static constexpr usize WaitReasonCount = 8;

    static constexpr bool IsParentWait(WaitReason reason) noexcept {
        return reason == WaitReason::Parent || reason == WaitReason::Cycle;
    }

    // 기다림을 끝까지 따라간 결과다(TraceWait).
    enum class WaitEnd : uint8 {
        Busy,  // 만들거나 쓰거나 옮기는 중이다. 곧 풀린다
        Never, // 이쪽에 없거나 버렸다
        Cycle, // 서로 기다린다
    };

    // 어디에서 따라가기 시작하는지다.
    enum class WaitFrom : uint8 {
        Object,     // 루트와 모든 부분
        Root,       // 루트만
        PartPlaces, // 옮기지 못한 배치 부분만
    };

    // 자리를 기다리는 것 하나다. part가 0이면 객체의 루트다.
    struct WaitNode {
        NetObjectId object{};
        uint32 part = 0;
        // StartUnblocks에서는 기다리는 것을 이미 넣었다. TraceWait에서는 끝나지 않은 객체를 지나
        // 왔다.
        bool flag = false;
    };

    struct WaitTrace {
        WaitEnd end = WaitEnd::Busy;
        // 지나온 자리(객체의 루트나 부분)의 수다. 출발한 것도 센다. 고리에 매달린 것은 고리 안의
        // 것보다 언제나 많다(ChooseFromCycles).
        uint32 reached = 0;
        // 위의 부분이 옮겨지기를 기다리는 새 것을 지났으면 그 하나다. 아니면 object가 null이다.
        WaitNode held{};
        // 그런 것 가운데 더 기다리지 않기로 한 것을 지났다(Part::passesAbove).
        bool meetsPassed = false;
        // 이미 고른 다른 객체를 지났다(Slot::chosen).
        bool meetsChosen = false;
        // 옮기지 않은 조상을 기다리는 걸음이 있었다.
        bool behind = false;
        // 다른 forced 객체를 지났다.
        bool meetsForced = false;
        // 떼어 낼 객체인데 forced가 아닌 것을 지났다.
        bool meetsUnforced = false;
        // meetsUnforced이거나, forced인 것에 닿기 전에 계속 복제되는 객체의 끝나지 않은 루트나
        // 부분을 지났다. 지금 놓으면 곧 자리를 잡을 부모를 놓친다.
        bool waitsForNext = false;
        // 끝이 이쪽에서 버린 객체다.
        bool discarded = false;
        // 끝의 하나가 에셋을 읽는 중이다.
        bool loading = false;
        // 지나온 것 가운데 에셋을 가장 늦게까지 읽은 때다(Slot::loadedAt).
        NetWatchedTime loadedAt{};
        NetObjectId last{}; // 마지막에 본 것이다
    };

    struct Slot {
        Slot() noexcept;

        Array<Part> parts; // 비었으면 빈 자리다
        // 이 순번까지는 빠짐없이 받았다. 합을 견줄 수 있는지를 정한다.
        uint32 complete = 0;
        uint8 completeEpoch = 0; // complete가 어느 회차의 것인지
        uint16 baseParts = 0;
        uint8 generation = 0;
        bool owned = false;
        bool controlling = false;
        // RPC 흐름의 회차다(StreamOf). hasStream이 거짓이면 아직 받지 못했다.
        uint8 stream = 0;
        bool hasStream = false;
        // host에 넘긴 값(SetRole)과 게임에 알린 값(OnRoleChanged)이다.
        bool storedOwned = false;
        bool storedControlling = false;
        bool toldOwned = false;
        bool toldControlling = false;
        bool queued = false;
        bool spawned = false;
        bool finished = false;
        bool starting = false; // 이번에 끝내기로 정했다(FinishQueued)
        // 만들거나 끝내지 못했다. 레코드는 상태에만 쌓는다.
        bool discarded = false;
        // 버린 까닭이다. discarded일 때에만 본다.
        ErrorCode discardError = ErrorCode::None;
        // 만들 에셋을 읽는 중이다(NetObjectHost::Spawn의 NotReady).
        bool waitingAsset = false;
        // 같은 신원의 앞 객체가 없어지기를 기다린다(NetObjectHost::Spawn의 AlreadyExists).
        bool waitingEntity = false;
        // 에셋을 읽고 있던 마지막 시각이다. 이것을 기다리는 객체의 기한은 이때부터다(NoteWaits).
        NetWatchedTime loadedAt{};
        // 합이 달랐고 전체 상태를 기다린다.
        bool mismatched = false;
        // 합이 달라 전체를 받았고, 그 뒤로 같다고 확인한 적이 없다.
        bool resynced = false;
        // 전체를 받아도 다르다. 다시 청해도 같은 것이 오므로 같아질 때까지 청하지 않는다.
        bool beyondRepair = false;
        // 복제가 끝났다. 남은 값을 다 쓰면 객체를 놓는다.
        bool detaching = false;
        // 파괴를 받았지만 그 앞의 RPC가 아직 돌지 않았다. 돌거나 NetStarted가 끝나면 없앤다
        // (EndDoomed). 언제나 대기열에 있고, 그때까지 보통의 객체처럼 적용하고 가리킨다. 보내는
        // 일에는 이미 없는 객체다(FindLive, StreamOf).
        bool doomed = false;
        NetDestroyReason doomReason = NetDestroyReason::Destroyed;
        // host에 놓았고 상태가 없다. 이 번호를 가리키는 참조를 풀 때에만 본다. 나머지는 없는
        // 객체로 다룬다(FindSlot).
        bool kept = false;
        // ForceRelease가 놓는 중이다.
        bool forced = false;
        // 레벨에 놓인 객체인데 이쪽에 이미 없다. 오는 레코드를 읽어서 버리려고 부분의 타입만
        // 갖는다. 나머지는 없는 객체로 다룬다(FindSlot).
        bool stale = false;
        // 레벨에 놓인 객체면 그 레벨의 번호다(NetClientLevels).
        uint32 level = 0;
        // 이 메시지가 번호를 준 것이다(frame_). 한 번호를 두 번 주면 틀린 것이다.
        uint32 claimedIn = 0;
        // 배치 부분의 번호다. 없으면 0이다.
        uint16 placement = 0;
        // 배치를 실은 마지막 레코드의 tick이다.
        uint32 placementTick = 0;
        // 끝낸 객체이고, 받은 자리로 옮길 것이 남았다. 표시가 있으면 언제나 대기열에 있다.
        bool placePending = false;
        // 아래 넷은 FinishQueued 한 번 동안의 표시다. 하나에 한 번씩만 한다.
        bool placeTried = false; // 옮겨 보았다
        bool passed = false;     // 이 객체를 기다리지 않는다
        bool held = false;       // 지금 자리에 두었다(Hold)
        bool chosen = false;     // 이번 바퀴에 고른 것이다
        // 권한 쪽이 끝낼 때의 자리로 바꾸었다(UseFinalPlace).
        bool finalPlace = false;
        // 받은 자리로 옮기지 못한 채 놓는다.
        bool unplaced = false;
        // 옮기지 못한 배치 부분이 있거나 끝내지 못한 부분을 없앤 채 놓는다.
        bool partsUnplaced = false;
        // 아래 둘은 FinishQueued 한 번 동안의 표시다.
        bool partsHeld = false;     // 지금 자리에 두었다(HoldParts)
        bool partsReopened = false; // 고리를 풀려고 다시 표시했다
        // 배치 부분을 마지막으로 옮겨 본 때의 progress_와 남은 것의 까닭이다.
        uint64 partsTriedAt = 0;
        NetPlacementAnswer partsAnswer{};
        bool partsFailed = false; // 그때 메모리가 없었다
        // 새 부분을 끝낼 수 있는지 마지막으로 물은 때의 progress_와 남은 것의 까닭이다.
        uint64 startsAskedAt = 0;
        NetPlacementAnswer startsAnswer{};
        // 이 까닭으로 이어서 기다린 때부터의 시각과, 그것을 알렸는지다(NoteWaits).
        WaitReason waitReason = WaitReason::None;
        bool waitTold = false;
        uint64 waitingSinceNs = 0;
        // 기한을 세기 시작한 때다. 기다리는 대상이 에셋을 읽은 시간은 뺀다(IsWaitOverdue).
        NetWatchedTime waitCountedFrom{};
        // PlacementOf의 답과, 그것을 물은 때의 progress_다. Ready가 아니고 그 뒤로 바뀐 것이 없으면
        // 다시 묻지 않는다.
        NetPlacementAnswer answer{};
        uint64 askedAt = 0;
        // Hold와 HoldParts가 할 일이 없었던 때의 progress_다.
        uint64 heldAt = 0;
        uint64 partsHeldAt = 0;
        // 후보로 넣은 고르기다(chooseSerial_). 여럿이 한 객체를 기다려도 한 번만 따라간다.
        uint64 candidateIn = 0;
        // 위의 막힌 부분으로 알려 준 물음이다(chooseSerial_, NextPartsAbove).
        uint64 listedIn = 0;
        // 이 객체의 옮기지 못한 부분이, 미룬 새 것을 기다린다(PassPartsAbove).
        bool aboveWaits = false;
        // 이 객체의 생성이 마지막으로 실린 frame이다(frame_).
        uint32 createdIn = 0;
        // 떼어 내라는 레코드가 온 frame이다.
        uint32 detachedIn = 0;
        // 아직 알리지 않은 것이다. 없으면 null이다.
        UniquePtr<NetFieldChanges> changes;
        // 없으면 클래스로 만든다.
        UniquePtr<NetKeptOrigin> origin;
    };

    // 바꾸는 함수가 도는 동안 쥔다. 겹치면 Fatal이다.
    class Working {
    public:
        explicit Working(NetClientReplication& owner) noexcept;
        ~Working();

        Working(const Working&) = delete;
        Working& operator=(const Working&) = delete;

    private:
        NetClientReplication& owner_;
    };

    // 새 객체를 자리를 모르는 채 먼저 시작하면 고리가 풀리는지다.
    enum class StartHelp : uint8 {
        None,
        WithOthers, // 다른 고리의 것도 이어서 먼저 시작해야 한다
        Alone,
    };

    // 읽는 동안 없앤 객체나 부분이다. 상태는 이미 없고 다 읽은 뒤 host에 넘긴다.
    struct Removal {
        NetObjectId id{};
        ObjectHandle root{};
        ObjectHandle part{}; // null이면 객체 전체다
        usize number = 0;    // part가 있던 자리다. 진단에만 쓴다
        NetDestroyReason reason = NetDestroyReason::Destroyed;
        // 없앤 객체의 것이다. 이전 값의 소멸자는 게임 코드라 읽는 동안 없애지 않는다.
        UniquePtr<NetFieldChanges> changes{};
    };

    // 대기열에서 다룰 객체다.
    enum class Reach : uint8 {
        All,
        Detaching,
        Forced,
    };

    // 레코드에 실린 구성이다(NetStateWire.h의 structure).
    struct Structure;

    // 출처가 없으면 빈 값이다.
    static NetObjectOrigin OriginOf(const UniquePtr<NetKeptOrigin>& kept) noexcept {
        return kept ? kept->Get() : NetObjectOrigin{};
    }

    // 이 부분들로 된 객체의 출처일 수 있는지다. schemas는 기본 부분의 것이다.
    bool IsOriginSound(const NetObjectOrigin& origin, Span<const uint32> schemas) const noexcept;

    static constexpr uint32 PageSlots = 256;
    static constexpr uint32 EverySlot = 0xFFFF'FFFF;

    // 서로 기다리는 것들 가운데 먼저 보낼 후보다(WaitTrace::reached). 수가 같으면 번호가 작은 것이
    // 먼저다.
    struct WaitCandidate {
        uint32 index = EverySlot;
        uint32 reached = 0;

        friend bool operator<(const WaitCandidate& left, const WaitCandidate& right) noexcept {
            return left.reached != right.reached ? left.reached < right.reached
                                                 : left.index < right.index;
        }
    };

    struct Page {
        Slot slots[PageSlots];
    };

    static uint32 PartNumber(const Slot& slot, usize part) noexcept;
    // PartNumber가 number인 부분이다. 빠진 기본 부분도 준다. 없으면 null이다.
    static const Part* FindPart(const Slot& slot, uint32 number) noexcept;
    // 만든 객체를 상태에 적고 FindLive가 찾게 한다. 실패하지 않는다.
    void SetMade(uint32 index, NetStateRef ref, ObjectHandle object) noexcept;
    static constexpr NetRole RoleFor(bool controlling) noexcept {
        return controlling ? NetRole::Controlling : NetRole::Observing;
    }

    static bool Includes(Reach reach, const Slot& slot) noexcept {
        return reach == Reach::All || (reach == Reach::Forced ? slot.forced : slot.detaching);
    }

    NetValueContext WithReferences(const NetValueContext& context) const noexcept;
    // 이쪽 값을 견주려고 양자화할 때 쓴다.
    NetValueContext ForComparing() const noexcept;
    // 빈 자리와 놓은 객체의 자리도 준다. 잡지 않은 자리면 null이다.
    const Slot* SlotAt(uint32 index) const noexcept;
    // 버리는 번호면 그것이다. 아니면 null이다.
    Slot* FindStale(uint32 index) noexcept;
    // 복제 중인 객체가 없으면 null이다.
    const Slot* FindSlot(uint32 index) const noexcept;
    Slot* FindSlot(uint32 index) noexcept;
    Result<Slot*> TrySlot(uint32 index) noexcept;
    void RequireOutsideNotifyGroup() const noexcept;

    // 읽기다(NetClientReplication.cpp). host를 부르지 않는다.

    // 처음 읽을 때 참조 변환을 만든다.
    Result<void> TryPrepare() noexcept;
    // 다른 월드의 것이면 거짓이다. 순번이 oldest보다 앞서면 틀린 것이다.
    Result<bool> OpenState(NetBitReader& reader, uint32 oldest,
                           const NetValueContext& context) noexcept;
    Result<void> ReadRecords(NetBitReader& reader, const NetValueContext& context) noexcept;
    Result<void> ReadRpc(NetBitReader& reader, const NetValueContext& context) noexcept;
    Result<void> ReadLargeRecord(NetBitReader& reader, const NetValueContext& context) noexcept;
    Result<void> ReadObject(NetBitReader& reader, uint32 index, bool create,
                            const NetValueContext& context) noexcept;
    Result<void> ReadCreate(NetBitReader& reader, uint32 index,
                            const NetValueContext& context) noexcept;
    Result<void> ReadUpdate(NetBitReader& reader, uint32 index, Slot& slot,
                            const NetValueContext& context) noexcept;
    // 이쪽에 없는 레벨 객체의 레코드다. 값은 버리고 구성과 토큰만 따라간다.
    Result<void> ReadStale(NetBitReader& reader, uint32 index, Slot& slot, bool create,
                           const NetValueContext& context) noexcept;
    Result<void> ReadStructure(NetBitReader& reader, uint32 baseParts,
                               Structure& structure) const noexcept;
    Result<void> ApplyStructure(NetBitReader& reader, uint32 index, Slot& slot,
                                const Structure& structure) noexcept;
    Result<void> ReadFields(NetBitReader& reader, uint32 index, Slot& slot, usize part, bool whole,
                            const NetValueContext& context) noexcept;
    Result<void> ReadSums(NetBitReader& reader, uint32 index, Slot& slot, uint32 from,
                          const NetValueContext& context) noexcept;
    // 레코드의 끝이다: 붙은 RPC와 경계 표식. 둘 다 온전하면 RPC를 받은 것으로 적는다. 표식이 틀리면
    // CorruptData다.
    Result<void> CloseRecord(NetBitReader& reader, uint32 index, const Slot& slot,
                             NetRecordGuardReader& guard) noexcept;
    // 레코드가 알린 RPC 흐름의 회차다.
    void SetStream(uint32 index, Slot& slot, uint8 stream) noexcept;
    Result<void> ReadDestroy(NetBitReader& reader, uint32 index,
                             const NetValueContext& context) noexcept;
    // 새 객체가 이 자리를 쓰기 전에 거기까지 읽은 것을 끝내야 하는지다.
    bool MustApplyBeforeReuse(const Slot& slot) noexcept;
    // 읽은 것을 적용하거나, 틀린 것이면 실패 상태로 간다.
    Result<void> CloseRead(Result<void> read, const NetValueContext& context) noexcept;
    void Remove(uint32 index, Slot& slot, NetDestroyReason reason) noexcept;
    // 없앨 객체를 지금 없앤다. 돌지 못한 RPC는 버린다. host에는 TellRemovals가 넘긴다.
    void EndDoomed(uint32 index, Slot& slot) noexcept;
    // RPC가 남지 않은 것을 없앤다. last면 메모리가 없어 돌지 못한 것 말고는 모두 없앤다. host에도
    // 넘긴다. 없앤 것이 있으면 참이다.
    bool EndAllDoomed(bool last) noexcept;
    // 없앤 것을 가리키던 필드까지 쓰고 알린다.
    void FinishDoomed(bool last, const NetValueContext& context) noexcept;
    void Drop(uint32 index, Slot& slot) noexcept;
    // 레벨에 놓인 객체를 그대로 두고 번호에서 푼다. keepTypes면 오는 레코드를 읽어서 버릴 수 있게
    // 부분의 타입을 남긴다.
    void Loosen(uint32 index, Slot& slot, bool keepTypes) noexcept;
    void RemovePart(uint32 index, Slot& slot, const Part& part, uint32 number) noexcept;
    void DropState(NetStateRef ref) noexcept;
    void ResetSlot(uint32 index, Slot& slot) noexcept;
    void Dequeue(uint32 index, Slot& slot) noexcept;
    void Enqueue(uint32 index, Slot& slot) noexcept;
    // 이 대상을 가리키는 필드를 객체에 다시 쓰게 한다.
    void RewriteUsers(const NetObjectReference& target) noexcept;
    // id의 만든 부분을 가리키는 필드를 모두 다시 쓴다.
    void RewritePartUsers(NetObjectId id, const Slot& slot) noexcept;
    void NoteMismatch(uint32 index, Slot& slot) noexcept;
    void NoteBeyondRepair(uint32 index, Slot& slot) noexcept;

    // 적용이다(NetClientReplicationApply.cpp).

    // 읽은 것을 객체에 옮기고 알린다. reach가 All이 아니면 그 객체만 한다.
    void ApplyGroup(Reach reach, const NetValueContext& context) noexcept;
    // 저장된 이름으로 찾은 객체가 달라졌으면 그것을 가리키는 필드를 다시 쓰게 한다.
    void RefreshPlaced(const NetValueContext& context) noexcept;
    void TellRemovals() noexcept;
    void SpawnQueued(Reach reach, const NetValueContext& context) noexcept;
    void SpawnObject(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    void SpawnParts(uint32 index, Slot& slot) noexcept;
    // host가 만든 것을 이 상태의 객체로 써도 되는지다.
    Result<void> CheckMade(const Part& part, ObjectHandle object) const noexcept;
    // 만들 타입이다.
    TypeId TypeToMake(const Part& part) const noexcept;
    void WriteQueued(Reach reach, const NetValueContext& context) noexcept;
    void WriteObject(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    // 다시 써야 하는데 쓰지 못한 필드다. 쓸 때까지 알리지 않는다.
    void HoldChanges(Slot& slot, NetStateRef ref) noexcept;
    // 부분 하나의 dirty 필드를 쓴다. 다음에 다시 쓸 필드를 돌려준다.
    NetFieldMask WritePart(uint32 index, Slot& slot, Part& part, Object& object,
                           const NetValueContext& context) noexcept;
    // 필드 하나(복제 번호)를 쓴다. NetSplit이면 dirty인 멤버만 쓴다.
    void WriteSource(uint32 index, Slot& slot, const Part& part, uint32 number, bool known,
                     Object& object, NetValueContext& context, NetFieldMask& remaining) noexcept;
    // schema 필드 하나를 쓰고 그것이 가리키는 대상을 적는다. 받은 값을 객체에 넣는 곳은 여기뿐이다.
    Result<void> WriteField(uint32 index, NetStateRef ref, usize field, Guid fieldId,
                            Object& object, NetValueContext& context) noexcept;
    void StoreRoles(Reach reach) noexcept;
    bool FinishRoot(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    bool FinishParts(Reach reach, uint32 index, Slot& slot,
                     const NetValueContext& context) noexcept;
    void DiscardObject(uint32 index, Slot& slot) noexcept;
    void DiscardPart(uint32 index, Slot& slot, usize part) noexcept;
    void SettleQueue(const NetValueContext& context) noexcept;
    // 복제가 끝났고 할 일도 남지 않은 객체를 놓는다.
    void ReleaseSettled(const NetValueContext& context) noexcept;
    void Release(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    // 실패 상태에서 쓰지도 알리지도 않고 놓는다.
    void ReleaseUnapplied(const NetValueContext& context) noexcept;
    // 다 쓰지 못하고 놓는 객체를 세고 알린다.
    void ReportUnfinished(uint32 index, const Slot& slot, const NetValueContext& context) noexcept;
    void ReportNotCreated(uint32 index, const Slot& slot, ErrorCode error) const noexcept;
    bool IsWaiting(const Slot& slot) const noexcept;
    // 만들기·쓰기·끝내기·옮기기 가운데 남은 것이 있는지다. 있으면 대기열에 남고, 놓지 않는다.
    bool HasWork(const Slot& slot) const noexcept;

    // 진단이다(NetClientReplicationDiagnostics.cpp).

    static constexpr usize WholeObject = MaxSize;
    void AttachWriteGuard() noexcept;
    // 끝낸 부분이면 이쪽 코드의 쓰기를 보기 시작한다.
    void WatchPart(const Slot& slot, const Part& part) noexcept;
    void UnwatchState(NetStateRef ref) noexcept;
    void UnwatchParts(const Slot& slot) noexcept;
    void UnwatchAll() noexcept;
    // 적용 기록 한 줄이다. 꺼져 있으면 아무 일도 하지 않는다. detail이 있으면 separator 뒤에
    // 붙인다.
    void NoteStep(StringView step, NetObjectId id, usize part = WholeObject, StringView detail = {},
                  StringView separator = " ") const noexcept;
    // 필드의 이름을 붙인다. 필드가 없으면 남기지 않는다.
    void NoteFields(StringView step, NetObjectId id, usize part, const NetSchema& schema,
                    const NetFieldMask& fields) const noexcept;
    // 쓰려던 필드(tried) 가운데 쓴 것(wrote_)과 못 쓴 것이다.
    void NoteWritten(NetObjectId id, usize part, const NetSchema& schema, const NetFieldMask& tried,
                     const NetFieldMask& remaining) const noexcept;

    // 자리로 옮기기다(NetClientReplicationPlace.cpp).

    // 새 객체를 끝내고 자리로 옮긴다. 할 수 있는 것이 없어질 때까지 되풀이한다. 끝내지 못한 것이
    // 있어 그것을 가리키던 필드를 다시 써야 하면 참이다.
    bool FinishQueued(Reach reach, const NetValueContext& context) noexcept;
    void ChooseStarts(Reach reach) noexcept;
    void PlaceFinished(Reach reach) noexcept;
    bool FinishReadyParts(Reach reach, const NetValueContext& context) noexcept;
    bool FinishReadyRoots(Reach reach, const NetValueContext& context) noexcept;
    // 새 객체를 끝내고, 옮길 수 있으면 옮기고, 그 새 부분을 끝낸다.
    bool StartRoot(Reach reach, uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    // 서로를 기다리는 새 객체들의 고리마다 하나를 자리를 모르는 채 끝낸다.
    bool StartCycles(Reach reach, const NetValueContext& context) noexcept;
    // 없애기로 한 새 객체 하나를, 부모가 없어도 끝낸다. orphans_가 허락하는 것만 한다.
    bool StartOrphan(Reach reach, const NetValueContext& context) noexcept;
    bool StartUnplaced(Reach reach, uint32 index, const NetValueContext& context) noexcept;
    // 고리 가운데 받은 배치와 다른 데 붙은 것을 다시 옮기게 한다.
    void MarkCycleBlockers(Reach reach) noexcept;
    void ReopenCycle(NetObjectId blocker) noexcept;
    // 막힌 조상을 기다리지 않기로 한다. 위의 것부터다.
    void PassBlockers(Reach reach) noexcept;
    void HoldQueued(Reach reach) noexcept;
    void TryPlace(uint32 index, Slot& slot) noexcept;
    void TryHold(uint32 index, Slot& slot) noexcept;
    void MarkPlace(uint32 index, Slot& slot) noexcept;
    bool HasPlacement(const Slot& slot) const noexcept;
    // 레벨에 놓인 객체는 첫 레코드가 올 때까지 배치를 받은 적이 없다.
    bool HasReceivedPlace(const Slot& slot) const noexcept;

    // 배치 부분이다(NetClientReplicationPartPlace.cpp, 6.35절).
    bool IsPartPlace(const Slot& slot, usize number) const noexcept;
    bool HasPendingParts(const Slot& slot) const noexcept;
    // 새 부분의 자리를 담은 것이 아직 다 쓰이지 않았으면 거짓이다. 버린 것은 기다리지 않는다.
    bool ArePartPlacesWritten(const Slot& slot) const noexcept;
    // 떼어 낼 객체인데 자리를 담은 부분을 다 받지 못했다. 다시 오지 않는다.
    bool LacksPartPlace(const Slot& slot) const noexcept;
    // 옮길 것이나 끝낼 것이 남은 부분이 있다.
    bool HasWaitingParts(const Slot& slot) const noexcept;
    // 루트나 부분이 아직 자리를 잡지 못했다.
    bool IsUnsettled(const Slot& slot) const noexcept;
    // 남은 부분의 까닭이다. HasWaitingParts일 때만 부른다.
    const NetPlacementAnswer& PartsAnswer(const Slot& slot) const noexcept;
    void MarkParts(uint32 index, Slot& slot) noexcept;
    void PlaceQueuedParts(Reach reach) noexcept;
    void TryPlaceParts(uint32 index, Slot& slot) noexcept;
    void TryHoldParts(uint32 index, Slot& slot) noexcept;
    // 답이 먼저 옮기라고 한 객체를 해 본다. 참이면 다시 묻는다.
    bool TryPlaceFirst(Reach reach, NetObjectId id) noexcept;
    // Ready면 붙을 곳 위의 배치 부분을 먼저 해 본 뒤의 답이다. 게임 코드가 돌 수 있다.
    NetPlacementState AskBeforeMoving(Reach reach, uint32 index, Slot& slot) noexcept;
    // 새 것이 붙을 곳 위에 아직 옮기지 못한 부분이 있어 이번에는 미룬다.
    bool WaitsForPartsAbove(Part& part, const NetPlacementAnswer& answer) noexcept;
    // 그렇게 미룬 것 가운데 더 기다릴 까닭이 없는 것을 이제 보낸다.
    void PassPartsAbove() noexcept;
    // 이것이 붙을 곳 위에 옮기지 못한 부분을 둔 객체를 하나씩 준다. first면 처음부터다. 더 없으면
    // EverySlot이다.
    uint32 NextPartsAbove(const WaitNode& rider, bool first) noexcept;
    // 새 부분을 지금 끝낼 수 있는지다. 옮길 수 있으면 먼저 옮긴다. 게임 코드가 돌 수 있다.
    bool IsPartReady(Reach reach, uint32 index, Slot& slot, usize number) noexcept;
    // Missing의 blocker를 받은 참조에서 찾는다. 자기 객체는 아니다.
    void FindMissing(uint32 index, const Slot& slot, usize part,
                     NetPlacementAnswer& answer) const noexcept;
    // 붙을 곳이 오지 않는 부분을 포기한다. 없앤 것이 있으면 참이다.
    bool GiveUpParts(uint32 index, Slot& slot) noexcept;
    // 배치 부분의 값을 다 썼는지다. 아니면 host에 묻지 않는다.
    bool IsPlacementWritten(const Slot& slot) const noexcept;
    bool IsEnding(const Slot& slot) const noexcept;
    // 끝낸 객체이고 이번에 옮길 수 있는지 볼 것이다.
    bool WantsPlace(const Slot& slot) const noexcept;
    // 이번에 끝내기로 했고 부모가 준비되기를 기다리는 새 객체다.
    bool WantsStart(const Slot& slot) const noexcept;
    const NetPlacementAnswer& AskPlacement(uint32 index, Slot& slot) noexcept;
    Slot* FindSlot(NetObjectId id) noexcept;

    // 기다림의 진단이다(NetClientReplicationWait.cpp).

    // 이것이 기다리는 것이다. 루트거나 부분 하나다.
    NetPlacementAnswer AskNode(NetObjectId object, uint32 part) noexcept;
    NetPlacementAnswer AskPart(uint32 index, const Slot& slot, usize number) noexcept;
    // 아직 끝나지 않은 객체를 자리를 모르는 채 끝내면, 거기서 막힌 것이 풀려 이 객체도 제자리에
    // 갈 수 있는지다.
    StartHelp StartUnblocks(uint32 index) noexcept;
    // 메모리가 없으면 아직 놓지 말라는 답이다.
    WaitTrace TraceWait(uint32 index, WaitFrom from = WaitFrom::Object) noexcept;
    void AddCandidate(uint32 index, uint32 reached) noexcept;
    // 후보에서 고리마다 하나를 골라 chosen을 세운다. 후보가 아닌 것의 chosen은 모두 거짓이어야
    // 한다. 후보가 없으면 거짓이다.
    bool ChooseFromCycles(WaitFrom from) noexcept;
    WaitReason ReasonOf(uint32 index, Slot& slot) noexcept;
    // 부모를 기다리는 객체의 기다림이, 에셋을 읽는 중인 객체에서 끝나는지다.
    bool IsWaitOverdue(uint32 index, Slot& slot) noexcept;
    // 이만큼 이어서 기다린 객체를 알리고, 떼어 낼 객체면 놓는다.
    static constexpr uint64 WaitLimitNs = 5'000'000'000;
    static constexpr uint32 WaitLimitSeconds = 5;
    // 오래 기다린 것을 알린다.
    void NoteWaits(uint64 nowNs) noexcept;
    void ReportWaits(WaitReason reason, uint32 count, uint32 example) noexcept;

    // 글이다(NetClientReplicationText.cpp).
    void DescribeWait(const Slot& slot, uint64 nowNs, StringBuilderBase& out) const noexcept;
    void DescribePart(const Slot& slot, usize number, StringBuilderBase& out) const noexcept;
    // 레벨에 놓인 뒤 아직 아무 값도 오지 않았다.
    bool IsAsPlaced(const Slot& slot) const noexcept;

    // 오래 기다린 객체를 놓는다(NetClientReplicationPlace.cpp).

    // 오지 않을 부모를 오래 기다린, 떼어 낼 객체를 놓는다.
    void ReleaseOverdue(const NetValueContext& context) noexcept;
    bool ForceOneOfCycle() noexcept;
    // 이 자리의(EverySlot이면 모든) 떼어 낼 객체에 forced를 세운다.
    void MarkForced(uint32 index) noexcept;
    // forced인 객체의 떼어 내기를 지금 끝낸다.
    void ForceRelease(const NetValueContext& context) noexcept;
    // 부모가 오지 않는 forced 객체를 끝낼 때의 자리에 둔다. 없앤 것이 있어 그것을 가리키던 필드를
    // 다시 써야 하면 참이다.
    bool PlaceForced(const NetValueContext& context) noexcept;
    // forced인 것을 끝낸다. 끝내지 못한 것을 가리키던 필드는 다시 쓴다. 그런 것이 있었으면 참이다.
    bool FinishForced(const NetValueContext& context) noexcept;
    // 둘 곳을 몰라 없앴으면 참이다. slot은 빈 자리가 된다.
    bool UseFinalPlace(uint32 index, Slot& slot, const NetValueContext& context) noexcept;

    // 통지다(NetClientReplicationNotify.cpp).

    // 쓰기 전의 값을 남긴다. 실패하면 쓰지 않는다.
    Result<NetFieldChange*> BeginChange(Slot& slot, const Part& part, uint32 number,
                                        const Object& object,
                                        const NetValueContext& given) noexcept;
    // 알릴 때 줄 이전 값을 남긴다. 복사할 수 없는 값이면 그렇게 적고 성공한다.
    Result<void> KeepPrevious(NetFieldChange& change, const NetTypeSchema& type,
                              const Object& object, const NetValueContext& given) noexcept;
    // 지금 값을 쓰기 전과 견준다.
    void Compare(NetFieldChange& change, const Object& object) noexcept;
    // 끝내는 동안 덮인 첫 값을 찾아 다시 쓰게 한다. 찾았으면 참이다.
    bool CheckFirstValues(Reach reach, const NetValueContext& context) noexcept;
    bool CheckFirstValue(Slot& slot, NetFieldChange& change,
                         const NetValueContext& context) noexcept;
    // 다 쓰지 못한 필드를 지금 값으로 끝낸다.
    void CloseChanges(Slot& slot) noexcept;
    void TellChanges(Reach reach) noexcept;
    // 부분과 필드의 순서로 놓는다. 미뤘던 것이 섞여 적힌 순서와 다를 수 있다.
    static void SortChanges(Slot& slot) noexcept;
    // 이 객체의 kind인 것을 알린다.
    void TellObject(uint32 index, Slot& slot, NetApplyKind kind) noexcept;
    // 루트가 끝나는 중이면 거짓이다.
    bool TellChange(NetObjectId id, ObjectHandle root, ObjectHandle object,
                    const NetTypeSchema& type, NetFieldChange& change) noexcept;
    NetElementIndices DescribeElements(const NetTypeSchema& type, const NetFieldChange& change,
                                       const Object& object) noexcept;
    void TellRoles(Reach reach) noexcept;
    void ReportSuppressed(ObjectHandle object, Guid field, uint32 count,
                          const NetValueContext& context) noexcept;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetObjectHost* host_;
    const NetSchemaTable* table_;
    NetPlacedDirectory* placed_;
    NetStateStore store_{NetStoreSide::Receiving};
    NetReferenceIndex uses_;
    // 지금 쓰는 필드의 대상이다.
    Array<NetReferenceTarget> targets_;
    UniquePtr<NetClientReferences> references_;
    UniquePtr<NetSumReferences> sumReferences_;
    UniquePtr<NetCompareReferences> compareReferences_;
    // references_ 뒤에 만들고 먼저 없앤다.
    mutable NetRpcMeter rpcMeter_; // rpcs_가 끝날 때까지 센다
    mutable NetRpcLog rpcLog_;     // 이것도 그렇다
    UniquePtr<NetRpcInbox> rpcs_;
    Array<UniquePtr<Page>> pages_;
    // Registry의 자리마다 그 객체를 마지막으로 가졌던 복제 자리다. 지우지 않으므로 찾은 뒤 견준다.
    Array<uint32> indexOf_;
    // 메모리가 없어 indexOf_에 적지 못한 객체가 있다. 못 찾으면 모두 훑는다.
    bool indexPartial_ = false;
    // 객체에 옮길 것이 있는 자리다. 실린 순서이고 겹치지 않는다(Slot::queued). 용량은 언제나 살아
    // 있는 객체 수 이상이라, 필드를 다시 쓰게 하는 일은 실패하지 않는다.
    // 예측하는 동안 그 필드의 통지를 막는다.
    class PredictedFilter final : public NotifyFilter {
    public:
        explicit PredictedFilter(const NetClientReplication& owner) noexcept : owner_(owner) {
        }

        bool IsMuted(ObjectHandle object, const Guid& field) const noexcept override;

    private:
        const NetClientReplication& owner_;
    };

    // reference가 예측하는 부분이면 그것이다.
    Part* FindPredicted(const NetObjectReference& reference) noexcept;
    void StopPredicting(const NetObjectReference& reference, Part& part) noexcept;
    Result<void> PlacePredicted(uint32 index, Slot& slot, Part& part,
                                const NetValueContext& context) noexcept;
    // 기다리던 값을 모두 버리고 마지막에 받은 것을 쓰게 한다. 그런 것이 있었으면 참이다.
    bool FinishTimed(uint32 index, const Slot& slot) noexcept;
    // 지금 읽는 레코드의 이 필드를 그 tick을 볼 때까지 쓰지 않을 것인지다.
    bool IsTimed(const Slot& slot, const Part& part, uint32 field) const noexcept;
    // 새 값을 실은 tick을 볼 때까지 before를 객체에 둔다. 거짓이면 바로 써야 한다.
    bool KeepUntilSeen(uint32 index, NetStateRef ref, uint32 field,
                       NetComparedValue&& before) noexcept;
    void MarkTimed(uint32 index, NetStateRef ref, uint32 field) noexcept;
    // 상태의 값을 더 쓰지 않을 때 부른다. 가리키던 것과 기다리던 값을 잊는다.
    void ForgetWrites(NetStateRef ref) noexcept;
    // 받은 값을 객체에 쓰지 않을 필드인지다.
    bool IsHeldBack(const Slot& slot, const Part& part, uint32 number) const noexcept;

    // 보는 시각을 기다리는 값이다. 처음 쓸 때 만든다.
    UniquePtr<NetTimedFields> timed_;
    uint32 viewTick_ = 0;
    PredictedFilter predictedFilter_{*this};
    // FindMispredicted가 받은 값을 바꿔 담는 자리다.
    NetPredictedState renumbered_;
    NetObjectReference predicted_[NetMaxPredictedParts];
    uint32 predictedCount_ = 0;
    uint32 predictedTick_ = 0;
    bool isReconciling_ = false;
    bool endsPrediction_ = false; // 일하는 동안 EndPrediction을 불렀다
    Array<uint32> queue_;
    // 온 순서다. 레코드를 읽기 전에 그 레코드의 몫을 잡아 둔다.
    Array<Removal> removals_;
    // 지금 알리는 필드의 원소별 변경이다.
    NetElementDiff elements_;
    // 이미 로그로 알린 필드다: 새 객체가 덮은 것, 값을 쓰는 동안 고친 것, 이전 값을 복사하지 못한
    // 것.
    Array<Guid> reportedOverwrites_;
    Array<Guid> reportedSuppressions_;
    Array<Guid> reportedCopies_;
    // 합이 달랐던 객체다.
    Array<NetObjectId> mismatches_;
    Array<uint8> sumScratch_;
    uint32 liveCount_ = 0;
    usize doomedCount_ = 0; // doomed인 자리의 수다
    // 이 적용까지 오지 않은 부모를 없는 것으로 칠 객체다(StartOrphan).
    enum class Orphans : uint8 {
        None,
        One, // orphan_과 그것이 기다리는 것
        All,
    };
    Orphans orphans_ = Orphans::None;
    uint32 orphan_ = 0;
    uint32 lastRevision_ = 0;
    // 지금 읽는 레코드의 순번이다. 메시지는 lastRevision_보다 앞설 수 있다.
    uint32 readRevision_ = 0;
    uint32 lastServerTick_ = 0;
    uint32 readServerTick_ = 0; // readRevision_의 것이다
    // 지금 적용하는 묶음의 순번이다(적용 기록). 받은 것이 없는 적용이면 0이다.
    uint32 stepRevision_ = 0;
    // 부모를 기다리는 시한의 시계다. ApplyPending마다 간다. 이쪽이 멈춰 있던 동안에는 부모도
    // 만들어지지 않았다. 접속이 끝난 뒤에도 이어지므로 끝점의 것을 쓰지 않는다.
    NetWatchedClock waitClock_;
    // 읽은 frame과 메시지의 수다.
    uint32 frame_ = 0;
    // 기다리는 떼어 내기가 있는지 본 frame이다(MustApplyBeforeReuse).
    uint32 lookedIn_ = 0;
    // 기다림을 따라갈 때 쓴다. waitSerial_은 늘기만 한다.
    Array<WaitNode> waitStack_;
    Array<WaitNode> waitVisited_;
    uint64 waitSerial_ = 0;
    // 서로 기다리는 것들에서 고를 때의 후보다. 용량은 queue_처럼 미리 잡는다.
    Array<WaitCandidate> candidates_;
    uint64 chooseSerial_ = 0; // 늘기만 한다
    // 배치의 답이 달라질 수 있는 일을 할 때마다 는다.
    uint64 progress_ = 1;
    TypeId placementType_;
    TypeId partPlacementType_;
    uint32 maxObjects_;
    uint32 maxNewNames_;
    uint32 indexBits_ = 0; // 첫 frame에서 정해진다
    uint8 worldEpoch_ = 0;
    bool recordGuards_ = false;
    bool checksum_ = false;
    bool verifyPlaced_ = false;
    bool logApply_ = false;
    // 불일치 목록이 찼다고 이미 알렸다.
    bool mismatchesFull_ = false;
    bool working_ = false;
    // 되풀이의 이번 바퀴에 위의 부분을 기다리느라 미룬 것이 있다(FinishQueued).
    bool partsAboveLeft_ = false;
    bool listsPartsAbove_ = false; // NextPartsAbove가 묻고 있다
    // None이 아니면 실패 상태다.
    ErrorCode failure_ = ErrorCode::None;
    bool typeMismatch_ = false;
    // 마지막 WritePart가 객체에 쓴 필드다(적용 기록).
    NetFieldMask wrote_{};
    NetClientLevels levels_;
    // warnClientWrites이고 걸었을 때만 있다. 감시하는 객체는 언제나 상태가 있고 끝낸 것이다.
    UniquePtr<NetClientWriteGuard> writeGuard_;
};

} // namespace rocks::net
