#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/NetStageClock.h>
#include <NetBase/NetJobRunner.h>
#include <NetReplication/NetDeepConst.h>
#include <NetReplication/NetFilterSet.h>
#include <NetReplication/NetGroupSet.h>
#include <NetReplication/NetInterest.h>
#include <NetReplication/NetMessageSender.h>
#include <NetReplication/NetObjectOrigin.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetPlacedDirectory.h>
#include <NetReplication/NetRpcLog.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetScopeHistory.h>
#include <NetReplication/NetSendTable.h>
#include <NetReplication/NetServerLevelId.h>
#include <NetReplication/NetStateCapture.h>
#include <NetReplication/NetStateText.h>
#include <NetReplication/NetStateStore.h>
#include <NetReplication/NetTouch.h>
#include <NetReplication/NetTrafficLog.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetReliableChannel.h>

namespace rocks::net {

class NetFieldReports;
class NetRpcOutbox;
class NetServerLevels;
class NetServerReferences;
class NetStateNoteWriter;
class NetSumReferences;
class NetTextNotes;
class NetTrafficMeter;
struct NetStateNote;
struct NetStateWriter;

// 객체를 어느 연결에 보내는지다. 그룹(NetObjectDesc::group)은 어느 것이든 따로 본다.
enum class NetObjectFilter : uint8 {
    Always,
    OwnerOnly,
    // 소유 연결과 가까운 연결이다. 등록하거나 이것으로 바꾼 뒤 NetServerReplication::Interest()에
    // 묶음과 자리를 준다. 묶음을 주기 전에는 판정하지 않는다.
    Spatial,
    // 소유 연결과, 이름으로 정한 NetFilter가 고른 연결이다(7.25·7.26절). 그 이름의 필터가 없으면
    // 소유 연결뿐이다. 등록하거나 이것으로 바꾼 뒤 NotePlace로 자리를 준다. 그 전에는 판정하지
    // 않는다.
    Custom,
};

// 받는 쪽이 루트를 만들 때 함께 생기는 subobject 하나다.
struct NetBasePart {
    // null이면 빈 자리다. 받는 쪽은 그 부분을 만든 뒤 바로 없앤다.
    ObjectHandle object{};
    // 받는 쪽에 생기는 타입이다. 빈 자리면 있어야 한다. object가 있으면 비워 두어도 되고, 채우면 그
    // 타입과 같아야 한다.
    TypeId type{};
};

// 객체 하나를 받을 연결을 정하는 것이다(NetServerReplication::SetAudience).
struct NetObjectAudience {
    NetObjectFilter filter = NetObjectFilter::Always;
    bool keepWhenOutOfScope = false;
    // 0이면 없다.
    uint32 owner = 0;
    NetGroupId group{};
    // 이름은 filter가 Custom일 때만 쓴다.
    NetCustomFilter custom{};
    // Custom일 때 판정을 함께 쓸 객체다(FollowJudgement). null이면, 필터나 값이 바뀔 때 스스로
    // 정하게 되고 그대로면 지금의 것을 둔다.
    NetObjectId judgeAs{};
};

// 연결마다의 레코드의 표에서 page 하나에 드는 객체의 수다.
inline constexpr uint32 NetRecordPageSlots = 4;

// 연결 하나가 한꺼번에 보는 객체의 수다. 카메라가 옮겨 가는 동안 둘이다.
inline constexpr uint32 NetMaxViewTargets = 2;

// 다른 객체보다 먼저 보낼 연결이다(Docs/Design/GameNetworking 7.18절). 조종하는 연결과 시점
// 대상으로 정한 연결(SetViewTargets)에는 이것과 무관하게 먼저 보낸다.
enum class NetRequired : uint8 {
    None,
    Owner, // 소유 연결
    All,
};

// 객체를 얼마나 자주, 다른 것과 견주어 얼마나 먼저 보내는지다(7.18·7.19절).
struct NetObjectSchedule {
    // 회선이 모자랄 때 차지하는 몫이다. 순위가 아니다. 낮은 것도 기다리면 간다. 0보다 크고
    // 유한하다.
    //
    // 거리·소유와 곱한 값을 0.01–100으로 자른다. 양 끝을 함께 쓰고 회선이 오래 밀리면(패스마다 한
    // 패킷이면 300패킷쯤) 가장 낮은 것은 그동안 가지 못할 수 있다.
    float priority = 1.0f;
    // 두 번 보내는 사이의 평균 패스 수다. 1 이상이다. 밀린 것은 다음 번과 이보다 가까울 수 있다.
    // 만들기, 없애기, RPC, 역할과 구성의 변화는 기다리지 않는다.
    uint8 minInterval = 1;
    // 멀수록 드물게 보낸다(NetSendSettings::intervals). 소유 연결과 먼저 보낼 연결은 빼고다.
    bool usesDistance = true;
};

struct NetObjectDesc {
    ObjectHandle root{};
    // 기본 subobject다. 받는 쪽이 같은 타입의 객체를 만들면 같은 순서로 생기는 것이어야 한다.
    // 이쪽에서 이미 없어진 것도 빼지 않고 빈 자리로 둔다. 빼면 뒤의 순서가 어긋난다.
    Span<const NetBasePart> subobjects{};
    NetObjectFilter filter = NetObjectFilter::Always;
    NetRequired required = NetRequired::None;
    NetObjectSchedule schedule{};
    // 범위에서 나가도 받는 쪽 객체를 없애지 않는다. 다시 들어오면 그사이의 변경만 보낸다.
    bool keepWhenOutOfScope = false;
    // 소유 연결이다(AddConnection). 0이면 없다.
    uint32 owner = 0;
    // 이 객체를 조종하고 예측하는 연결이다. 0이면 없다.
    uint32 controller = 0;
    // null이 아니면 이 그룹에 든 연결에만 보낸다(AddGroup).
    NetGroupId group{};
    // 받는 쪽이 클래스가 아니라 prefab에서 만들 것이면 그 자리다. 등록한 뒤에는 바뀌지 않는다.
    // 레벨에 놓인 객체(Levels())면 비운다.
    NetObjectOrigin origin{};
    // 이름은 filter가 Custom일 때만 쓴다.
    NetCustomFilter custom{};
};

// 등록한 객체 하나를 이루는 것이다.
struct NetObjectPart {
    // 등록 때의 subobject가 빠졌거나 빈 자리로 등록했으면 null이다. 받는 쪽과 순서를 맞추려고
    // 자리는 남긴다.
    ObjectHandle object{};
    uint32 schema = 0; // NetSchemaTable의 번호
    // 실행 중에 더한 것의 번호다. 등록 때부터 있던 것은 0이다.
    uint32 serial = 0;
    // StopReplication 뒤의 상태다. 그 전에는 비어 있다.
    NetStateRef last{};
};
static_assert(sizeof(NetObjectPart) == 32);

struct NetServerReplicationDesc {
    // 자리의 수다. 자리 0은 쓰지 않으므로 객체는 하나 적게 들어간다. 2–2^24.
    uint32 maxObjects = 131'072;
    // 레코드마다 길이와 표식을 싣는다. 받는 쪽과 같아야 한다.
    bool recordGuards = false;
    // 0이 아니면 레코드 이만큼마다 하나에 상태의 합을 실어 받는 쪽이 견주게 한다. 켜면 모든
    // 레코드가 길어진다. 받는 쪽의 checksum도 켜야 한다.
    uint32 checksumInterval = 0;
    // 복제 그룹의 수다. 65,536까지다.
    uint32 maxGroups = 4096;
    // 이름·에셋·클래스에 매기는 번호의 수다. 0–65,535. 넘으면 번호 없이 내용을 매번 싣는다.
    uint32 maxTokens = 65'535;
    // 첫 패스의 순번은 이것 + 1이다.
    uint32 lastRevision = 0;
    // 이 월드의 번호다. 하위 4 bit만 싣는다. 받는 쪽의 것과 다르면 받는 쪽이 frame을 건너뛴다.
    uint8 worldEpoch = 0;
    // 레벨에 놓인 객체가 저장된 그대로면 보내지 않는다(SetFirstTouch). 끄면 모두 보낸다.
    bool skipUntouched = true;
    // 복제하지 않는 객체를 가리켜도 알리지 않을 필드다(ReportMissingTargets). TryInitialize가
    // 복사한다.
    Span<const Guid> allowedMissing{};
    // 있으면 복제하지 않는 레벨의 객체를 저장된 이름으로 가리킨다. 복제보다 오래 살아야 한다.
    NetPlacedDirectory* placed = nullptr;
};

// 연결 하나가 객체 하나를 어디까지 아는지다(6.6절).
enum class NetRecordState : uint8 {
    None,
    Creating, // 생성 레코드가 아직 확정되지 않았다
    Present,
    Destroying, // 파괴 레코드가 아직 확정되지 않았다
    Paused,     // 범위에서 나갔지만 받는 쪽 객체는 남아 있다(keepWhenOutOfScope)
    // 레벨에 놓인 객체의 번호를 보냈지만 도착을 확인하지 못했다. 어떤 레코드도 가지 않는다.
    Binding,
};

// RPC를 주고받을 때 보는, 연결 하나가 객체 하나를 어디까지 아는지다
// (Docs/Design/GameNetworking 8.14·8.16절).
struct NetRpcPeer {
    // 멈췄으면 Paused다. 옛 번호이거나 모르는 객체면 None이다.
    NetRecordState state = NetRecordState::None;
    // 지금 흐름의 회차다. 이 연결에서 온 RPC의 것과 다르면 앞 객체의 것이다.
    uint8 stream = 0;
    // 지금 이 연결이 소유한다.
    bool owned = false;
    // 상대가 지금의 역할을 확인했다. 거짓이면 옛 역할로 보낸 것일 수 있다.
    bool roleConfirmed = false;
};

// 서버의 복제가 객체 수에 비례해 쓰는 메모리다. 전체는 NetAllocationStats로 본다.
struct NetReplicationMemory {
    // 객체의 양자화한 상태와 그것을 담는 데 쓰는 목록이다. 연결이 함께 쓴다.
    usize storeBytes = 0;
    // 모든 연결의 레코드, 보낼 것, 관심의 표를 더한 것이다.
    usize connectionBytes = 0;
};

// schema 하나의 누적 수다.
struct NetSchemaTraffic {
    uint64 records = 0;
    uint64 creates = 0;
    uint64 bits = 0;
    uint64 resent = 0; // 손실로 되돌린 레코드
    uint64 large = 0;  // 한 패킷에 들어가지 않아 메시지로 보낸 레코드
};

// 연결 하나의 초기 집합이 어디까지 갔는지다(NetServerReplication::BeginInitialSync).
struct NetInitialSync {
    // 찍을 때 세기 시작한 객체다.
    uint32 objects = 0;
    // 그 가운데 상대가 받았는지 아직 모르는 것이다.
    uint32 remaining = 0;
    // 지금 메시지 하나에도 들어가지 않아 상대가 한 번도 받지 못한 객체다. 기다리지 않는다.
    uint32 blocked = 0;
};

// 한 연결이 예측하는 객체의 상한이다. 예측 묶음의 구성원 수(NetMaxInputMembers)와 같다.
inline constexpr uint32 NetMaxControlledObjects = 16;

// 한 연결이 예측하는 객체들의 Predicted 필드가 가장 클 때의 합이 이 안이어야 한다. 넘으면 한 패킷에
// 들지 않아 클라이언트가 한 tick의 상태를 통째로 얻지 못한다. 나머지는 frame의 머리와 다른 필드의
// 몫이다.
inline constexpr uint64 NetMaxGroupStateBits = 7'200;

// 처음에만 보내는 필드를 누구에게 그렇게 할지다(NetServerReplication::SetInitialOnlyFields).
enum class NetInitialOnlyFor : uint8 {
    Everyone,
    // 객체를 조종하는 연결만이다. 나머지는 바뀔 때마다 받는다.
    Controller
};

// 권한 쪽의 복제다(Docs/Design/GameNetworking 6·7장). 등록한 객체의 상태를 연결마다 필요한 만큼
// State frame에 싣고, 패킷의 결말로 연결이 가진 상태를 따라간다. 세션과 World를 모른다.
//
// Registry의 소유 스레드에서만 쓴다. registry·schemas·table은 이것보다 오래 살아야 한다. World마다
// 하나를 만든다. 월드를 바꿀 때 이어 쓰지 않는다.
//
// 객체는 회수되기 전에 Unregister한다. 이름 필드는 Registry의 이름 표를 쓴다. 넘겨받는 context의
// references는 보지 않는다.
//
// 사용 예:
//   NetServerReplication replication(registry, access, schemas, table);
//   if (auto ready = replication.TryInitialize({}); !ready) { return ready; }
//   auto id = replication.Register({.root = actor.Handle()});
//   auto connection = replication.AddConnection(link.NextPacketNumber());
//   ...
//   // 송신 때마다
//   replication.BeginPass(tick, context);
//   replication.JudgePass({.nowMs = now, .tickMs = 16.7});
//   replication.Rpcs().BeginPass(nowNs);
//   replication.SendLarge(connection.Value(), sender, context);
//   // NetConnectionClient::WriteFrames
//   return replication.WriteState(connection.Value(), packet, context);
//   // NetConnectionClient::OnPacketFate
//   replication.OnPacketFate(connection.Value(), fate);
//   // NetConnectionClient::OnMessageDelivered
//   replication.OnMessageDelivered(connection.Value(), sequence);
class NetServerReplication {
public:
    ROCKS_NETREPLICATION_API NetServerReplication(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  NetSchemaCache& schemas,
                                                  const NetSchemaTable& table) noexcept;
    ROCKS_NETREPLICATION_API ~NetServerReplication();
    NetServerReplication(const NetServerReplication&) = delete;
    NetServerReplication& operator=(const NetServerReplication&) = delete;

    // 한 번 부른다. 오류: 잘못된 값이면 InvalidArgument, ObjectRegistry::SetNetDirtySink의 오류,
    // OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void>
    TryInitialize(const NetServerReplicationDesc& desc) noexcept;

    // 복제를 시작한다. 다음 BeginPass가 처음 상태를 읽는다. 실패하면 아무것도 바뀌지 않는다. 오류:
    // 이미 등록한 객체가 있으면 AlreadyExists, 객체나 빈 자리의 타입이 table에 없으면 NotFound,
    // 없는 연결·그룹이나 너무 많은 subobject, 빈 자리에 타입이 없거나 NetBasePart::type이 객체의
    // 타입과 다르거나(table에 없는 것도) 보낼 수 없는 origin이면 InvalidArgument, 자리가 없으면
    // CapacityExceeded, NetStateCapture::Add의 오류.
    //
    // 등록을 풀지 않은 채 회수된 다른 객체는 여기서 등록이 풀린다. 실패해도 그렇다. AddSubobject와
    // StopReplication도 같다.
    ROCKS_NETREPLICATION_API Result<NetObjectId> Register(const NetObjectDesc& desc,
                                                          const NetValueContext& context) noexcept;

