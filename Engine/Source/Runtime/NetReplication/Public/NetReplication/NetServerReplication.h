#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetStateCapture.h>
#include <NetReplication/NetStateStore.h>
#include <NetTransport/NetPacketWriter.h>

namespace rocks::net {

// 객체를 어느 연결에 보내는지다. 거리로 고르는 것은 NW8에서 더한다.
enum class NetObjectFilter : uint8 {
    Always,
    OwnerOnly,
};

struct NetObjectDesc {
    ObjectHandle root{};
    // 기본 subobject다. 받는 쪽이 같은 타입의 객체를 만들면 같은 순서로 생기는 것이어야 한다.
    Span<const ObjectHandle> subobjects{};
    NetObjectFilter filter = NetObjectFilter::Always;
    // 다른 객체보다 먼저 보낸다.
    bool required = false;
    // 소유 연결이다(AddConnection). 0이면 없다.
    uint32 owner = 0;
};

// 등록한 객체 하나를 이루는 것이다.
struct NetObjectPart {
    ObjectHandle object{};
    uint32 schema = 0; // NetSchemaTable의 번호
};

struct NetServerReplicationDesc {
    // 자리의 수다. 자리 0은 쓰지 않으므로 객체는 하나 적게 들어간다. 2–2^24.
    uint32 maxObjects = 131'072;
    // 레코드마다 길이와 표식을 싣는다. 받는 쪽과 같아야 한다.
    bool recordGuards = false;
    // 첫 패스의 순번은 이것 + 1이다.
    uint32 lastRevision = 0;
};

// 연결 하나가 객체 하나를 어디까지 아는지다(6.6절).
enum class NetRecordState : uint8 {
    None,
    Creating, // 생성 레코드가 아직 확정되지 않았다
    Present,
    Destroying, // 파괴 레코드가 아직 확정되지 않았다
};

// schema 하나의 누적 수다.
struct NetSchemaTraffic {
    uint64 records = 0;
    uint64 creates = 0;
    uint64 bits = 0;
    uint64 resent = 0; // 손실로 되돌린 레코드
};

// 권한 쪽의 복제다(Docs/Design/GameNetworking 6·7장). 등록한 객체의 상태를 연결마다 필요한 만큼
// State frame에 싣고, 패킷의 결말로 연결이 가진 상태를 따라간다. 세션과 World를 모른다.
//
// Registry의 소유 스레드에서만 쓴다. registry·schemas·table은 이것보다 오래 살아야 한다.
//
// 객체는 회수되기 전에 Unregister한다.
//
// 사용 예:
//   NetServerReplication replication(registry, access, schemas, table);
//   if (auto ready = replication.TryInitialize({}); !ready) { return ready; }
//   auto id = replication.Register({.root = actor.Handle()});
//   auto connection = replication.AddConnection();
//   ...
//   // 송신 때마다
//   replication.BeginPass(tick, worldEpoch, context);
//   // NetConnectionClient::WriteFrames
//   return replication.WriteState(connection.Value(), packet, context);
//   // NetConnectionClient::OnPacketFate
//   replication.OnPacketFate(connection.Value(), fate);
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
    // 이미 등록한 객체가 있으면 AlreadyExists, 타입이 table에 없으면 NotFound, 없는 소유 연결이나
    // 너무 많은 subobject면 InvalidArgument, 자리가 없으면 CapacityExceeded,
    // NetStateCapture::Add의 오류.
    ROCKS_NETREPLICATION_API Result<NetObjectId> Register(const NetObjectDesc& desc,
                                                          const NetValueContext& context) noexcept;

    // 복제를 끝내고, 객체를 알던 연결에 파괴를 알린다. 옛 번호면 아무것도 하지 않는다. 자리는 모든
    // 연결이 파괴를 확인한 뒤에 다시 쓴다.
    ROCKS_NETREPLICATION_API void Unregister(NetObjectId id) noexcept;

    // 루트나 subobject의 번호다. 어느 쪽이든 루트의 번호이고, 없으면 null이다.
    ROCKS_NETREPLICATION_API NetObjectId Find(ObjectHandle object) const noexcept;

    ROCKS_NETREPLICATION_API bool IsRegistered(NetObjectId id) const noexcept;

    // 루트가 앞이고 subobject가 등록한 순서로 뒤다. 옛 번호면 비어 있다. 다음 Register나
    // Unregister까지 유효하다.
    ROCKS_NETREPLICATION_API Span<const NetObjectPart> Parts(NetObjectId id) const noexcept;