    // 복제를 끝내고, 객체를 알던 연결에 파괴를 알린다. 옛 번호면 아무것도 하지 않는다. 자리는 모든
    // 연결이 파괴를 확인한 뒤에 다시 쓴다.
    ROCKS_NETREPLICATION_API void Unregister(NetObjectId id) noexcept;
    // 받는 쪽도 함께 내리는 레벨의 객체다. 남은 RPC를 파괴에 싣지 않고 버린다. 경고하지 않는다.
    ROCKS_NETREPLICATION_API void UnregisterWithLevel(NetObjectId id) noexcept;

    // 복제를 끝내지만 받는 쪽의 객체는 남긴다(UE TearOff). 지금 값을 마지막으로 보낸 뒤 알리므로,
    // 이 함수가 돌아온 뒤에는 객체를 없애도 된다. 멈춰 있던(Paused) 연결에는 마지막 값 없이
    // 알리기만 한다. 아직 만들지 않은 연결에는 아무것도 가지 않는다. 옛 번호면 아무것도 하지
    // 않는다.
    //
    // 이미 파괴 요청한 객체면 마지막으로 담은(BeginPass) 값이 간다. 지금 값을 남기려면 파괴
    // 요청보다 먼저 부른다. 처음 상태를 한 번도 다 담지 못한 subobject(파괴 요청했거나 메모리가
    // 없을 때)는 빠지고, 루트가 그렇다면 Unregister와 같다. 레벨의 객체는 그래도 마지막 값 없이
    // 남긴다. 받는 쪽에서 지우면 되살릴 길이 없다.
    ROCKS_NETREPLICATION_API void StopReplication(NetObjectId id,
                                                  const NetValueContext& context) noexcept;

    // 실행 중에 생긴 subobject를 더한다. 다음 BeginPass가 처음 상태를 읽는다. 실패하면 아무것도
    // 바뀌지 않는다. 오류: 옛 번호나 딸린 것(NetObjectOrigin::companion)이면 InvalidArgument,
    // 부분이 256개면 CapacityExceeded, 그 밖은 Register와 같다.
    //
    // 표에 없는 타입은 as로 더한다: 물려받은 타입 가운데 표에 있고 복제 필드가 같은 것이다. 실제
    // 타입을 함께 보내므로 받는 쪽은 같은 타입을 만든다. 받는 쪽에 그 타입이 없으면 그쪽에만 없다.
    // as에 없는 복제 필드가 있거나 물려받은 것이 아니면 InvalidArgument다.
    //
    // 사용 예:
    //   // 필드를 더하지 않은 component. 표에는 Component만 있다
    //   replication.AddSubobject(id, mesh, context, ObjectTypeIdOf<Component>());
    ROCKS_NETREPLICATION_API Result<void> AddSubobject(NetObjectId id, ObjectHandle object,
                                                       const NetValueContext& context,
                                                       TypeId as = {}) noexcept;

    // subobject를 뺀다. 받는 쪽에서도 없어진다. 등록 때의 것도 뺄 수 있다. 회수되기 전에 부른다.
    // 이 타입에만 있던 이름의 SetFieldGroup은 지워진다. 다시 더하면 다시 정한다.
    // 오류: 등록한 subobject가 아니면(루트 포함) NotFound. 처음 상태를 담기 전에 파괴 요청한 것도
    // 스스로 빠지므로 NotFound일 수 있다. 무시해도 된다.
    ROCKS_NETREPLICATION_API Result<void> RemoveSubobject(ObjectHandle object) noexcept;

    // 루트나 subobject의 번호다. 어느 쪽이든 루트의 번호이고, 없으면 null이다.
    ROCKS_NETREPLICATION_API NetObjectId Find(ObjectHandle object) const noexcept;

    // 이 루트나 subobject를 가리키는 필드에 실을 값이다. 등록하지 않은 객체면 null이다.
    ROCKS_NETREPLICATION_API NetObjectReference FindReference(ObjectHandle object) const noexcept;

    // 번호가 없어도 레벨에 저장된 이름으로 가리킬 수 있는 객체인지다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<bool> IsPlaced(ObjectHandle object) const noexcept;

    ROCKS_NETREPLICATION_API bool IsRegistered(NetObjectId id) const noexcept;
    // FindReference가 준 번호가 아직 그 객체를 가리키는지다.
    ROCKS_NETREPLICATION_API bool HasPart(const NetObjectReference& reference) const noexcept;

    // 번호가 가리키는 부분이다. 빠졌거나 옛 번호면 null이다. Parts와 같은 때까지 유효하다.
    ROCKS_NETREPLICATION_API const NetObjectPart*
    PartOf(const NetObjectReference& reference) const noexcept;

    // 루트가 앞이고 subobject가 등록한 순서로 뒤다. 옛 번호면 비어 있다. 객체나 subobject를 더하고
    // 빼는 함수, StopReplication, BeginPass 가운데 먼저 부르는 것까지 유효하다.
    ROCKS_NETREPLICATION_API Span<const NetObjectPart> Parts(NetObjectId id) const noexcept;
    // 이 부분의 schema가 물려받은 타입의 것이면 실제 타입이다(AddSubobject의 as). 아니거나 이
    // 객체의 부분이 아니면 null이다.
    ROCKS_NETREPLICATION_API TypeId OwnTypeOf(NetObjectId id, ObjectHandle part) const noexcept;

    // 등록할 때 준 출처다. 없거나 옛 번호면 빈 값이다. 등록을 풀 때까지 유효하다.
    ROCKS_NETREPLICATION_API NetObjectOrigin OriginOf(NetObjectId id) const noexcept;

    // 딸린 것(NetObjectOrigin::companion)인지다. 옛 번호면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsCompanion(NetObjectId id) const noexcept;

    // 소유 연결이다. 없거나 옛 번호면 0이다.
    ROCKS_NETREPLICATION_API uint32 OwnerOf(NetObjectId id) const noexcept;

    // 객체의 그룹이다(SetObjectGroup). 없거나 옛 번호면 null이다.
    ROCKS_NETREPLICATION_API NetGroupId GroupOf(NetObjectId id) const noexcept;

    // 지금의 필터다. 옛 번호면 OwnerOnly다.
    ROCKS_NETREPLICATION_API NetObjectFilter FilterOf(NetObjectId id) const noexcept;

    // 소유 연결을 바꾼다. 0이면 없앤다. 오류: 옛 번호나 없는 연결이면 InvalidArgument.
    ROCKS_NETREPLICATION_API Result<void> SetOwner(NetObjectId id, uint32 connection) noexcept;

    // 조종하는 연결이다. 없거나 옛 번호면 0이다.
    ROCKS_NETREPLICATION_API uint32 ControllerOf(NetObjectId id) const noexcept;

    // 이 객체의 Predicted 필드가 가장 클 때의 합이다. 부분의 것도 든다. 옛 번호면 0이다.
    ROCKS_NETREPLICATION_API uint64 PredictedBitsOf(NetObjectId id) const noexcept;

    // 조종하는 연결을 바꾼다. 그 연결에서 객체의 역할이 Controlling이 되고 Predicted 필드가 예측
    // 정밀도로 간다. 범위와 소유는 바뀌지 않는다. 0이면 없앤다. 오류는 SetOwner와 같다.
    ROCKS_NETREPLICATION_API Result<void> SetController(NetObjectId id, uint32 connection) noexcept;

    // 등록할 때 정한 filter와 keepWhenOutOfScope를 바꾼다. customName은 filter가 Custom일 때의
    // 이름이고 filterData는 그대로다. 범위에서 나간 연결의 객체는
    // keepWhenOutOfScope면 멈추고 아니면 없어진다. 멈춰 있던 것도 keepWhenOutOfScope를 끄면
    // 없어진다. 레벨에 놓인 객체(Levels())는 keepWhenOutOfScope가 언제나 참이다. 오류: 옛 번호면
    // InvalidArgument. 필터의 이름을 적을 메모리가 없으면 OutOfMemory이고, 다시 부를 때까지 소유
    // 연결에만 보낸다. 앞의 것을 두면 감추려던 것이 계속 간다.
    ROCKS_NETREPLICATION_API Result<void> SetFilter(NetObjectId id, NetObjectFilter filter,
                                                    bool keepWhenOutOfScope,
                                                    Name customName = {}) noexcept;

    // filter, keepWhenOutOfScope, 소유 연결, 그룹, 사용자 필터를 한꺼번에 바꾼다. 계속 받을 연결은
    // 끊기지 않는다. 바뀐 것이 있으면 참이다. 오류: 옛 번호나 없는 연결·그룹이면 InvalidArgument,
    // OutOfMemory. 실패하면 바뀌지 않는다. 다만 필터의 이름을 적을 메모리가 없을 때는 SetFilter와
    // 같다.
    ROCKS_NETREPLICATION_API Result<bool> SetAudience(NetObjectId id,
                                                      const NetObjectAudience& audience) noexcept;
    // leader의 것과 같게 한다. leader가 바뀌어도 따라가지 않으므로 다시 부른다. leader가 필터의
    // 이름을 적지 못한 것이면 함께 감춘다. 오류: 옛 번호면 InvalidArgument, SetAudience의 오류.
    ROCKS_NETREPLICATION_API Result<bool> CopyAudience(NetObjectId id, NetObjectId leader) noexcept;
    // CopyAudience를 불러도 바뀔 것이 없는지다. 옛 번호면 거짓이다.
    ROCKS_NETREPLICATION_API bool HasAudienceOf(NetObjectId id, NetObjectId leader) const noexcept;

    // 사용자 필터(NetObjectFilter::Custom)다.

    // 이름으로 찾는 필터를 더한다. filter는 뺄 때까지 산다. 이미 그 이름을 쓰는 객체는 다음
    // JudgePass에 묻는다. 오류는 NetFilterSet::TryAdd와 같다.
    ROCKS_NETREPLICATION_API Result<void> AddFilter(Name name, const NetFilter& filter) noexcept;
    Result<void> AddFilter(Name name, const NetFilter&& filter) = delete;
    // 돌아온 뒤로는 필터를 부르지 않는다. 쓰던 객체는 다음 JudgePass부터 소유 연결에만 간다. 없는
    // 이름이면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void RemoveFilter(Name name) noexcept;

    // 필터가 볼 연결의 값이다. 처음은 0이다. 다음 JudgePass가 이 연결의 모든 Custom 객체를 다시
    // 묻는다. 값이 그대로여도 그렇다. 없는 연결이면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void SetFilterData(uint32 connection, uint32 data) noexcept;
    // 필터가 볼 객체의 값이다. 다음 JudgePass가 모든 연결에 다시 묻는다. 값이 그대로여도 그렇다.
    // 오류: 옛 번호면 InvalidArgument.
    ROCKS_NETREPLICATION_API Result<void> SetObjectFilterData(NetObjectId id, uint32 data) noexcept;

    // Custom 객체의 월드 자리다. null이면 루트가 없다. 유한하지 않으면 앞의 자리를 둔다. Custom이
    // 아니거나 옛 번호면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void NotePlace(NetObjectId id, const Vec3d* place,
                                            bool isTeleport) noexcept;

    // Custom 객체가 above와 필터의 이름과 값이 같으면 그것의 판정을 함께 쓰게 하고, 아니면 스스로
    // 정하게 한다. above는 붙어 있는 바로 위의 객체이고 null이면 없다. 어느 쪽의 필터든 붙은 것이든
    // 바뀌면 다시 부른다. 바뀌었으면 참이고, 이것에 붙은 것도 다시 부른다. 스스로 정하게 되었으면
    // NotePlace를 기다린다. Custom이 아니거나 옛 번호면 거짓이다.
    ROCKS_NETREPLICATION_API bool FollowJudgement(NetObjectId id, NetObjectId above) noexcept;
    // 그때 정할 답이다. 바꾸지 않는다. Custom이 아니거나 옛 번호면 null이다.
    ROCKS_NETREPLICATION_API NetObjectId JudgeUnder(NetObjectId id,
                                                    NetObjectId above) const noexcept;

    // 받는 연결을 정하는 것(필터와 그 값, 소유 연결, 그룹, 판정을 빌리는 곳)이 바뀐 객체를 하나
    // 꺼낸다. 더 없으면 null이다. 거기에 붙은 객체가 그것과 함께 보이는지(IsSeenWith)가 달라지므로,
    // 붙은 곳을 아는 쪽이 패스마다 다 꺼내 다시 정한다. 어느 함수로 바꿨든 나온다. 새로 등록한 것은
    // 나오지 않는다.
    ROCKS_NETREPLICATION_API NetObjectId TakeAudienceChanged() noexcept;
    // 그렇게 바뀐 횟수와 LostRegistrations가 는 횟수의 합이다. 앞에 읽은 답이 아직 맞는지를 값
    // 하나로 안다.
    uint64 AudienceMarks() const noexcept {
        return audienceMarks_;
    }

    // 등록을 풀지 않았는데 잃은 객체와 부분의 수다. 타입을 다시 읽지 못한 것도 들며, 그때는 살아
    // 있는 Actor를 더 가리킬 수 없다.
    uint32 LostRegistrations() const noexcept {
        return lostRegistrations_;
    }
    // 판정을 정하는 객체다. 스스로 정하면 자기다. Custom이 아니거나 옛 번호면 null이다.
    ROCKS_NETREPLICATION_API NetObjectId JudgeOf(NetObjectId id) const noexcept;

    // 다음 WriteState부터 우선순위를 이것이 정한다. null이면 엔진의 식이다. 뺄 때까지 산다.
    ROCKS_NETREPLICATION_API void SetPrioritizer(const NetPrioritizer* prioritizer) noexcept;

    // NetMessageSender, NetFilter, NetPrioritizer를 부르는 중이거나 연결의 상태를 쓰는 작업
    // 안이다. 이것을 바꾸는 함수는 Fatal이고, 진단은 판정하는 중이라고만 답한다. 작업 안이면 그
    // 작업이 맡지 않은 연결의 상태를 읽는 함수도 Fatal이다.
    bool IsSending() const noexcept {
        return sending_ || NetJobRunner::IsInJob();
    }

    // 지금의 주기와 몫이다. 옛 번호면 기본값이다.
    ROCKS_NETREPLICATION_API NetObjectSchedule ScheduleOf(NetObjectId id) const noexcept;

    // 등록할 때 정한 schedule을 바꾼다. 오류: 옛 번호나 쓸 수 없는 값이면 InvalidArgument.
    ROCKS_NETREPLICATION_API Result<void> SetSchedule(NetObjectId id,
                                                      const NetObjectSchedule& schedule) noexcept;