    // 소유 연결이다. 없거나 옛 번호면 0이다.
    ROCKS_NETREPLICATION_API uint32 OwnerOf(NetObjectId id) const noexcept;

    // 소유 연결을 바꾼다. 0이면 없앤다. 오류: 옛 번호나 없는 연결이면 InvalidArgument.
    ROCKS_NETREPLICATION_API Result<void> SetOwner(NetObjectId id, uint32 connection) noexcept;

    // 지금 있는 객체를 모두 보낼 연결을 더한다. 번호는 1부터이고 뺀 뒤에 다시 쓴다. 오류:
    // TryInitialize 전이면 InvalidArgument, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<uint32> AddConnection() noexcept;

    // 소유하던 객체는 소유 연결이 없어진다. 없는 번호면 아무것도 하지 않는다. 그 뒤로는 이 연결의
    // 결말을 넣지 않는다(같은 번호를 다음 연결이 쓴다).
    ROCKS_NETREPLICATION_API void RemoveConnection(uint32 connection) noexcept;

    // 송신 패스를 연다: 순번을 올리고 바뀐 객체를 양자화한다. 오류: 순번이 다 찼으면
    // CapacityExceeded(세션을 새로 열어야 한다), NetStateCapture::Capture의 오류(그 앞의 객체는
    // 담겼고, 나머지는 다음 패스에 담는다).
    ROCKS_NETREPLICATION_API Result<void> BeginPass(uint32 serverTick, uint8 worldEpoch,
                                                    const NetValueContext& context) noexcept;

    // 이 연결에 보낼 레코드를 State frame 하나에 담는다. 자리가 모자라 남은 것이 있으면 참이다(다음
    // 패킷으로 다시 부른다). 장부가 차서 멈췄으면 다음 패킷도 마찬가지이므로 거짓이다. 보낼 것이
    // 없으면 frame을 만들지 않는다.
    ROCKS_NETREPLICATION_API bool WriteState(uint32 connection, NetPacketWriter& packet,
                                             const NetValueContext& context) noexcept;

    ROCKS_NETREPLICATION_API void OnPacketFate(uint32 connection,
                                               const NetPacketFate& fate) noexcept;

    uint32 Revision() const noexcept {
        return revision_;
    }

    // 등록된 루트의 수다.
    uint32 ObjectCount() const noexcept {
        return liveCount_;
    }

    // 파괴의 확인을 기다리느라 다시 쓰지 못하는 자리다.
    uint32 AwaitingReuse() const noexcept {
        return awaitingCount_;
    }

    ROCKS_NETREPLICATION_API NetRecordState RecordState(uint32 connection,
                                                        NetObjectId id) const noexcept;

    // 이 연결이 지금 상태를 모두 확인했는지다. 너무 커서 보내지 못한 객체가 있으면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsSettled(uint32 connection) const noexcept;

    const NetStateStore& Store() const noexcept {
        return store_;
    }

    const NetStateCapture& Capture() const noexcept {
        return capture_;
    }

    const NetSchemaTraffic& Traffic(uint32 schema) const noexcept {
        return traffic_[schema];
    }

private:
    enum class SlotState : uint8 {
        Free,
        Live,
        Dying, // 풀었지만 아직 아는 연결이 있다
    };

    struct Slot {
        explicit Slot(Allocator& allocator) noexcept : parts(allocator) {
        }

        // 루트가 앞이다.
        Array<NetObjectPart> parts;
        uint32 owner = 0;
        // None이 아닌 기록을 가진 연결의 수다.
        uint32 knownBy = 0;
        // 마지막으로 바뀐 패스다. 0이면 첫 패스를 기다린다.
        uint32 revision = 0;
        uint32 nextFree = 0;
        uint8 generation = 0;
        SlotState state = SlotState::Free;
        NetObjectFilter filter = NetObjectFilter::Always;
        bool required = false;
    };

    // 연결 하나의 객체 하나다. 객체가 없어져도 남아 회차를 이어 센다.
    struct Record {
        uint32 sent = 0;
        uint32 acked = 0;
        uint16 inFlight = 0;    // 지금 회차의, 결말을 모르는 레코드
        uint16 outstanding = 0; // 모든 회차의
        NetRecordState state = NetRecordState::None;
        uint8 epoch = 0;
        // outstanding이 마지막으로 0이던 뒤에 지나간 회차다.
        uint8 epochsUsed = 0;
        bool everSent : 1 = false;
        // 회차를 다 썼다. 옛 결말이 모두 올 때까지 아무것도 보내지 않는다.
        bool held : 1 = false;
        // 한 패킷에 들어가지 않아 보내지 못했다.
        bool oversize : 1 = false;
    };