    // 이 연결이 보고 있는 객체다. 다른 것보다 먼저 보낸다. null은 무시한다. 앞에 정한 것은 잊는다.
    // 없는 연결이면 아무것도 하지 않는다. NetMaxViewTargets개까지다.
    ROCKS_NETREPLICATION_API void SetViewTargets(uint32 connection,
                                                 Span<const NetObjectId> targets) noexcept;

    // 다음 WriteState부터 쓴다. 같은 것을 다시 주면 아무것도 하지 않는다.
    void SetSendSettings(const NetSendSettings& settings) noexcept {
        if (!(settings == sendTable_.Settings())) {
            sendTable_ = NetSendTable(settings);
        }
    }

    // 다음 WriteState에 빈 패킷을 주어야 하는지다. 큰 것이 신뢰 메시지에 자리를 빼앗겨 들어가지
    // 못했다. 없는 연결이면 거짓이다(NetConnectionClient::WantsWholePacket).
    ROCKS_NETREPLICATION_API bool WantsWholePacket(uint32 connection) const noexcept;

    // 연결의 범위와 송신의 수다. 읽어도 바뀌지 않는다. 없는 연결이면 모두 0이다.
    ROCKS_NETREPLICATION_API NetLinkCounts LinkCounts(uint32 connection) const noexcept;

    // 연결이 최근에 들이고 뺀 것이다. 없는 연결이면 null이다. 연결을 뺄 때까지 산다.
    ROCKS_NETREPLICATION_API const NetScopeHistory*
    ScopeHistoryOf(uint32 connection) const noexcept;

    // 이 연결의 레코드가 범위와 맞는지다. JudgePass 뒤에는 언제나 참이어야 한다. 거짓이면 복제의
    // 버그다. 끝내는 중인 객체는 받던 연결이 마지막 값을 받으므로 보지 않는다. 옛 번호와 없는
    // 연결이면 참이다.
    ROCKS_NETREPLICATION_API bool MatchesScope(uint32 connection, NetObjectId id) const noexcept;

    // 복제 그룹을 만든다. 오류는 NetGroupSet::TryAdd와 같다.
    //
    // 사용 예:
    //   auto red = replication.AddGroup("RedTeam");
    //   replication.SetGroupMember(red.Value(), connection, true);
    //   replication.SetFieldGroup(pawn, "Allies", red.Value()); // NetGroup = "Allies" 필드
    ROCKS_NETREPLICATION_API Result<NetGroupId> AddGroup(StringView name) noexcept;
    // 오류는 NetGroupSet::Remove와 같다. 쓰는 객체가 남았으면 Busy다.
    ROCKS_NETREPLICATION_API Result<void> RemoveGroup(NetGroupId group) noexcept;

    // 연결마다 표의 크기만 읽는다. 객체 수와 무관하게 빠르다.
    ROCKS_NETREPLICATION_API NetReplicationMemory Memory() const noexcept;
    // 연결과 무관하게 객체마다 갖는 표의 byte 수다. 양자화한 상태는 들지 않는다. 객체를 모두 돌므로
    // 진단과 도구가 가끔 부른다.
    ROCKS_NETREPLICATION_API usize ObjectBytes() const noexcept;

    const NetGroupSet& Groups() const noexcept {
        return groups_;
    }

    // 연결을 그룹에 넣거나 뺀다. 오류: 옛 번호나 없는 연결이면 InvalidArgument, OutOfMemory(뺄 때는
    // 나지 않는다).
    ROCKS_NETREPLICATION_API Result<void> SetGroupMember(NetGroupId group, uint32 connection,
                                                         bool member) noexcept;

    // 객체를 이 그룹에 든 연결에만 보낸다. null이면 풀어 준다. 오류: 옛 번호면 InvalidArgument,
    // OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> SetObjectGroup(NetObjectId id, NetGroupId group) noexcept;

    // 이 객체에서 NetGroup = field인 필드를 보낼 그룹을 정한다. 정하지 않은 동안과 null이면
    // 아무에게도 가지 않는다. subobject의 같은 이름에도 적용된다. 오류: 옛 번호면 InvalidArgument,
    // 그런 필드가 없으면 NotFound, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> SetFieldGroup(NetObjectId id, StringView field,
                                                        NetGroupId group) noexcept;

    // 필드 하나의 복제를 끄고 켠다. 처음에는 켜져 있다. 끄면 바로 멈추고, 켜면 다음 BeginPass부터
    // 지금 값을 다시 보낸다. 오류: 등록한 객체나 복제 필드가 아니면 NotFound, 끌 때 OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> SetFieldReplicated(ObjectHandle object, Guid field,
                                                             bool replicated) noexcept;

    // 이 객체의 fields를 연결마다 처음부터 보내는 레코드에만 싣는다. 만들 때, 그리고 역할이나
    // 보이는 필드가 바뀌어 전체 상태를 다시 보낼 때다. 앞의 것은 이 목록으로 바뀐다. 비우면 다시
    // 언제나 보낸다. 복제 필드의 조건을 실행 중에 바꾸는 길이다(NetCondition::InitialOnly는 타입의
    // 것이다).
    //
    // 다음 BeginPass부터다. 켜든 끄든 그 패스에 담은 값이 아는 연결 모두에 한 번 확실히 간다.
    // 필드의 새 값을 담을 메모리가 없으면 담을 때까지 앞의 목록이 남는다. 그래서 새 값을 쓰기 전에
    // 부른다. 바꾸면 객체의 다른 필드도 처음부터 다시 가므로 자주 바꾸지 않는다.
    //
    // who가 Controller면 조종하는 연결에만 그렇게 하고, 그 연결만 처음부터 다시 받는다. 객체마다
    // 목록은 하나다.
    //
    // 실패하면 바뀌지 않는다. 바로 앞의 목록으로 되돌리는 것은 실패하지 않는다. 오류: 등록한 객체나
    // 복제 필드가 아니면 NotFound, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void>
    SetInitialOnlyFields(ObjectHandle object, Span<const Guid> fields,
                         NetInitialOnlyFor who = NetInitialOnlyFor::Everyone) noexcept;

    // 처음에만 보내는 필드(SetInitialOnlyFields와 NetCondition::InitialOnly)의 지금 값을, 이
    // 객체를 아는 연결 모두에 한 번 더 확실히 보낸다. 객체 전체가 처음부터 다시 간다. 그런 필드의
    // 새 값을 담은 다음 BeginPass부터이고, 담을 메모리가 없으면 담을 때까지 미룬다. 그래서 새 값을
    // 쓰기 앞이나, 같은 패스의 BeginPass 앞에 부른다. 두 번 불러도 한 번이다.
    //
    // 사용 예:
    //   // 자리를 처음에만 보내는 객체가 다른 것에 붙었다
    //   replication.ResendInitialFields(placement);
    //
    // 오류: 등록한 객체가 아니면 NotFound, OutOfMemory(SetInitialOnlyFields로 정한 필드가 있는
    // 객체면 나지 않는다).
    ROCKS_NETREPLICATION_API Result<void> ResendInitialFields(ObjectHandle object) noexcept;

    // 레벨에 놓인 객체(Levels())가 저장된 그대로인지다. 등록한 뒤 첫 BeginPass 바로 앞에 한 번
    // 부른다. None이면 받는 쪽이 로드한 것과 같으므로 바뀔 때까지 아무 연결에도 보내지 않는다.
    // 그때부터는 모든 연결에 전체를 보낸다. 부르지 않으면 보낸다. 까닭은 진단에 보인다. touch가
    // Value면 part와 field는 다른 필드가 있는 부분(Parts의 자리)과 그 schema 번호다.
    //
    // 소유 연결, 그룹, 꺼진 필드, 없어진 기본 부분이 있거나 AddLate로 등록한 객체면 None을 주어도
    // 보낸다. 옛 번호이거나 이미 상태를 담은 객체면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void SetFirstTouch(NetObjectId id, NetTouch touch, uint32 part = 0,
                                                uint32 field = 0) noexcept;

    // 값으로는 드러나지 않지만 받는 쪽에서 저장된 것과 달라질 수 있다. 저장된 그대로라 보내지 않던
    // 객체면 이제 전체를 보낸다. 옛 번호이거나 이미 보내는 객체면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void MarkTouched(NetObjectId id, NetTouch why) noexcept;

    // 이 객체를 보내는 까닭이다. None이면 보내지 않고 있다. 옛 번호면 NotJudged다.
    ROCKS_NETREPLICATION_API NetTouch TouchOf(NetObjectId id) const noexcept;

    // 저장된 그대로라 보내지 않는 객체의 수다.
    uint32 UntouchedCount() const noexcept {
        return untouchedCount_;
    }

    // child를 받는 연결이 언제나 parent도 받는지다. 지금의 연결이 아니라 필터·소유·그룹 설정으로
    // 답하므로 연결 수와 무관하다. 어느 한쪽이라도 등록되지 않았으면 거짓이다. 부모가 어떤 연결은
    // 올리지 않는 레벨에 놓였으면, 같은 레벨에 놓인 자식만 참이다.
    ROCKS_NETREPLICATION_API bool IsSeenWith(NetObjectId child, NetObjectId parent) const noexcept;
    // 주 Level이 아닌 Level에 놓인 객체인지다. 그 Level을 올리지 않은 연결에는 없다. 옛 번호면
    // 거짓이다.
    ROCKS_NETREPLICATION_API bool IsInStreamedLevel(NetObjectId id) const noexcept;

    // 이 연결에 객체의 상태를 처음부터 다시 보낸다(받는 쪽이 checksum 불일치를 알렸을 때). 연결이
    // 객체를 모르면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void Resend(uint32 connection, NetObjectId id) noexcept;

    // 지금 있는 객체를 모두 보낼 연결을 더한다. 상대가 이 월드를 받을 준비가 된 뒤에 부른다.
    // 번호는 1부터이고 뺀 뒤에 다시 쓴다. firstPacket은 NetConnection::NextPacketNumber()다. 앞
    // 월드의 복제가 그보다 먼저 보낸 패킷의 결말은 버린다. 오류: TryInitialize 전이면
    // InvalidArgument, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<uint32> AddConnection(uint64 firstPacket) noexcept;

    // 로그에 이 연결을 적을 번호다(net.conns의 것). connection은 뺀 뒤에 다시 쓰므로 로그에서 다른
    // 접속자를 가리킬 수 있다. 정하지 않았거나 0이면 connection이다. 없는 연결이면 아무것도 하지
    // 않는다.
    ROCKS_NETREPLICATION_API void SetLogNumber(uint32 connection, uint32 shown) noexcept;
    ROCKS_NETREPLICATION_API uint32 LogNumberOf(uint32 connection) const noexcept;

    // 소유하던 객체는 소유 연결이 없어진다. 없는 번호면 아무것도 하지 않는다. 그 뒤로는 이 연결의
    // 결말을 넣지 않는다(같은 번호를 다음 연결이 쓴다).
    ROCKS_NETREPLICATION_API void RemoveConnection(uint32 connection) noexcept;

    // 이 연결이 객체의 자리를 잡지 못한 적이 있는가. 그 뒤로는 이 연결에 아무것도 보내지 않으므로
    // RemoveConnection을 부르고 끊어야 한다. 다른 연결은 그대로다. BeginPass 뒤마다 본다. 없는
    // 연결이면 거짓이다.
    ROCKS_NETREPLICATION_API bool HasFailed(uint32 connection) const noexcept;
    // 그 까닭이 메모리가 아니라, 연결 하나가 가질 수 있는 자리의
    // 한계(NetSparsePages::PageLimit)인가. 객체 번호가 262,016 앞이면 닿지 않으므로 maxObjects를
    // 그보다 크게 정했을 때만 참일 수 있다.
    ROCKS_NETREPLICATION_API bool IsTableFull(uint32 connection) const noexcept;
    // 아는 객체와 결말을 기다리는 객체에는 자리가 있고, 놓아도 되는 자리는 다음 BeginPass가 볼
    // 것인가. 관심의 것도 본다. 모두 훑으므로 시험이 부른다. 없는 연결이면 참이다.
    ROCKS_NETREPLICATION_API bool ArePagesRight(uint32 connection) const noexcept;
    // 켜면 쓰지 않는 자리를 놓지 않는다. 보내는 것은 같고 메모리만 더 쓴다. 시험이 둘을 견준다.
    ROCKS_NETREPLICATION_API void SetKeepsPages(bool isKept) noexcept;
    // 지금과 앞으로의 연결이 가질 자리의 한계를 줄인다. page 32개가 묶음 하나다. 이미 가진 자리는
    // 둔다. 시험이 한계에 닿은 연결을 본다.
    ROCKS_NETREPLICATION_API void LimitPages(uint32 chunks) noexcept;

    // BeginPass와 JudgePass가 이 시계의 단계를 옮긴다. null이면 재지 않는다. 시계는 이 복제보다
    // 오래 산다.
    void SetStageClock(NetStageClock* clock) noexcept {
        stages_ = clock;
    }

    // 자리 쓰기를 나눠 돈 시간을 그 시계에 더한다. 자리는 NetGame이 쓴다.
    void NotePrepareWork(const NetJobTimes& times) noexcept {
        if (stages_ != nullptr) {
            stages_->NoteWork(NetStage::SendPrepare, times);
        }
    }

    // 송신 패스를 연다: 순번을 올리고 바뀐 객체를 양자화한다. 오류: 순번이 다 찼으면
    // CapacityExceeded(세션을 새로 열어야 한다), NetStateCapture::Capture의 오류(그 앞의 객체는
    // 담겼고, 나머지는 다음 패스에 담는다). 등록을 풀지 않은 채 회수된 객체는 오류를 남기고, 처음
    // 상태를 담기 전에 파괴 요청된 객체는 오류 없이 등록을 푼다. subobject면 그것만 뺀다.
    //
    // jobs를 주면 양자화를 나눠 돈다. 결과는 같다. 주지 않으면 이 스레드가 모두 한다.
    ROCKS_NETREPLICATION_API Result<void> BeginPass(uint32 serverTick,
                                                    const NetValueContext& context,
                                                    NetJobRunner* jobs = nullptr) noexcept;

    // 마지막으로 담은 패스의 것이다. 도중에 오류로 끝났으면 그때까지의 것이다.
    const NetCaptureResult& LastCapture() const noexcept {
        return capture_.LastResult();
    }

    // 양자화를 나누는 크기를 줄인다(NetStateCapture::LimitBatches). 시험이 쓴다.
    void LimitCaptureBatches(uint32 objects, uint32 jobs) noexcept {
        capture_.LimitBatches(objects, jobs);
    }

    // Custom 객체를 받을 연결을 필터에 묻고, Spatial 객체를 받을 연결을 거리로 다시 정한다.
    // BeginPass 뒤, Rpcs().BeginPass 앞에 송신 단계마다 부른다. 그런 객체가 없어도 부른다. 새
    // 객체에 부른 RPC가 이것을 기다린다.
    //
    // jobs를 주면 연결마다 나눠 돌고, 필터를 여러 스레드가 함께 부른다. 결과는 같다. 주지 않거나
    // worker마다의 메모리가 없으면 이 스레드가 모두 한다.
    ROCKS_NETREPLICATION_API void JudgePass(const NetInterestPass& pass,
                                            NetJobRunner* jobs = nullptr) noexcept;

    // 표시 없이 바뀐 필드를 찾는다(net.debug.verify_dirty). NetStateCapture::VerifyDirty와 같고 이
    // 복제의 참조 변환을 쓴다. BeginPass가 성공한 뒤에 부른다. 아무것도 바꾸지 않는다.
    ROCKS_NETREPLICATION_API Result<uint32> VerifyDirty(uint32 portion,
                                                        const NetValueContext& context) noexcept;

    // 이 연결에 보낼 레코드를 State frame 하나에 담는다. 자리가 모자라 남은 것이 있으면 참이다(다음
    // 패킷으로 다시 부른다). 장부가 차서 멈췄으면 다음 패킷도 마찬가지이므로 거짓이다. 보낼 것이
    // 없으면 frame을 만들지 않는다. 한 스레드에서 연결을 차례로 쓸 때 부른다.
    ROCKS_NETREPLICATION_API bool WriteState(uint32 connection, NetPacketWriter& packet,
                                             const NetValueContext& context) noexcept;

    // 여러 연결의 상태를 NetJobRunner의 작업으로 쓸 때의 것이다. 송신마다 이 차례로 부른다.
    //
    //   if (!replication.TryReserveWriters(jobs.WorkerCount())) { return; } // 이번에는 쓰지 않는다
    //   jobs.Run(links.Size(), [&](usize at, uint32 worker) noexcept {
    //       ... replication.WriteStateAs(worker, links[at], packet, context) ...
    //   });
    //   replication.FinishWrites(stats);
    //
    // 작업이 도는 동안 이 복제를 바꾸면 Fatal이다.

    // worker 번호가 workers보다 작은 작업까지 쓸 수 있게 한다. 줄이지 않는다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryReserveWriters(uint32 workers) noexcept;
    // WriteState와 같다. 같은 worker나 같은 연결로 둘을 함께 부르지 않고, 한 연결의 패킷은 이어서
    // 쓴다. 센 것과 알릴 것은 FinishWrites까지 적어만 둔다. context.stats는 쓰지 않는다.
    ROCKS_NETREPLICATION_API bool WriteStateAs(uint32 worker, uint32 connection,
                                               NetPacketWriter& packet,
                                               const NetValueContext& context) const noexcept;
    // 이 연결의 클라이언트가 예측하는 객체들이다(9.22절). NetMaxControlledObjects개까지이고
    // 송신마다 BeginPass 뒤에 정한다. 이 연결이 조종하지 않거나 등록되지 않은 것은
    // WriteControlledAs가 아직 완전하지 않은 것으로 본다.
    ROCKS_NETREPLICATION_API void SetControlled(uint32 connection,
                                                Span<const NetObjectId> objects) noexcept;
    // 위 객체들의 레코드만 State frame 하나에 담는다. 간격과 미룬 차례를 따르지 않는다. 패스마다 첫
    // 패킷에서 WriteStateAs보다 먼저 부른다. 조종하는 연결에 가는 레코드는 Predicted 필드 가운데
    // 상대가 확인하지 않은 것을 모두 싣는다.
    //
    // 이 패킷 하나만 받아도 모든 객체의 Predicted 필드가 이 패스의 값이 되면 참이다. 실은 뒤에
    // 패킷을 버렸거나 하나라도 들어가지 않았으면 거짓이다. reservedBytes는 뒤에 쓸 frame들의 몫으로
    // 남기는 byte 수다(그 머리도 센다).
    ROCKS_NETREPLICATION_API bool WriteControlledAs(uint32 worker, uint32 connection,
                                                    NetPacketWriter& packet,
                                                    const NetValueContext& context,
                                                    usize reservedBytes = 0) const noexcept;
    // 작업이 적어 둔 것을 연결 순으로 합치고 알린다. stats가 null이면 그 수는 버린다.
    ROCKS_NETREPLICATION_API void FinishWrites(NetStatBlock* stats) noexcept;

    // 한 패킷에 들어가지 않는 RPC(Rpcs().SendMessages)와 레코드(SendLargeRecords)를 신뢰 메시지로
    // 보낸다. 둘이 자리를 다투면 번갈아 보낸다. BeginPass 뒤, WriteState 앞에 송신 단계마다
    // 연결마다 한 번 부른다.
    ROCKS_NETREPLICATION_API void SendLarge(uint32 connection, NetMessageSender& sender,
                                            const NetValueContext& context) noexcept;

    // 한 패킷에 들어가지 않는다고 밝혀진 레코드를 신뢰 메시지로 보낸다. BeginPass 뒤, WriteState
    // 앞에 부른다. 연결마다 한 번에 NetMaxReliableMessageBytes까지만 보내 두고, 다 보내지 못한 것은
    // 앞의 것이 도착한 뒤에 다시 부르면 간다. 자리가 없으면 만들지도 않으므로 매번 불러도 된다.
    // 보낸 수를 돌려준다.
    ROCKS_NETREPLICATION_API usize SendLargeRecords(uint32 connection, NetMessageSender& sender,
                                                    const NetValueContext& context) noexcept;

    // 메시지를 상대가 처리했다. sequence는 sender가 돌려준 값이고 보낸 순서로 와야 한다. 다른
    // 계층의 순번이 섞여도 된다.
    ROCKS_NETREPLICATION_API void OnMessageDelivered(uint32 connection, uint32 sequence) noexcept;

    ROCKS_NETREPLICATION_API void OnPacketFate(uint32 connection,
                                               const NetPacketFate& fate) noexcept;

    // 레벨에 놓인 객체를 다룬다. TryInitialize가 성공한 뒤에 부른다.
    NetServerLevels& Levels() noexcept {
        return *levels_;
    }

    const NetServerLevels& Levels() const noexcept {
        return *levels_;
    }

    // 거리로 거르는 일의 설정이다. 번호는 NetObjectId::Index()와 AddConnection이 준 것이다. 묶음,
    // 자리, 반경, 의존, 시점, 고정만 바꾼다. 객체와 연결을 더하고 빼는 함수, SetSpatial, Inherit,
    // SetOwner, NoteOpened, Judge, VisitMarked, EndPass와 사용자 필터를 위한 것은 이 복제가 부른다.
    //
    // 사용 예:
    //   replication.SetFilter(car, NetObjectFilter::Spatial, false);
    //   replication.Interest().SetRange(car.Index(), 15'000.0, true);
    //   replication.Interest().SetRoot(car.Index(), car.Index());
    //   replication.Interest().SetPlace(car.Index(), position, false);
    //   replication.Interest().SetViews(connection, views);
    ROCKS_NETREPLICATION_API NetInterest& Interest() noexcept;

    const NetInterest& Interest() const noexcept {
        NetJobRunner::RequireOutsideJob(
            "NetServerReplication::Interest was read from a NetFilter, a NetPrioritizer or a job "
            "that judges or writes the connections");
        return interest_;
    }

    // 연결이 셀을 갖고 있어야 보내는 뿌리(NetInterest::SetRequiresCell) 가운데, SetCells로 다시
    // 정해야 하는 것을 준다. 처음이거나, 자리가 바뀌었거나, 레벨을 내보내거나 뺐다. 자리는
    // NetInterest::PlaceOf(root)다. 자리와 묶음을 모두 정한 뒤, JudgePass 앞에 부른다. fn은
    // SetCells만 부른다.
    //
    // 사용 예:
    //   replication.VisitStaleCells([&](uint32 root) noexcept {
    //       /* PlaceOf(root)에 있는 레벨을 found에 담는다. 실패하면 그냥 돌아온다 */
    //       (void)replication.SetCells(root, found); // 실패하면 다음 패스에 다시 준다
    //   });
    template <typename Fn>
    void VisitStaleCells(Fn&& fn) noexcept {
        interest_.VisitCellRoots([&](uint32 root) noexcept {
            const CellList* cells = CellsOf(slots_[root]);
            if (interest_.HasPlace(root) && (cells == nullptr || cells->version != cellVersion_ ||
                                             cells->place != interest_.PlaceOf(root))) {
                fn(root);
            }
        });
    }

    // 뿌리의 발밑에 있는 레벨이다. 비었으면 셀이 필요 없다. 거리로 받는 연결은 이 가운데
    // 내보낸(NetServerLevels::Publish) 것을 모두 갖고 있어야 한다. 한 번도 정하지 않은 묶음은
    // 새로 보내지 않고 판정을 기다린다. 실패하면 앞의 것이 남는다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> SetCells(uint32 root,
                                                   Span<const NetServerLevelId> levels) noexcept;

    // 클라이언트로 보내는 RPC다. TryInitialize가 성공한 뒤에 부른다.
    NetRpcOutbox& Rpcs() noexcept {
        return *rpcs_;
    }

    const NetRpcOutbox& Rpcs() const noexcept {
        return *rpcs_;
    }

    // RPC마다 센 것이다. 부르기, 보내기와 받기가 함께 적는다. 연결을 쓰는 작업은 여기에 적지 않고
    // NetRpcSentCounts에 모은다.
    NetRpcMeter& RpcMeter() noexcept {
        return rpcMeter_;
    }

    const NetRpcMeter& RpcMeter() const noexcept {
        return rpcMeter_;
    }

    // 부르기, 보내기와 받기가 한 줄씩 적는 로그다. 켜고 끄는 것은 host가 한다.
    NetRpcLog& RpcLog() noexcept {
        return rpcLog_;
    }

    const NetRpcLog& RpcLog() const noexcept {
        return rpcLog_;
    }

    uint32 Revision() const noexcept {
        return revision_;
    }

    // NetObjectPart::schema가 가리키는 표다.
    const NetSchemaTable& Table() const noexcept {
        return *table_;
    }

    // 객체 번호를 싣는 bit 수와 번호의 상한이다.
    uint32 IndexBits() const noexcept {
        return indexBits_;
    }

    uint32 MaxObjects() const noexcept {
        return maxObjects_;
    }

    uint8 WorldEpoch() const noexcept {
        return worldEpoch_;
    }

    // 등록된 루트의 수다.
    uint32 ObjectCount() const noexcept {
        return liveCount_;
    }

    // 하나를 더 등록할 번호가 남았는지다. 거짓이면 Register가 CapacityExceeded로 실패한다. 없앤
    // 객체의 번호는 모든 연결이 그것을 안 뒤에 돌아온다.
    bool HasFreeNumber() const noexcept {
        return freeCount_ != 0 || slots_.Size() < maxObjects_;
    }

    // 파괴의 확인을 기다리느라 다시 쓰지 못하는 자리다. StopReplication으로 끝낸 자리는 먼저 끝낸
    // 것이 모두 확인된 뒤에 다시 쓴다.
    uint32 AwaitingReuse() const noexcept {
        return awaitingCount_;
    }

    ROCKS_NETREPLICATION_API NetRecordState RecordState(uint32 connection,
                                                        NetObjectId id) const noexcept;

    // 이 연결에 다른 것보다 먼저 보낼 객체인지다. 없는 연결이나 옛 번호면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsRequiredFor(uint32 connection, NetObjectId id) const noexcept;

    // 이 연결에 마지막으로 실은 순번이다. 잃으면 그 앞의 것으로 돌아간다. 실은 적이 없으면 0이다.
    ROCKS_NETREPLICATION_API uint32 SentRevision(uint32 connection, NetObjectId id) const noexcept;

    // 없는 연결이면 빈 값이다.
    ROCKS_NETREPLICATION_API NetRpcPeer RpcPeerOf(uint32 connection, NetObjectId id) const noexcept;

    // 이 연결이 마지막 BeginPass가 담은 상태를 모두 확인했는지다. 그 뒤에 바뀐 것은 모른다. 없는
    // 연결이면 참이다. 메시지에도 들어가지 않아 보내지 못한 객체가 있으면
    // 거짓이다.
    ROCKS_NETREPLICATION_API bool IsSettled(uint32 connection) const noexcept;

    // 지금 이 연결에 가야 하지만 아직 받았는지 모르는 객체를 초기 집합으로 찍는다(6.68절). 이
    // 뒤에 범위에 든 것은 세지 않는다. 그래서 객체가 계속 생겨도 끝난다. 레벨의 번호를 보낸
    // 뒤(NetServerLevels::HasUnsent가 거짓일 때) 부른다. 그 전에는 셀 레코드가 없다. 다시 부르면
    // 새로 찍는다. 없는 연결이면 아무것도 하지 않는다.
    //
    // 사용 예:
    //   replication.BeginInitialSync(connection);
    //   ...
    //   // 결말을 받은 뒤마다
    //   if (replication.InitialSyncOf(connection).remaining == 0) { /* 처음 상태를 다 받았다 */ }
    ROCKS_NETREPLICATION_API void BeginInitialSync(uint32 connection) noexcept;

    // 찍은 적이 없으면 objects와 remaining이 0이고, 없는 연결이면 모두 0이다.
    ROCKS_NETREPLICATION_API NetInitialSync InitialSyncOf(uint32 connection) const noexcept;

    // 이 연결이 객체를 이미 갖고 있거나 곧 받는지다. 범위 밖이거나 멈췄거나 너무 커서 갈 수 없으면
    // 거짓이다. 받는 쪽에 "올 것이니 기다리라"고 말하기 전에 본다.
    ROCKS_NETREPLICATION_API bool HasOrAwaits(uint32 connection, NetObjectId id) const noexcept;

    // 남은 객체를 타입마다 센 글을 덧붙인다: "3 Door, 1 PlayerController". 타입은 셋까지다. 남은
    // 것이 없으면 아무것도 쓰지 않는다. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void>
    DescribeInitialSync(uint32 connection, StringBuilderBase& out) const noexcept;

    const NetStateStore& Store() const noexcept {
        return store_;
    }

    const NetStateCapture& Capture() const noexcept {
        return capture_;
    }

    const NetSchemaTraffic& Traffic(uint32 schema) const noexcept {
        return traffic_[schema];
    }

    // 진단이다(Docs/Design/GameNetworking 6.42–6.44절). 상태를 바꾸지 않고 게임 코드를 부르지
    // 않는다(NetServerReplicationText.cpp).

    // 이 자리를 쓰는 객체의 번호다. 끝내는 중이거나 파괴의 확인을 기다리는 것도 준다. 빈 자리면
    // null이다.
    ROCKS_NETREPLICATION_API NetObjectId IdAt(uint32 index) const noexcept;

    // 객체 하나의 설정과 부분, 필드의 값, 연결마다 아는 정도를 여러 줄로 쓴다. 필드의 값은 마지막
    // 패스가 담은 것이다. options.connection을 주면 그 연결에 보이는 필드에 '*', 아직 확인받지
    // 못한 필드에 '+'를 붙인다. 오류: IdAt이 주지 않는 번호면 NotFound, out의 것.
    //
    // 사용 예:
    //   StringBuilder<> text(allocator);
    //   replication.DescribeObject(replication.IdAt(12), {.connection = 3}, context, text);
    ROCKS_NETREPLICATION_API Result<void> DescribeObject(NetObjectId id,
                                                         const NetObjectTextOptions& options,
                                                         const NetValueContext& context,
                                                         StringBuilderBase& out) noexcept;

    // 연결이 이 객체를 왜 받거나 받지 않는지를 쓴다(net.why — 7.31절). options.connection을 주면
    // 막는 것과 가깝게 하는 것을 모두, 송신이 어디까지 갔는지와 함께 쓴다. 0이면 연결마다 결론만 한
    // 줄씩 쓴다. 판정의 자리와 시점은 마지막 JudgePass의 것이다. 필터는 저장한 답을 쓴다. 필터나
    // NetPrioritizer, NetMessageSender 안에서 부르면 판정하는 중이라고만 쓴다. 아래의 셋도 같다.
    // 오류: 없는 연결이거나 IdAt이 주지 않는 번호면 NotFound, out의 것.
    //
    // 사용 예:
    //   replication.DescribeWhy(id, {.connection = 3}, text);
    ROCKS_NETREPLICATION_API Result<void> DescribeWhy(NetObjectId id,
                                                      const NetObjectTextOptions& options,
                                                      StringBuilderBase& out) const noexcept;

    // options.connection이 받는 것을 타입과 까닭마다 세고, 막힌 까닭마다의 수, 가장 오래 기다린 것,
    // 최근에 들고 난 것을 쓴다(net.scope). 오류: 없는 연결이면 NotFound, OutOfMemory, out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeScope(const NetObjectTextOptions& options,
                                                        StringBuilderBase& out) const noexcept;

    // 거리로 거르는 묶음이 격자에 어떻게 퍼졌는지를 쓴다(net.grid). 객체 수에 비례하는 임시 자리를
    // 잡는다. 오류: OutOfMemory, out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeGrid(const NetObjectTextOptions& options,
                                                       StringBuilderBase& out) const noexcept;

    // 사용자 필터마다 쓰는 객체와 물은 수, 한 번에 걸린 시간을 쓴다(net.filters). 오류:
    // OutOfMemory, out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeFilters(StringBuilderBase& out) const noexcept;

    // 이 연결이 가졌어야 할 상태를 쓴다. NetClientReplication::DescribeState와 앞의 세 줄만 다르면
    // 두 쪽이 같다. 연결이 확인하지 않은 객체는 셋째 줄에 번호만 적는다. shownConnection은 글에
    // 적을 연결 번호다. 오류: 없는 연결이면 NotFound, out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeState(uint32 connection, uint32 shownConnection,
                                                        StringBuilderBase& out) const noexcept;

    // 5초 넘게 등록하지 않은 객체를 가리켜 받는 쪽에 null로만 가는 필드를 타입의 필드마다 한 번
    // 경고한다. 송신 패스마다 부른다. nowNs는 줄지 않는다. 배포 빌드에서는 하지 않는다.
    ROCKS_NETREPLICATION_API void ReportMissingTargets(uint64 nowNs) noexcept;

    // 다음 구간부터 객체와 필드마다 쓴 bit를 잴지다(net.stats.fields). 처음에는 재지 않는다.
    ROCKS_NETREPLICATION_API void SetTrafficDetail(bool detailed) noexcept;

    // 1초마다 구간을 닫는다. 송신 패스마다 부른다. 부르지 않으면 DescribeTraffic에 보일 것이 없다.
    // nowNs는 줄지 않는다.
    ROCKS_NETREPLICATION_API void AdvanceTraffic(uint64 nowNs) noexcept;

    // 마지막으로 닫은 구간에서 많이 쓴 20줄이다. connection이 0이면 모든 연결을 더한다. 한 연결의
    // 것과 객체와 필드는 SetTrafficDetail을 켠 구간에만 있다. 없으면 그 까닭을 쓴다. 오류: 없는
    // 연결이면 NotFound, OutOfMemory, out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeTraffic(NetTrafficView view, uint32 connection,
                                                          StringBuilderBase& out) const noexcept;