    static_assert(sizeof(Record) == 16);

    static constexpr uint32 PageRecords = 256;

    struct Page {
        Record records[PageRecords]{};
    };

    // 한 패킷 안에서 이 순서로 싣는다.
    enum class Phase : uint8 {
        Destroy,
        Required,
        Rest,
    };

    static constexpr usize PhaseCount = 3;

    // 한 단계에서 보낼 것이 있는 객체다.
    struct PendingObjects {
        explicit PendingObjects(Allocator& allocator) noexcept : bits(allocator) {
        }

        Array<uint64> bits;
        // 지난번에 자리가 모자라 멈춘 객체다. 거기서 이어 싣는다.
        uint32 cursor = 0;
    };

    struct Connection {
        explicit Connection(Allocator& allocator) noexcept
            : pages(allocator), pending{PendingObjects(allocator), PendingObjects(allocator),
                                        PendingObjects(allocator)} {
        }

        Array<UniquePtr<Page>> pages;
        // Phase 순서다. 객체 하나는 많아야 한 곳에 있다.
        PendingObjects pending[PhaseCount];
        // 결말을 모르는 레코드의 수다.
        uint32 outstanding = 0;
        uint32 oversized = 0;
    };

    struct Written {
        uint32 index = 0;
        uint32 bits = 0;
        NetRecordState state = NetRecordState::None;
    };

    enum class WriteOutcome : uint8 {
        Written,
        Nothing,  // 이 연결에 보이는 변화가 없다
        NotReady, // 첫 상태가 아직 없다
        Full,
        Lost, // 등록을 풀지 않고 없어졌다
    };

    Connection* ConnectionOf(uint32 number) const noexcept;
    static Record& RecordOf(Connection& connection, uint32 index) noexcept;
    static const Record* FindRecord(const Connection& connection, uint32 index) noexcept;
    Result<void> TryCover(Connection& connection, uint32 slotCount) noexcept;
    Result<uint32> TakeSlot() noexcept;
    void ReleaseSlot(uint32 index) noexcept;

    bool InScope(const Slot& slot, uint32 connection) const noexcept;
    void Enter(uint32 connection, uint32 index) noexcept;
    void Leave(uint32 connection, uint32 index) noexcept;
    void ResetSent(uint32 connection, uint32 index) noexcept;
    void Forget(Connection& connection, uint32 index) noexcept;
    static void NextEpoch(Record& record) noexcept;
    bool CanSend(const Record& record, uint32 index) const noexcept;
    void Refresh(Connection& connection, uint32 index) noexcept;
    void SetPending(Connection& connection, uint32 index, bool on) noexcept;
    static void SetOversize(Connection& connection, Record& record, bool on) noexcept;

    bool WritePhase(uint32 number, Phase phase, NetPacketWriter& packet, bool roomy,
                    const NetValueContext& context) noexcept;
    WriteOutcome WriteRecord(uint32 number, const Record& record, uint32 index,
                             NetBitWriter& writer, const NetValueContext& context) noexcept;
    WriteOutcome WriteObject(uint32 number, const Record& record, const Slot& slot, bool create,
                             NetBitWriter& writer, const NetValueContext& context) noexcept;
    void CommitWritten(Connection& connection, const NetValueContext& context) noexcept;
    void DropLost(uint32 index) noexcept;

    const NetSchemaTable* table_;
    NetStateStore store_;
    NetStateCapture capture_;
    Array<Slot> slots_;
    // Registry 슬롯 번호로 찾는 자리다.
    Array<uint32> indexOf_;
    Array<UniquePtr<Connection>> connections_;
    Array<Written> written_;
    Array<uint32> lost_;
    Array<NetSchemaTraffic> traffic_;
    uint32 maxObjects_ = 0;
    uint32 indexBits_ = 0;
    uint32 revision_ = 0;
    uint32 serverTick_ = 0;
    uint32 liveCount_ = 0;
    uint32 awaitingCount_ = 0;
    // 빈 자리의 queue다. 오래 비어 있던 것이 앞이다.
    uint32 firstFree_ = 0;
    uint32 lastFree_ = 0;
    uint32 freeCount_ = 0;
    uint8 worldEpoch_ = 0;
    bool recordGuards_ = false;
};

} // namespace rocks::net