private:
    friend class NetRpcOutbox;
    friend class NetServerLevels;
    friend struct NetStateWriter;

    enum class SlotState : uint8 {
        Free,
        Live,
        Dying,    // 풀었지만 아직 아는 연결이 있다
        Stopping, // 받는 쪽 객체를 남기고 끝내는 중이다. 마지막 상태를 쥔다
        Held,     // 레벨의 번호가 쥐고 있다. 아직 등록하지 않았거나 이미 끝났다
    };

    // 필드 그룹 이름 하나를 이 객체에서 어느 그룹으로 보는지다.
    struct FieldGroup {
        uint32 schema = 0;
        uint32 number = 0; // NetSchema::Groups()의 자리
        NetGroupId group{};
    };

    // 꺼진 필드다. opening은 다음 패스에 켤 것이고 그때까지는 꺼져 있다.
    struct ClosedFields {
        ObjectHandle object{};
        NetFieldMask fields{};
        NetFieldMask opening{};
    };

    // 처음부터 보내는 레코드에만 싣는 필드다. wanted가 다르면 새 값을 담은 패스에 바뀐다.
    struct InitialOnlyFields {
        ObjectHandle object{};
        NetFieldMask fields{};
        NetFieldMask wanted{};
        NetInitialOnlyFor who = NetInitialOnlyFor::Everyone;
        NetInitialOnlyFor wantedWho = NetInitialOnlyFor::Everyone;
        // 새 값을 담은 패스에 처음부터 다시 보낸다(ResendInitialFields).
        bool resend = false;

        bool IsSettled() const noexcept {
            return !resend && fields == wanted && (fields.IsEmpty() || who == wantedWho);
        }

        // 바꿔도 조종하는 연결에만 보이는지다.
        bool IsForController() const noexcept {
            return !resend && (fields.IsEmpty() || who == NetInitialOnlyFor::Controller) &&
                   (wanted.IsEmpty() || wantedWho == NetInitialOnlyFor::Controller);
        }
    };

    // 물려받은 타입의 schema로 보내는 부분과 그 실제 타입이다. 부분의 번호는 앞의 것을 빼면
    // 당겨지므로 객체로 찾는다.
    struct PartType {
        ObjectHandle object{};
        TypeId type{};
    };

    // 뿌리의 발밑에 있는 레벨과, 그것을 구한 때의 자리와 판이다.
    struct CellList {
        explicit CellList(Allocator& allocator) noexcept : levels(allocator) {
        }

        Array<NetServerLevelId> levels;
        Vec3d place;
        uint32 version = 0; // 0이면 아직 구하지 않았다
    };

    // 드문 설정이라 쓰는 객체만 갖는다.
    struct SlotOptions {
        explicit SlotOptions(Allocator& allocator) noexcept
            : fieldGroups(allocator), closed(allocator), initialOnly(allocator),
              partTypes(allocator), cells(allocator) {
        }

        Array<FieldGroup> fieldGroups;
        Array<ClosedFields> closed;
        Array<InitialOnlyFields> initialOnly;
        Array<PartType> partTypes;
        CellList cells;
    };

    struct Slot {
        explicit Slot(Allocator& allocator) noexcept : parts(allocator) {
        }

        // 루트가 앞, 등록 때의 subobject가 다음, 실행 중에 더한 것이 더한 순서로 뒤다.
        Array<NetObjectPart> parts;
        UniquePtr<SlotOptions> options;
        // 없으면 클래스로 만든다.
        UniquePtr<NetKeptOrigin> origin;
        uint32 owner = 0;
        uint32 controller = 0;
        NetGroupId group{};
        // None이 아닌 기록을 가진 연결의 수다.
        uint32 knownBy = 0;
        // 마지막으로 바뀐 패스다. 0이면 첫 패스를 기다린다.
        uint32 revision = 0;
        // subobject를 마지막으로 더하거나 뺀 패스다.
        uint32 structure = 0;
        uint32 nextFree = 0;
        uint32 nextStopped = 0;
        // 레벨에 놓인 객체면 그 레벨의 번호와 그 안의 자리다(NetServerLevels).
        uint32 level = 0;
        uint32 entry = 0;
        uint16 baseParts = 0;
        uint16 lastSerial = 0;
        // touch가 Value일 때 바뀐 필드다.
        uint16 touchPart = 0;
        uint16 touchField = 0;
        NetTouch touch = NetTouch::NotJudged;
        uint8 generation = 0;
        SlotState state = SlotState::Free;
        NetObjectFilter filter = NetObjectFilter::Always;
        NetRequired required = NetRequired::None;
        NetObjectSchedule schedule{};
        // 필터의 항목이다(NetFilterSet). Custom이 아니면 0이다.
        uint32 custom = 0;
        uint32 customData = 0;
        // 판정을 정하는 객체다. Custom이 아니면 자기다.
        NetObjectId judgeAs{};
        // 다음 JudgePass가 모든 연결에 묻는다.
        bool asksFilter = false;
        // 지금의 필터가 아직 답한 적이 없다. "아니오"면 지연 없이 닫는다.
        bool isFilterNew = false;
        // 스스로 정하지만 자리를 아직 받지 못했다. 그동안 묻지 않는다.
        bool awaitsPlace = false;
        bool keepWhenOutOfScope = false;
        // Dying으로 끝나도 파괴가 아니라 Detached로 알린다. 남기려던 레벨의 객체에만 있다.
        bool keptWhenDying = false;
        bool touched = false;   // touched_에 있다
        bool switching = false; // switching_에 있다
        // 다음 패스가 처음 상태를 다 담으면 untouched가 된다.
        bool maybeUntouched = false;
        // 저장된 그대로다. revision이 0이고 어떤 레코드도 가지 않는다.
        bool untouched = false;
    };

    // 연결 하나의 객체 하나다. 상대가 모르고 기다리는 결말도 없으면 처음 값이고, 그 자리에는 page가
    // 없을 수 있다(NetSparsePages).
    struct Record {
        uint32 sent = 0;
        uint32 acked = 0;
        uint16 inFlight = 0;    // 지금 회차의, 결말을 모르는 레코드
        uint16 outstanding = 0; // 모든 회차의
        NetRecordState state : 3 = NetRecordState::None;
        // outstanding이 마지막으로 0이던 뒤에 지나간 회차다. EpochCount까지다.
        uint8 epochsUsed : 5 = 0;
        uint8 epoch : 4 = 0; // EpochCount보다 작다
        // 초기 집합에 들고, 상대가 받았는지 아직 모른다. EndInitial만 끈다.
        bool initial : 1 = false;
        // 흐름의 회차(Connection::streams)를 실은 레코드를 보낸 적이 있다.
        bool streamSent : 1 = false;
        bool everSent : 1 = false;
        // 회차를 다 썼다. 옛 결말이 모두 올 때까지 아무것도 보내지 않는다.
        bool held : 1 = false;
        // 범위에서 나갔지만 받는 쪽 객체가 남아 있다.
        bool paused : 1 = false;
        // 다음 레코드는 한 패킷에 들어가지 않으므로 메시지로 보낸다.
        bool large : 1 = false;
        // 보낸 메시지를 상대가 아직 처리하지 않았다. 그동안 어떤 레코드도 보내지 않는다. 메시지는
        // 여러 패킷에 걸쳐 가므로 뒤에 보낸 레코드가 먼저 닿을 수 있다.
        bool messageInFlight : 1 = false;
        // 메시지에도 들어가지 않아 보내지 못했다.
        bool blocked : 1 = false;
        // Destroying일 때 NetRecordEnd다. Binding일 때는 번호와 함께 알린 끝이고, 없으면
        // NotEnded다.
        uint8 end : 2 = 0;
        // 지금 실을 수 있는 RPC가 있다. NetRpcOutbox만 바꾼다.
        bool rpcs : 1 = false;
        // 확정되지 않은 구성에 밀려 RPC가 빈 패킷에도 들어가지 않았다. 다음 결말까지 쉰다.
        bool rpcsStalled : 1 = false;

        bool operator==(const Record&) const noexcept = default;
    };

    static_assert(sizeof(Record) == 16);

    // 객체마다 bit 하나인 bitmap의 word다.
    static constexpr uint32 WordBits = 64;
    static constexpr uint8 NotEnded = 3; // NetRecordEnd에 없는 값이다
    static constexpr usize NoLimit = MaxSize;

    // sender, 필터, 우선순위를 부르는 동안 쥔다.
    class Sending {
    public:
        explicit Sending(NetServerReplication& owner) noexcept
            : owner_(owner), before_(owner.sending_) {
            owner_.sending_ = true;
        }

        ~Sending() {
            owner_.sending_ = before_;
        }

        Sending(const Sending&) = delete;
        Sending& operator=(const Sending&) = delete;

    private:
        NetServerReplication& owner_;
        bool before_;
    };

    // 이웃한 객체 넷의 것이다(Docs/Design/GameNetworking 7.34절).
    struct Page {
        Record records[NetRecordPageSlots]{};
        // 보낼 것이 된 순번의 아래 16 bit다. 손실로 돌아온 것은 앞의 값을 둔다.
        uint16 waitingSince[NetRecordPageSlots]{};
    };

    // 보낼 것을 나눈 갈래다. 싣는 차례는 WriteState에 있다.
    enum class Phase : uint8 {
        Destroy,
        Required,
        Rest,
        Large, // 패킷이 아니라 메시지로 간다
    };

    static constexpr usize PhaseCount = 4;

    // 앞의 것들이 자리를 쓴 패킷에는 들어가지 않던 것이다. 종류마다 하나를 기억해 두고 번갈아
    // 패킷의 맨 앞에 싣는다. 그러지 않으면 앞의 것이 패스마다 있을 때 영영 가지 못한다.
    enum class Deferred : uint8 {
        Destroy,
        Rest,
        RequiredRpc, // 필수 객체의 맨 앞 신뢰 RPC다
    };

    static constexpr usize DeferredCount = 3;

    // 한 단계에서 보낼 것이 있는 객체다.
    struct PendingObjects {
        explicit PendingObjects(Allocator& allocator) noexcept : bits(allocator) {
        }

        Array<uint64> bits;
        // 켜진 bit의 수다. SetPending만 바꾼다.
        uint32 count = 0;
        // 다음 패킷이 처음 볼 객체다. Rest는 RPC만 남은 객체를 돌 때에만 쓴다.
        uint32 cursor = 0;
    };

    // 상대가 아직 처리하지 않은 큰 레코드의 메시지다.
    struct LargeRecord {
        explicit LargeRecord(Allocator& allocator) noexcept : tokens(allocator), rpcs(allocator) {
        }

        uint32 sequence = 0;
        usize bytes = 0;
        NetPacketItem item{};
        // 함께 정의한 번호다.
        Array<uint32> tokens;
        // 함께 실은 신뢰 RPC다.
        Array<NetPacketItem> rpcs;
    };

    struct Connection {
        explicit Connection(Allocator& allocator) noexcept
            : streams(allocator), known(allocator),
              pending{PendingObjects(allocator), PendingObjects(allocator),
                      PendingObjects(allocator), PendingObjects(allocator)},
              messages(allocator), knownTokens(allocator), allowed(allocator) {
        }

        // TryTakeRecord가 잡고 BeginPass가 놓는다.
        NetSparsePages<Page, NetRecordPageSlots> pages;
        // 객체마다 RPC 흐름의 회차다(8.14절). 받는 쪽은 이것이 바뀌면 두 방향의 순번을 처음으로
        // 돌린다. Record::epoch와 달리 소유가 바뀌어 처음부터 다시 보낼 때에는 그대로다. 객체를
        // 잊은 뒤에도 옛 흐름의 늦은 것을 가려야 하므로 page와 함께 놓지 않는다.
        Array<uint8> streams;
        // 레코드의 상태가 None이 아닌 객체의 bitmap이다. SetState만 바꾼다.
        Array<uint64> known;
        // Phase 순서다. 객체 하나는 많아야 한 곳에 있다.
        PendingObjects pending[PhaseCount];
        // 보낸 순서다.
        Array<LargeRecord> messages;
        usize messageBytes = 0;
        // 자리가 없어 기다리는 큰 레코드다. 그만한 자리가 나기 전에는 다시 만들지 않는다.
        uint32 waitingIndex = 0;
        usize waitingBytes = 0;
        // 큰 RPC가 자리를 썼다. 기다리는 큰 레코드가 있으면 그것이 먼저다(SendLarge).
        bool stateTurn = false;
        // 이보다 앞선 패킷은 다른 복제가 보냈다.
        uint64 firstPacket = 0;
        // 상대가 아는 토큰 번호의 bitmap이다.
        Array<uint64> knownTokens;
        // 이 복제에서 다시 쓰지 않는 번호다(NetTrafficMeter).
        uint32 serial = 0;
        uint32 number = 0; // AddConnection이 준 것이다
        uint32 shown = 0;  // SetLogNumber가 준 것이다
        // 결말을 모르는 레코드의 수다.
        uint32 outstanding = 0;
        uint32 blocked = 0;
        // remaining은 Record::initial이 켜진 레코드의 수다.
        NetInitialSync initial;
        // 사용자 필터가 받으라고 한 객체의 bitmap이다. 소유와 그룹은 넣지 않는다. 떠나는 중인 것도
        // 켜져 있다(NetInterest::IsLeaving).
        Array<uint64> allowed;
        uint32 filterData = 0;
        // 다음 JudgePass가 모든 Custom 객체를 묻는다.
        bool asksFilters = false;
        // 보고 있는 객체의 자리다. 0이면 없다.
        uint32 viewTargets[NetMaxViewTargets] = {};
        // 클라이언트가 예측하는 객체의 번호다. SetControlled가 준 차례다.
        NetObjectId controlled[NetMaxControlledObjects] = {};
        uint32 controlledCount = 0;
        // Deferred 순서다. 0이면 없다.
        uint32 deferred[DeferredCount] = {};
        uint8 nextDeferred = 0; // 다음에 볼 종류다
        uint32 lastCaller = 0;  // 마지막으로 미룬 RequiredRpc다. 다음 것은 이 뒤의 번호부터다
        // 미룬 것이 있으면 다음 패킷은 그것부터다.
        bool isDeferredTurn = false;
        bool wantsWholePacket = false;
        // 필수 객체가 문에 막혔는지 다음 판정에서 본다.
        bool checksRequired = false;
        bool isToldRequired = false;
        // 첫 JudgePass가 끝났다. 그 앞에 든 것은 접속해서 든 것이다.
        bool isJudged = false;
        NetScopeHistory history;
        NetLinkCounts counts;
        uint32 queuedRevision = 0; // 마지막으로 보낼 순서를 정한 패스다. 없으면 접속한 패스다
        bool hasQueued = false;
        // 정해 둔 보낼 순서에 없는 것이 생겼다.
        bool isQueueStale = true;
        // 레코드의 자리를 잡지 못했다. 다시 끄지 않는다(HasFailed).
        bool hasFailed = false;
        bool isTableFull = false; // hasFailed인 까닭이다
        // 이 연결에 쓴 레코드의 수다. checksumInterval개에 하나씩 합을 싣는다.
        uint32 checksumCount = 0;
        // 아직 meter_에 더하지 않은 것이다.
        NetTrafficLog traffic;
        // prioritizer_가 유한하지 않은 값을 낸 첫 객체와 그 타입이다. 0이면 없다. 아직 알리지
        // 않았다.
        uint32 oddWeight = 0;
        uint32 oddWeightSchema = 0;
        NetJobClaim claim; // 지금 이 연결의 것을 쓰는 작업이다
    };

    // 갱신 하나에 실은 NetDelta 필드를 센 것이다(7.75절).
    struct DeltaCounts {
        uint32 partial = 0;
        uint32 whole = 0;
        uint32 unitsSkipped = 0;
    };

    struct Written {
        uint32 index = 0;
        uint32 start = 0; // 쓴 버퍼의 첫 bit부터
        uint32 bits = 0;
        // Connection::traffic에 적어 둔 이 레코드의 필드가 끝나는 곳이다.
        usize fieldsEnd = 0;
        // NetStateWriter::calls에서 이 레코드의 RPC가 끝나는 곳이다.
        usize callsEnd = 0;
        DeltaCounts delta{};
    };

    // 레코드 하나에 싣는 부분 하나다. 값을 찾고 고르는 일은 부분마다 한 번만 한다.
    struct WrittenPart {
        NetStateRef state{};
        const NetSchema* schema = nullptr;
        NetFieldMask fields{};
        // 이 순번 뒤에 바뀐 것만 싣는다. 0이면 처음부터다.
        uint32 since = 0;
        // 상대가 확실히 가진 순번이다. NetDelta 필드의 단위는 이것과 견준다. 0이면 아는 것이 없다.
        uint32 acked = 0;
        // 확정되지 않은 것을 모두 싣는 필드와, 그 필드의 since다.
        NetFieldMask repeated{};
        uint32 repeatedSince = 0;

        uint32 SinceOf(usize field) const noexcept {
            return repeated.Test(field) ? repeatedSince : since;
        }
    };

    // 이 연결의 클라이언트가 예측하는데 상대가 가졌는지 모르는 것이 있는지다.
    bool HasUnconfirmed(const Connection& connection, const Record& record,
                        uint32 index) const noexcept;

    // 갱신에 실을 단위다. NetDelta 필드가 아니면 0이다.
    uint64 UnitsToWrite(const WrittenPart& part, uint32 field, DeltaCounts& counts) const noexcept;

    // 레코드 하나에 RPC를 싣는 자리다.
    struct RpcSpace {
        usize items = 0;     // 패킷의 장부에 남은 항목이다. 레코드의 것은 뺐다
        bool wanted = false; // 실을 것이 있다
        usize maxBits = NoLimit;
        usize count = 0; // 실은 수
        usize bits = 0;  // 실은 크기
        bool left = false;
        bool isCut = false;      // maxBits 때문에 남은 것이 있다
        bool headLeft = false;   // 맨 앞의 신뢰 RPC가 들어가지 않았다
        bool isHeadLeft = false; // 맨 앞의 신뢰나 비신뢰 RPC가 들어가지 않았다
    };

    enum class WriteOutcome : uint8 {
        Written,
        Nothing,  // 이 연결에 보이는 변화가 없다
        NotReady, // 첫 상태가 아직 없다
        Full,
    };

    // 패킷 하나를 채우는 동안의 것이다(NetServerReplicationPack.cpp).
    struct Packing {
        NetStateWriter& writer;
        Connection& connection;
        NetPacketWriter& packet;
        const NetValueContext& context;
        // 신뢰 메시지가 자리를 차지하지 않은 패킷이다. 여기에 혼자서도 들어가지 않으면 어느
        // 패킷에도 들어가지 않는다.
        bool isRoomy = false;
        bool hasTried = false;   // 하나라도 실었거나 자리가 모자랐다
        usize destroyedBits = 0; // Destroy 단계가 실은 파괴다. 미룬 하나는 세지 않는다
        // 맨 앞의 것이 신뢰 메시지 때문에 들어가지 않았다.
        bool isBlocked = false;
        // 다음 패킷에 갈 것이 남았다.
        bool hasMore = false;
        uint32 restMisses = 0;
    };

    enum class Fit : uint8 {
        Written,
        Settled, // 실을 것이 없거나, 지금은 쓸 수 없거나, 다른 갈래로 갔다
        Missed,  // 이 패킷에는 자리가 없다
        RpcsCut, // RPC만 있는 레코드인데 몫이 모자라다
        NoItems, // 장부에 자리가 없다
    };

    struct Attempt {
        Fit fit = Fit::Settled;
        usize bits = 0;
        usize rpcBits = 0;
        bool isFirst = false; // 이 패킷이 처음 써 본 것이다
        // 맨 앞의 신뢰 RPC나 맨 앞의 비신뢰 RPC가 들어가지 않았다. 한쪽의 작은 것이 실려도 다른
        // 쪽의 큰 것은 그대로 남는다.
        bool isRpcHeadLeft = false;
        bool isReliableLeft = false; // 그것이 신뢰 RPC다
    };

    // NetPacketItem::id의 배치다: 자리 24 bit, 회차 4 bit.
    static constexpr uint32 EpochBits = NetPacketItem::IdBits - NetObjectId::IndexBits;
    static constexpr uint32 EpochCount = 1u << EpochBits;

    // sender, 필터, 우선순위 안에서 부른 것이면 Fatal이다.
    void RequireNotSending() const noexcept;
    // 연결의 상태를 밖에 내주는 함수가 부른다. 작업 안에서 그 작업이 맡지 않은 연결을 읽으면
    // Fatal이다. 다른 작업이 고치고 있을 수 있다.
    static void RequireReadable(const Connection* connection) noexcept;
    void EnterStage(NetStage stage) noexcept {
        if (stages_ != nullptr) {
            (void)stages_->Enter(stage);
        }
    }
    // 필드의 값을 상태로 담을 때 쓴다.
    NetValueContext WithReferences(const NetValueContext& context) noexcept;
    // 상태를 쓸 때 쓴다.
    static NetValueContext WithReferences(const NetValueContext& context,
                                          NetStateWriter& writer) noexcept;
    Connection* ConnectionOf(uint32 number) const noexcept;
    // 상대가 아는 객체거나 결말을 기다리는 객체여야 한다. 자리가 없으면 Fatal이다. 모를 수 있는
    // 것은 FindRecord로 먼저 읽는다.
    static Record& RecordOf(Connection& connection, uint32 index) noexcept;
    // 없으면 자리를 잡는다. 못 잡으면 nullptr이고, 한계에 닿은 것이면 연결에도 적는다. 쓰지 않은
    // 자리는 다음 BeginPass가 놓는다.
    Record* TryTakeRecord(Connection& connection, uint32 index) noexcept;
    // 레코드의 상태는 이것으로만 바꾼다.
    static void SetState(Connection& connection, uint32 index, NetRecordState state) noexcept;
    // 자리가 없는 객체면 처음 값이다. nullptr은 번호가 범위 밖일 때뿐이다.
    static const Record* FindRecord(const Connection& connection, uint32 index) noexcept;
    static bool IsPageIdle(const Page& page) noexcept;
    // 쓰지 않는 자리를 놓는다. Record&를 쥔 곳이 없을 때만 부른다.
    void ReleasePages() noexcept;
    Result<void> TryCover(Connection& connection, uint32 slotCount) noexcept;
    // 자리가 needed개가 될 때까지 slots_에 더하는 일이 실패하지 않게 한다. 모자라면 넉넉히 잡되
    // limit(maxObjects_)을 넘지 않는다. needed는 limit을 넘지 않아야 한다.
    Result<void> TryCoverSlots(uint32 needed, uint32 limit) noexcept;
    // 빈 자리가 있어야 한다.
    uint32 PopFreeSlot() noexcept;
    Result<uint32> TakeSlot() noexcept;
    void ReleaseSlot(uint32 index) noexcept;
    bool IsValidDesc(const NetObjectDesc& desc) const noexcept;
    // 잡아 둔 자리에서 복제를 시작한다. 실패하면 자리는 비어 있다.
    Result<void> FillSlot(uint32 index, const NetObjectDesc& desc,
                          const NetValueContext& context) noexcept;
    // Unregister의 나머지다. RPC는 정리했다. id는 등록한 것이다.
    void FinishUnregister(NetObjectId id) noexcept;
    // Live인 객체의 등록을 푼다. 아는 연결이 없으면 자리도 놓는다.
    void EndSlot(uint32 index) noexcept;
    // Dying인 객체를 아는 연결에 알릴 NetRecordEnd다.
    static uint8 DyingEnd(const Slot& slot) noexcept;
    void RetireSlot(uint32 index) noexcept;
    void RetireStopped() noexcept;
    void ClearSlot(uint32 index) noexcept;
    Slot* SlotOf(NetObjectId id) noexcept;
    Result<void> TryAddPart(uint32 index, ObjectHandle object, uint32 serial, TypeId as,
                            const NetValueContext& context) noexcept;
    Result<void> TryAddBasePart(uint32 index, const NetBasePart& part,
                                const NetValueContext& context) noexcept;
    // slot의 부분 하나를 놓는다. parts에서 빼는 것은 부른 쪽이 한다.
    void DropPart(Slot& slot, const NetObjectPart& part) noexcept;
    static TypeId OwnTypeOf(const Slot& slot, ObjectHandle part) noexcept;
    Result<SlotOptions*> OptionsOf(Slot& slot) noexcept;

    // 구한 적이 없으면 null이다.
    static const CellList* CellsOf(const Slot& slot) noexcept {
        return slot.options && slot.options->cells.version != 0 ? &slot.options->cells : nullptr;
    }

    Result<void> CopyFieldGroups(Slot& slot, uint32 schema) noexcept;
    void DropFieldGroups(uint32 index, uint32 schema) noexcept;
    // 다음 패스에 보내야 할 것이 생겼다. 실패하지 않는다.
    void Touch(uint32 index) noexcept;
    // 저장된 그대로가 아니게 됐다. untouched이던 것이면 다음 패스에 전체를 보낸다.
    void NoteTouch(uint32 index, NetTouch why) noexcept;
    // 값이 바뀐 객체다. part는 이 패스에 바뀐 상태다.
    void NoteChanged(uint32 index, NetStateRef part) noexcept;
    void EndUntouched(Slot& slot, NetTouch why) noexcept;
    // 처음 상태를 다 담은 후보를 보내지 않게 한다.
    void ConfirmUntouched() noexcept;
    // 켜기로 한 필드를 연다.
    void OpenFields(Slot& slot, uint32 revision) noexcept;
    // 상태를 잃은 객체를 정리한다. 구성의 변화는 revision에 실린다.
    void DropLostObjects(uint32 revision) noexcept;
    void DropSubobject(uint32 index, usize number, uint32 revision) noexcept;
    void ApplyTouched() noexcept;

    // SetInitialOnlyFields의 뒷부분이다(NetServerReplicationInitial.cpp).

    // 이 패스가 담은 객체의 목록을 바꾸고 처음부터 다시 보내게 한다.
    void SwitchInitialOnly() noexcept;
    // unread는 담지 못한 필드이고 always는 타입이 처음에만 보내라고 한 것이다. 바꿨으면 참이다.
    static bool TrySwitch(InitialOnlyFields& entry, const NetFieldMask& unread,
                          const NetFieldMask& always) noexcept;
    // 이 객체의 항목이다. 없으면 만든다. 오류: OutOfMemory.
    Result<InitialOnlyFields*> InitialOnlyOf(Slot& slot, ObjectHandle object) noexcept;
    // 다음 패스에 항목을 본다. 실패하지 않는다.
    void QueueSwitch(uint32 index, NetTouch why) noexcept;
    static bool HasInitialOnly(const Slot& slot, ObjectHandle object) noexcept;
    // 처음 값을 다시 보내라는 부탁이 남았는지다(ResendInitialFields).
    static bool HasResend(const Slot& slot) noexcept;
    static void DropInitialOnly(Slot& slot, ObjectHandle object) noexcept;

    bool UsesGroup(const Slot& slot, NetGroupId group) const noexcept;
    bool HasFieldGroup(const Slot& slot, NetGroupId group) const noexcept;

    // 범위를 정하는 일이다(NetServerReplicationInterest.cpp).

    class Gates;

    // 거리가 이기지 못하는 문을 정하는 설정이다.
    struct Doors {
        NetObjectFilter filter = NetObjectFilter::Always;
        uint32 owner = 0;
        NetGroupId group{};
    };

    static Doors DoorsOf(const Slot& slot) noexcept {
        return Doors{.filter = slot.filter, .owner = slot.owner, .group = slot.group};
    }

    NetObjectAudience AudienceOf(const Slot& slot) const noexcept;
    // isNameLost면 필터의 이름을 적을 메모리가 없었던 것과 같다.
    Result<bool> ApplyAudience(NetObjectId id, const NetObjectAudience& audience,
                               bool isNameLost) noexcept;
    // 그룹, 소유, 사용자 필터가 이 연결을 막지 않는지다. 무엇도 이것을 이기지 못한다.
    bool LetsThrough(const Doors& doors, uint32 index, uint32 connection) const noexcept;
    // 설정과 거리가 이 연결에 보내라고 하는지다. 객체가 살아 있는지와 레벨의 번호는 보지 않는다.
    bool Reaches(uint32 index, uint32 connection) const noexcept;
    bool InScope(uint32 index, uint32 connection) const noexcept;
    // 보내는 중이거나 상대가 갖고 있다. 끝내는 것과 멈춘 것은 아니다.
    static bool IsReceiving(const Record& record) noexcept;
    // 범위대로 들이거나 빼고, 바뀌었으면 적는다. Judged이면 무엇이 정했는지를 찾아 적는다.
    void FollowScope(uint32 connection, uint32 index, bool isInScope, NetScopeCause cause) noexcept;
    NetScopeCause JudgedCause(uint32 connection, uint32 index, bool isInScope) const noexcept;
    void CountScope(uint32 connection) noexcept;
    // 떠남 지연 때문에만 남은 것인가. 소유한 것은 필터가 거절해도 나가지 않는다.
    bool IsLeaving(uint32 connection, uint32 index) const noexcept;
    // 필터가 before의 것에서 바뀌었다. Spatial이 되었으면 받던 연결이 이어 받게 한다. 범위를 다시
    // 정하기 앞에 부른다.
    void FollowFilter(uint32 index, const Doors& before) noexcept;

    // 사용자 필터다(NetServerReplicationFilters.cpp).

    static bool IsAllowed(const Connection& connection, uint32 index) noexcept;
    static void PutAllowed(Connection& connection, uint32 index, bool isAllowed) noexcept;
    // Custom이고 Live인 객체의 bitmap이다.
    void PutCustom(uint32 index, bool isCustom) noexcept;
    template <typename Fn>
    void VisitCustoms(Fn&& fn) const noexcept;
    // 새로 등록한 자리다. slot.filter와 slot.custom을 정한 뒤에 부른다.
    void FillFilter(uint32 index, NetObjectId id) noexcept;
    // 다음 JudgePass가 모든 연결에 묻는다. 그때까지 RPC를 쥔다.
    void AskAgain(uint32 index) noexcept;
    void SetJudge(uint32 index, NetObjectId judge) noexcept;
    // 필터의 이름이나 값이 바뀌었다. FollowFilter 뒤에 부른다.
    void FollowCustom(uint32 index, bool isNew, NetObjectId judge) noexcept;
    // 필터가 더해지거나 빠졌다.
    void AskUsersOf(uint32 custom) noexcept;
    // 필터에 물어 Custom 객체를 받을 연결을 정한다. 가운데는 연결마다 worker가 부르고, 그 연결만
    // 고친다. StartFilters는 그런 객체가 있는지를 준다.
    bool StartFilters() noexcept;
    void FollowFilters(Connection& connection, uint32 worker, uint64 nowMs) const noexcept;
    void FinishFilters() noexcept;
    void AskFilters(Connection& connection, uint32 worker, uint64 nowMs) const noexcept;
    void BorrowAnswers(Connection& connection) const noexcept;
    Result<void> TryReserveJudges(uint32 workers) noexcept;
    // 값이 그대로일 때 이 짝을 다시 물을 때까지의 패스다. pass가 그 차례면 0이다.
    static uint32 SlicePassesLeft(uint64 pass, uint32 connection, uint32 index,
                                  uint32 slicePasses) noexcept {
        const auto beyond = static_cast<uint32>((pass + connection + index) % slicePasses);
        return beyond == 0 ? 0 : slicePasses - beyond;
    }

    // 필터가 없다. 소유 연결만 남긴다.
    void CloseFilter(uint32 index) noexcept;
    void TakeAnswer(Connection& connection, uint32 index, bool allows, bool hasDelay,
                    uint64 nowMs) const noexcept;
    void SetAllowed(Connection& connection, uint32 index, bool isAllowed) const noexcept;
    bool CanBorrow(const Slot& slot) const noexcept;
    // 지금의 필터로 받을 연결이 정해졌는지다(NetInterest::IsJudged). RPC가 본다.
    bool IsJudged(uint32 index) const noexcept;
    NetFilterConnection FilterConnectionOf(const Connection& connection) const noexcept;
    NetFilterObject FilterObjectOf(uint32 index) const noexcept;
    double Weigh(Connection& connection, uint32 index, const NetPriorityObject& of) const noexcept;

    // 범위나 보이는 필드가 바뀌었을 수 있다. revealed면 보이는 필드나 역할이 바뀌었다.
    void Rescope(uint32 connection, uint32 index, bool revealed) noexcept;
    void Enter(uint32 connection, uint32 index) noexcept;
    void Leave(uint32 connection, uint32 index) noexcept;
    void BeginDestroy(Connection& connection, uint32 index, uint8 end) noexcept;
    // BeginDestroy의 나머지다. RPC는 정리했다. 이 연결의 것만 고친다.
    void StartDestroying(Connection& connection, uint32 index, uint8 end) const noexcept;
    void Forget(Connection& connection, uint32 index) noexcept;
    // 기록만 지운다. 자리는 이 연결이 아직 쥐고 있다.
    void ClearRecord(Connection& connection, uint32 index) noexcept;
    // 연결 하나가 자리를 놓는다. 마지막이었으면 끝난 자리를 정리한다.
    void ReleaseKnown(uint32 index) noexcept;
    // Binding인 객체의 번호가 도착했다.
    void OpenBinding(Connection& connection, uint32 index) noexcept;
    static void NextEpoch(Record& record) noexcept;
    // 상대가 객체를 새로 만들거나 새로 잇는다. RPC의 흐름도 새것이다.
    static void StartStream(Connection& connection, uint32 index) noexcept;
    // 상대가 모르고 기다리는 결말도 없으면 처음 값으로 되돌리고, 자리를 놓을 수 있다고 적는다.
    static void ResetIfIdle(Connection& connection, uint32 index) noexcept;
    // 다음 레코드가 역할과 흐름의 회차를 싣는지다. 생성은 언제나 싣는다.
    static bool CarriesRole(const Record& record) noexcept {
        return record.acked == 0;
    }

    // 보낼 수 없는 까닭이다.
    enum class NoSend : uint8 {
        None,
        OldPackets, // 회차를 다 써 옛 패킷의 결말을 기다린다
        OutOfScope,
        Message, // 보낸 메시지를 상대가 아직 처리하지 않았다
        Answer,  // 생성이나 파괴의 결말을 기다린다
        Nothing,
        NoState,   // 처음 상태를 담지 못해 RPC만 남았다
        TooLarge,  // 상태가 막힌 채 RPC만 남았다
        Structure, // RPC가 구성의 확정을 기다린다
        Number,    // 레벨의 번호를 보냈다
    };

    NoSend WhyNotSend(const Record& record, uint32 index) const noexcept;
    bool CanSend(const Record& record, uint32 index) const noexcept;
    // 문이 막는지는 보지 않는다.
    static bool IsRequired(const Slot& slot, const Connection& connection, uint32 index) noexcept;
    // 필수 객체가 그룹이나 소유 때문에 가지 못하는 연결을 한 번 알린다.
    void CheckRequired(Connection& connection) noexcept;
    static bool IsValidSchedule(const NetObjectSchedule& schedule) noexcept;
    // isLosing은 손실을 처리하는 동안이다. 다시 보낼 것이 기다린 만큼 앞서게 한다.
    void Refresh(Connection& connection, uint32 index, bool isLosing = false) const noexcept;
    // 이번 패스에 바뀐 객체를 받는 연결에만 알린다. 연결을 jobs로 나눈다. null이면 혼자 한다.
    void RefreshChanged(NetJobRunner* jobs) noexcept;
    // 자리는 언제나 있다. 실패하지 않는다.
    void NoteAudience(uint32 index) noexcept;
    // 복제하던 것을 잃었다. 거기에 붙은 것이 가리킬 수 있는지도 달라진다.
    void NoteLost() noexcept {
        ++lostRegistrations_;
        ++audienceMarks_;
    }

    void SetPending(Connection& connection, uint32 index, bool on,
                    bool isLosing = false) const noexcept;
    // 너무 커서 보내지 못한다. 기다리던 RPC도 버린다.
    void SetBlocked(Connection& connection, uint32 index) noexcept;
    static void ClearBlocked(Connection& connection, uint32 index) noexcept;
    // 범위에서 나간 객체를 받는 쪽에 둔 채 멈춘다.
    void Pause(Connection& connection, uint32 index) noexcept;

    // 초기 집합이다(NetServerReplicationSync.cpp).

    // 찍을 때 기다려야 하는 레코드인지다.
    static bool NeedsInitial(const Record& record, const Slot& slot) noexcept;
    // 이 레코드를 더 기다리지 않는다. 받았거나, 갈 까닭이 없어졌다. 레코드의 상태를 바꾸는 가장
    // 안쪽 함수가 부른다. 빠뜨리면 접속이 끝나지 않는다.
    static void EndInitial(Connection& connection, Record& record) noexcept;

    NetStateRef StateOf(const NetObjectPart& part) const noexcept;
    NetFieldMask VisibleFields(uint32 number, const Slot& slot, const NetObjectPart& part,
                               const NetSchema& schema, bool first) const noexcept;
    // 처음 상태를 다 담았는지다.
    bool IsWritable(const Slot& slot) const noexcept;
    // 참이면 어느 객체를 물어도 IsWritable이 참이다. 거짓이면 하나씩 묻는다.
    bool AreAllWritable() const noexcept;

    // 패킷을 채우는 일이다(NetServerReplicationPack.cpp).

    static bool IsPending(const Connection& connection, Phase phase, uint32 index) noexcept;
    // 보낼 것이 된 뒤의 패스 수다.
    uint32 WaitedOf(const Connection& connection, uint32 index) const noexcept;
    NetSendScore SendScoreOf(const Connection& connection, uint32 index, uint32 waited,
                             uint32 interval) const noexcept;
    // 아래의 record와 distance는 이 연결의 이 객체의 것이다. 부르는 쪽이 한 번만 찾는다.
    NetSendScore SendScoreOf(const Connection& connection, uint32 index, const Record& record,
                             uint8 distance, uint32 waited, uint32 interval) const noexcept;
    // 지금 순번의 간격이다. 기다리지 않을 것이면 1이다.
    uint32 IntervalOf(const Connection& connection, uint32 index) const noexcept;
    uint32 IntervalOf(const Connection& connection, uint32 index, const Record& record,
                      uint8 distance) const noexcept;
    bool IsSendTurn(const Connection& connection, uint32 index) const noexcept;
    // interval은 IntervalOf의 값이다.
    bool IsSendTurn(uint32 index, const Record& record, uint32 interval) const noexcept;
    // 이번 패스에 보낼 것이 남았다. 꺼낸 것을 순서에 되돌린 뒤에 묻는다.
    bool HasUnsent(const NetStateWriter& writer, const Connection& connection) const noexcept;
    bool HasRequiredTurn(const Connection& connection) const noexcept;
    void BuildQueue(NetStateWriter& writer, Connection& connection) const noexcept;
    static bool IsInPacket(const NetStateWriter& writer, uint32 index) noexcept;
    // 더는 미룰 까닭이 없는 것을 잊고, 이번에 실을 종류를 고른다. 없으면 DeferredCount다.
    usize PickDeferred(Connection& connection) const noexcept;
    static void Defer(Connection& connection, Deferred kind, uint32 index) noexcept;
    static void Forget(Connection& connection, Deferred kind, uint32 index) noexcept;
    // 레코드 하나를 실어 본다. maxBits는 레코드의, maxRpcBits는 그 RPC의 몫이다.
    Attempt TryRecord(Packing& packing, uint32 index, usize maxBits,
                      usize maxRpcBits) const noexcept;
    // 미룬 것을 실었는지를 준다.
    bool WriteDeferred(Packing& packing, usize kind) const noexcept;
    void WriteRequired(Packing& packing, usize maxRpcBits) const noexcept;
    // 크기의 합이 maxBits를 넘지 않게, stopBits에 이를 때까지 싣는다.
    void WriteDestroys(Packing& packing, usize maxBits, usize stopBits) const noexcept;
    void WriteRest(Packing& packing, usize stopBits) const noexcept;
    // 상태는 실었지만 RPC가 남은 객체를 돌아가며 싣는다.
    void WriteLeftRpcs(Packing& packing) const noexcept;

    WriteOutcome WriteRecord(NetStateWriter& writer, Connection& connection, const Record& record,
                             uint32 index, NetBitWriter& bits, RpcSpace& rpcs,
                             const NetValueContext& context) const noexcept;
    // part에 객체가 있어야 하고 처음 상태를 담은 뒤여야 한다.
    WrittenPart PartToWrite(uint32 number, const Slot& slot, const NetObjectPart& part,
                            const Record& record, bool create) const noexcept;
    WriteOutcome WriteObject(NetStateWriter& writer, Connection& connection, const Record& record,
                             uint32 index, bool create, NetBitWriter& bits,
                             const NetValueContext& context) const noexcept;
    void WriteStructure(const Slot& slot, NetBitWriter& writer) const noexcept;
    // 레벨에 놓인 객체의 기본 부분 가운데 없는 것이 있는지다.
    static bool LacksBasePart(const Slot& slot) noexcept;
    // allowed가 거짓이면 이번에는 싣지 않는다고 적는다.
    void WriteSums(NetStateWriter& writer, Connection& connection, const Slot& slot, bool allowed,
                   NetBitWriter& bits) const noexcept;
    static bool HasRoom(const Connection& connection, const NetMessageRoom& room,
                        usize bytes) noexcept;
    WriteOutcome WriteMessage(Connection& connection, uint32 index, NetMessageSender& sender,
                              const NetValueContext& context) noexcept;
    // 캡처의 쪽지다(NetServerReplicationNotes.cpp). 실은 것이 줄을 떠나기 앞, CommitWritten보다
    // 먼저 부른다. 자리는 contentStart부터 센다.
    NetStateNote NoteOf(const Connection& connection, const Written& written,
                        usize contentStart) const noexcept;
    // 레코드 안의 것을 적는다. first는 앞 레코드다(끝나는 곳만 본다).
    void NoteContents(const NetStateWriter& writer, const Connection& connection,
                      const Written& written, usize contentStart, const Written& before,
                      NetStateNoteWriter& notes) const noexcept;
    void NoteFrame(NetStateWriter& writer, const Connection& connection, usize contentStart,
                   NetPacketWriter& packet) const noexcept;
    void CommitWritten(NetStateWriter& writer, Connection& connection,
                       const NetValueContext& context) const noexcept;
    void CommitRecord(NetStateWriter& writer, Connection& connection, const Written& written,
                      const NetValueContext& context) const noexcept;
    // 작업 하나가 센 레코드와 RPC를 합친다.
    void TakeCounts(NetStateWriter& writer) noexcept;
    // stats가 null이면 그 수는 버린다.
    static void TakeStats(NetStateWriter& writer, NetStatBlock* stats) noexcept;
    // 작업이 연결에 적어 둔 것을 합치고 알린다. 연결 순으로 부른다.
    void TakeNotes(Connection& connection) noexcept;
    // 연결 하나가 객체 count개까지 순서에 넣을 수 있게 한다. 오류: OutOfMemory.
    Result<void> TryReserveQueues(usize count) noexcept;
    Result<UniquePtr<NetStateWriter>> TryMakeWriter(NetServerReferences& references,
                                                    uint32 maxTokens) const noexcept;
    void SettleNothing(Connection& connection, uint32 index) const noexcept;
    void ResolveItem(Connection& connection, const NetPacketItem& item, bool delivered) noexcept;

    // 글이다(NetServerReplicationText.cpp).

    void DescribePart(const Slot& slot, usize number, const NetObjectTextOptions& options,
                      const NetValueContext& context, StringBuilderBase& out) noexcept;
    void DescribeConnection(uint32 number, uint32 index, const NetObjectTextOptions& options,
                            StringBuilderBase& out) const noexcept;
    // 번호와 타입, 있으면 표시 이름이다.
    void AppendObjectName(StringBuilderBase& out, uint32 index,
                          const NetObjectTextOptions& options) const noexcept;
    // 거리를 재는 묶음의 뿌리와 층, 반경이다. Spatial의 것이다.
    void DescribeRoot(uint32 index, StringBuilderBase& out) const noexcept;
    // 연결이 지금 상태를 모두 확인했는지다.
    bool HasConfirmed(const Connection& connection, uint32 index) const noexcept;
    // 이 부분의 필드 가운데 이 연결에 InitialOnly이거나 그렇게 정한 것이다.
    NetFieldMask InitialFieldsOf(uint32 connection, const Slot& slot,
                                 const NetObjectPart& part) const noexcept;

    // 까닭이다(NetServerReplicationWhy.cpp — 7.31절). 판정이 쓰는 함수로 구한다. IsSending()이면
    // 필터를 묻는 중이라 반쯤 고친 상태일 수 있으므로 읽지 않는다.

    // 범위에 들지 못하게 막는 것이다. bit로 모아 함께 막는 것을 모두 적는다.
    enum class Block : uint8 {
        NoNumber, // 놓인 레벨이 그곳에서 열리지 않았거나 번호가 아직 가지 않았다
        OwnerOnly,
        NotJudged, // 묶음이나 반경이 바뀌었거나 연결이나 객체가 첫 판정 앞이다
        NoRoot,
        TooFar,
        NoCell,
        Later, // 막는 것이 없다. 다음 전체 판정에서 든다
        NoFilter,
        FilterWaits,
        FilterNotAsked,
        Refused,
        OutsideGroup,
    };

    static constexpr uint32 BlockCount = 12;

    // 범위에 든 까닭이다. 여럿이면 앞의 것 하나다.
    enum class Reason : uint8 {
        Always,
        Owned,
        Filter,
        Carried, // 앞의 판정이 남아 있고 다음 판정이 다시 정한다
        Pinned,
        InRange,
        Brought,
        Leaving, // 떠남 지연 때문에 남았다
        Stale,   // 막는 것이 생겼다. 다음 전체 판정에서 떠나기 시작한다
    };

    static constexpr uint32 ReasonCount = 9;

    NetInterestWhy ExplainInterest(uint32 connection, uint32 index) const noexcept;
    // Block의 bit다. 범위 안이면 NoNumber만 있을 수 있다. 객체가 살아 있는지는 보지 않는다.
    uint32 BlocksOf(uint32 connection, uint32 index, const NetInterestWhy& why) const noexcept;
    // 거리로 거르는 것이 막는 까닭이다.
    uint32 DistanceBlocksOf(uint32 connection, uint32 index,
                            const NetInterestWhy& why) const noexcept;
    // 범위 안일 때 부른다.
    Reason ReasonOf(uint32 connection, uint32 index, const NetInterestWhy& why) const noexcept;
    static StringView BlockName(Block block) noexcept;
    static StringView ReasonName(Reason reason) noexcept;
    static StringView NoSendText(NoSend why) noexcept;
    void AppendBlock(StringBuilderBase& out, Block block, uint32 connection, uint32 index,
                     const NetInterestWhy& why) const noexcept;
    void AppendBlocks(StringBuilderBase& out, uint32 blocks, uint32 connection, uint32 index,
                      const NetInterestWhy& why) const noexcept;
    void AppendLeaveLeft(StringBuilderBase& out, const NetInterestWhy& why) const noexcept;
    void AppendReason(StringBuilderBase& out, uint32 connection, uint32 index,
                      const NetInterestWhy& why) const noexcept;
    // 레벨에 놓이지 않았거나 그 번호를 상대에게 보냈는가.
    bool HasNumber(uint32 connection, uint32 index) const noexcept;

    // 사용자 필터의 답이 어디까지 왔는가. 막는 까닭과 필터의 줄이 함께 쓴다.
    enum class FilterState : uint8 {
        Unregistered,
        Waits,
        NotAsked,
        Answered
    };
    FilterState FilterStateOf(uint32 connection, uint32 index) const noexcept;
    // 연결이 이 객체를 모르는 까닭이다.
    void NoteWhyUnknown(uint32 index, uint32 connection, NetTextNotes& notes) const noexcept;
    // 결론 하나다. 줄을 끝낸다.
    void AppendVerdict(StringBuilderBase& out, uint32 connection, uint32 index,
                       const NetInterestWhy& why) const noexcept;
    void DescribeGates(uint32 connection, uint32 index, const NetInterestWhy& why,
                       const NetObjectTextOptions& options, StringBuilderBase& out) const noexcept;
    void DescribeFilterAnswer(uint32 connection, uint32 index, const NetInterestWhy& why,
                              StringBuilderBase& out) const noexcept;
    void DescribeDistance(uint32 connection, uint32 index, const NetInterestWhy& why,
                          StringBuilderBase& out) const noexcept;
    // 레코드와 갈래, 차례, 점수, 연결의 줄이다.
    void DescribeSending(uint32 number, uint32 index, StringBuilderBase& out) const noexcept;

    // 이만큼 사이를 두고 훑는다. 두 번 이어서 보이면 알린다.
    static constexpr uint64 MissingTargetNs = 5'000'000'000;
    void NoteMissingTarget(NetStateRef user, uint32 field, uint64 target) noexcept;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    const NetSchemaTable* table_;
    NetStateStore store_;
    NetStateCapture capture_;
    NetGroupSet groups_;
    NetFilterSet filters_;
    NetInterest interest_;
    // 레벨을 내보내거나 뺄 때마다 오른다(NetServerLevels). 0은 쓰지 않는다.
    uint32 cellVersion_ = 1;
    // TryInitialize가 만든다.
    NetDeepConst<NetServerReferences> references_;
    Array<Slot> slots_;
    // 객체 수를 따라가는 배열이 모두 이만큼은 갖는다(TryCoverSlots).
    uint32 coveredSlots_ = 0;
    Array<uint64> customs_;
    // Registry 슬롯 번호로 찾는 자리다.
    Array<uint32> indexOf_;
    Array<UniquePtr<Connection>> connections_;
    NetSendTable sendTable_;
    const NetPrioritizer* prioritizer_ = nullptr;
    // prioritizer_가 유한하지 않은 값을 냈다고 알렸다.
    bool isWeightTold_ = false;
    // JudgePass마다 오른다. 어느 객체를 물을 차례인지 정한다.
    uint32 filterPass_ = 0;
    // 연결의 값이 바뀌어 다음 JudgePass까지 Custom 객체를 받을 연결을 모른다.
    bool isCustomStale_ = false;
    // 연결의 패킷을 쓰는 작업의 것이다. worker 번호로 찾는다. 하나는 TryInitialize가 만든다.
    // const인 곳에서도 고칠 수 있다. 자기 번호의 것은 그 작업만 쓰기 때문이다.
    Array<UniquePtr<NetStateWriter>> writers_;
    // writers_의 순서가 모두 갖는 자리다(TryReserveQueues).
    usize queueSlots_ = 0;
    uint32 maxTokens_ = 0;
    // 게임 스레드가 큰 레코드를 쓰는 것이다.
    NetDeepConst<NetStateWriter> largeWriter_;
    // CountScope가 마지막으로 센 연결이다.
    uint32 countedConnection_ = 0;
    // RefreshChanged가 쓰는 bitmap이다. slots_의 자리를 모두 담고, 부르지 않는 동안 비어 있다.
    Array<uint64> changedObjects_;
    // TakeAudienceChanged가 꺼낼 것이다. slots_의 자리를 모두 담는다.
    Array<uint64> audienceChanged_;
    usize audienceNext_ = 0;
    uint64 audienceMarks_ = 0;
    uint32 lostRegistrations_ = 0;
    bool hasAudienceChanged_ = false;
    // 다음 패스에 바뀐 것으로 칠 자리다. slots_만큼 자리를 잡아 둔다.
    Array<uint32> touched_;
    // InitialOnlyFields::wanted를 기다리는 자리다. slots_만큼 자리를 잡아 둔다.
    Array<uint32> switching_;
    // maybeUntouched인 자리다. 그사이 풀린 것도 있을 수 있다.
    Array<uint32> untouchedCandidates_;
    // 메시지 하나를 만드는 자리다. 처음 쓸 때 잡는다.
    Array<uint8> message_;
    Array<NetSchemaTraffic> traffic_;
    // TryInitialize가 만든다.
    NetDeepConst<NetTrafficMeter> meter_;
    NetDeepConst<NetFieldReports> missingTargets_;
    NetDeepConst<NetServerLevels> levels_;
    NetRpcMeter rpcMeter_; // rpcs_가 끝날 때까지 센다
    NetRpcLog rpcLog_;     // 이것도 그렇다
    NetDeepConst<NetRpcOutbox> rpcs_;
    // NetServerReplicationDesc::allowedMissing이다.
    Array<Guid> allowedMissing_;
    NetStageClock* stages_ = nullptr;
    uint64 targetsSeenNs_ = 0;
    uint32 lastConnectionSerial_ = 0;
    uint32 maxObjects_ = 0;
    uint32 maxGroups_ = 0;
    uint32 checksumInterval_ = 0;
    uint32 indexBits_ = 0;
    uint32 revision_ = 0;
    // 정리를 마친 NetStateCapture::LostCount()다.
    uint32 lostSeen_ = 0;
    uint32 serverTick_ = 0;
    uint32 liveCount_ = 0;
    uint32 awaitingCount_ = 0;
    uint32 untouchedCount_ = 0;
    // 빈 자리의 queue다. 오래 비어 있던 것이 앞이다.
    uint32 firstFree_ = 0;
    uint32 lastFree_ = 0;
    uint32 freeCount_ = 0;
    // 끝내는 중인(Stopping) 자리의 queue다. 먼저 끝낸 것이 앞이다.
    uint32 firstStopped_ = 0;
    uint32 lastStopped_ = 0;
    uint8 worldEpoch_ = 0;
    bool recordGuards_ = false;
    bool skipUntouched_ = true;
    bool keepsPages_ = false;
    uint32 pageChunks_ = NumericLimits<uint32>::Max(); // LimitPages가 줄인다
    bool sending_ = false;
};

} // namespace rocks::net
