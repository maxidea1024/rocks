#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/NetBitReader.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetReferenceIndex.h>
#include <NetReplication/NetRole.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetStateStore.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

namespace rocks::net {

enum class NetDestroyReason : uint8 {
    Destroyed,  // 권한 쪽에서 없어졌다
    OutOfScope, // 이 연결의 범위에서 나갔다
    Reset,      // 받는 쪽이 모두 비웠다
};

struct NetSpawnRequest {
    NetObjectId id{};
    TypeId type{};
    // 이 연결이 소유한다.
    bool owned = false;
    // Controlling이나 Observing이다.
    NetRole role = NetRole::Observing;
};

// 받는 쪽에서 복제 객체를 만들고 없앤다(Docs/Design/GameNetworking 6.17절). 게임에서는 World가,
// 시험에서는 Registry가 한다. 부르는 동안 NetClientReplication의 바꾸는 함수를 부르지 않는다. 읽는
// 함수는 불러도 된다.
//
// 저장 중이어서 고정된 객체(ObjectRegistry::PinForEncode)에도 온다. 돌려줄 오류가 없는 함수에서 그
// 때문에 바로 할 수 없는 일은 구현이 미뤘다가 스스로 끝낸다.
class NetObjectHost {
public:
    // 객체를 만들어 루트를 앞에, 기본 subobject를 권한 쪽 등록과 같은 순서로 parts에 채운다.
    // parts의 크기는 상대가 알린 수이고 같은 수를 채워야 한다. 아직 시작하지 않는다. 처음 상태를 쓴
    // 뒤 FinishSpawn이 온다. 실패하면 만든 것을 되돌린다. OutOfMemory나 Busy면 나중에
    // 다시 부르고(대개 다음 수신 단계), 다른 오류면 그 객체를 다시 시도하지 않는다.
    virtual Result<void> Spawn(const NetSpawnRequest& request,
                               Span<ObjectHandle> parts) noexcept = 0;

    // 처음 상태를 다 썼다. 같은 frame에 온 다른 객체도 모두 만들어져 있다. 곧바로 Detach가 올
    // 객체면 그렇지 않을 수 있다(번호가 다시 쓰이거나 Clear를 불러 서둘러 끝낼 때).
    virtual void FinishSpawn(NetObjectId id, ObjectHandle root) noexcept = 0;

    // FinishSpawn이 오지 않은 객체에도 올 수 있다. 게임이 이미 없앤 객체일 수도 있다. subobject도
    // 함께 없앤다.
    virtual void Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept = 0;

    // 권한 쪽이 실행 중에 더한 subobject를 만든다. 루트의 FinishSpawn 앞에 올 수도 있다. 오류의
    // 뜻은 Spawn과 같다.
    virtual Result<ObjectHandle> SpawnSubobject(NetObjectId id, ObjectHandle root,
                                                TypeId type) noexcept = 0;

    // SpawnSubobject로 만든 것에 처음 상태를 다 썼다. 루트의 FinishSpawn 뒤에 온다.
    virtual void FinishSubobject(NetObjectId id, ObjectHandle root,
                                 ObjectHandle object) noexcept = 0;

    // 권한 쪽이 subobject를 뺐다. 기본 subobject일 수도 있다.
    virtual void DestroySubobject(NetObjectId id, ObjectHandle root,
                                  ObjectHandle object) noexcept = 0;

    // 이제 이 객체의 상태가 오지 않는다. 객체는 남기고 이쪽이 관리한다(UE TornOff).
    virtual void Detach(NetObjectId id, ObjectHandle root) noexcept = 0;

    // 소유나 조종이 바뀌었다. 같은 frame의 값을 다 쓴 뒤에 온다. 처음 값은 Spawn에 있다.
    virtual void OnRoleChanged(NetObjectId id, ObjectHandle root, NetRole role,
                               bool owned) noexcept = 0;

protected:
    ~NetObjectHost() = default;
};

class NetClientReferences;
class NetSumReferences;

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
    // 이 월드의 번호다. 하위 4 bit만 본다. 다른 월드의 frame과 메시지는 건너뛴다.
    uint8 worldEpoch = 0;
};

// 받는 쪽의 복제다(Docs/Design/GameNetworking 7.11절). State frame을 읽어 상태를 저장소에 쓰고,
// frame이 끝나면 객체에 옮긴다. 상대가 보낸 bit는 모두 믿지 않는다.
//
// Registry의 소유 스레드에서만 쓴다. registry·host·table은 이것보다 오래 살아야 한다. World마다
// 하나를 만든다. 받은 이름은 Registry의 이름 표에 넣는다. 넘겨받는 context의 references는 보지
// 않는다. host의 함수와 필드 통지를 받은 코드에서 이 클래스의 바꾸는 함수를 부르거나 이것을 없애면
// Fatal이다.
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
//   replication.ApplyPending(context);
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

    // frame의 내용 하나를 읽고 객체에 쓴다. 실패해도 그 앞의 레코드는 적용한다(상대는 이 패킷을
    // 손실로 보고 다시 보낸다). 실패한 패킷은 반드시 ACK하지 않는다. ACK하면 상대가 받은 것으로
    // 알아 그 객체가 영구히 어긋난다. 오류: 틀린 내용이면 CorruptData, OutOfMemory(상대의 잘못이
    // 아니다), Registry에 이름 표가 없는데 이름이 오면 Unsupported, 이름 표가 찼거나 상대가 새
    // 이름을 maxNewNames보다 많이 보냈으면 CapacityExceeded. OutOfMemory만 다시 해 볼 만하고
    // 나머지는 연결을 닫아야 한다. 다른 월드의 frame은 건너뛰고 성공이다.
    ROCKS_NETREPLICATION_API Result<void> ReadState(NetBitReader& reader,
                                                    const NetValueContext& context) noexcept;

    // NetLargeRecordMessageKind 메시지 하나를 읽고 객체에 쓴다. message는 종류까지다. 오류와 다른
    // 월드의 처리는 ReadState와 같다. OutOfMemory면 같은 메시지를 다음에 다시 넣는다.
    ROCKS_NETREPLICATION_API Result<void> ReadMessage(Span<const uint8> message,
                                                      const NetValueContext& context) noexcept;

    // 메모리가 없거나 Registry가 바빠 만들지 못한 객체와 쓰지 못한 값을 다시 시도한다. 남은 객체의
    // 수를 돌려준다. 받은 것이 없어도 수신 단계마다 한 번 부른다. 이 횟수로 재어, 오래 풀리지 않는
    // 객체를 로그로 알린다.
    ROCKS_NETREPLICATION_API usize ApplyPending(const NetValueContext& context) noexcept;

    // 받은 객체를 모두 없애고 처음으로 돌아간다(재접속). 월드를 바꿀 때에는 새로 만든다. 권한 쪽이
    // 남기라고 했지만 아직 놓지 못한 객체는 없애지 않고, 한 번 더 써 본 뒤 놓는다. 다 쓰지 못했으면
    // 오류를 남기고 net.repl.detached_unfinished에 더한다.
    ROCKS_NETREPLICATION_API void Clear(const NetValueContext& context) noexcept;

    // 이 번호의 루트다. 없거나 만들지 못했거나 이미 놓았으면(NetObjectHost::Detach) null이다.
    ROCKS_NETREPLICATION_API ObjectHandle Find(NetObjectId id) const noexcept;

    // 참조가 가리키는 루트나 부분이다. 없거나 만들지 못했으면 null이다. 놓은 객체도 권한 쪽이 그
    // 번호를 다시 쓸 때까지 돌려준다. 그사이 게임이 없앤 객체일 수 있다.
    ROCKS_NETREPLICATION_API ObjectHandle Find(const NetObjectReference& reference) const noexcept;

    // 이 프로세스에서 맡은 역할이다. 없는 객체면 None이다.
    ROCKS_NETREPLICATION_API NetRole RoleOf(NetObjectId id) const noexcept;

    // 이 연결이 소유하는지다. 없는 객체면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsOwned(NetObjectId id) const noexcept;

    // 루트를 포함한 부분의 수다. 빠진 기본 subobject의 자리도 센다. 없는 객체면 0이다.
    ROCKS_NETREPLICATION_API usize PartCount(NetObjectId id) const noexcept;

    // 상태의 합이 서버와 달랐던 객체를 하나 꺼낸다. 없으면 null이다. 서버에
    // NetServerReplication::Resend를 부탁하면 다음 전체 상태에서 다른 필드를 로그로 남긴다.
    // 그때까지 같은 객체를 다시 알리지 않는다.
    ROCKS_NETREPLICATION_API NetObjectId TakeMismatch() noexcept;

    // 이 번호의 상태다. part 0이 루트이고 순서는 NetServerReplication::Parts와 같다. 없거나 빠진
    // 자리면 IsValid()가 거짓이다.
    ROCKS_NETREPLICATION_API NetStateRef StateOf(NetObjectId id, usize part = 0) const noexcept;

    // 받은 참조 가운데 대상이 아직 이쪽에 없어 null로 둔 것의 수다.
    usize UnresolvedReferences() const noexcept {
        return uses_.MissingCount();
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

    const NetStateStore& Store() const noexcept {
        return store_;
    }

private:
    struct Part {
        NetStateRef ref{}; // 빠진 기본 subobject면 비어 있다
        uint32 serial = 0; // 실행 중에 더한 것의 번호. 기본은 0
        // 처음 상태를 다 받았다. 그 전에는 만들지 않는다.
        bool received = false;
        bool made = false; // host가 만든 객체가 있다
        bool finished = false;
        // 만들지 못했다. 값은 상태에만 쌓는다.
        bool discarded = false;
        // 놓은 객체다(Slot::kept). 상태는 이미 버렸다.
        ObjectHandle kept{};
    };

    // 처음 상태까지 받았지만 아직 만들지 못한 부분이다.
    static bool IsUnmade(const Part& part) noexcept {
        return part.received && !part.made && !part.discarded;
    }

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
        // host에 마지막으로 알린 값이다.
        bool toldOwned = false;
        bool toldControlling = false;
        bool queued = false;
        bool spawned = false;
        bool finished = false;
        // 만들지 못했다. 레코드는 상태에만 쌓는다.
        bool discarded = false;
        // 합이 달랐고 전체 상태를 기다린다.
        bool mismatched = false;
        // 복제가 끝났다. 남은 값을 다 쓰면 객체를 놓는다.
        bool detaching = false;
        // host에 놓았고 상태가 없다. 이 번호를 가리키는 참조를 풀 때에만 본다. 나머지는 없는
        // 객체로 다룬다(FindSlot).
        bool kept = false;
        // 만들거나 쓰지 못하고 이어서 미룬 수신 단계의 수다.
        uint16 waits = 0;
    };

    // 바꾸는 함수가 도는 동안 쥔다. 겹치면 Fatal이다.
    class Working {
    public:
        explicit Working(NetClientReplication& owner) noexcept;
        ~Working() {
            owner_.working_ = false;
        }

        Working(const Working&) = delete;
        Working& operator=(const Working&) = delete;

    private:
        NetClientReplication& owner_;
    };

    // 레코드에 실린 구성이다(NetStateWire.h의 structure).
    struct Structure;

    static constexpr uint32 PageSlots = 256;

    struct Page {
        Slot slots[PageSlots];
    };

    static uint32 PartNumber(const Slot& slot, usize part) noexcept;
    NetValueContext WithReferences(const NetValueContext& context) const noexcept;
    // 빈 자리와 놓은 객체의 자리도 준다. 잡지 않은 자리면 null이다.
    const Slot* SlotAt(uint32 index) const noexcept;
    // 복제 중인 객체가 없으면 null이다.
    const Slot* FindSlot(uint32 index) const noexcept;
    Slot* FindSlot(uint32 index) noexcept;
    Result<Slot*> TrySlot(uint32 index) noexcept;
    // 처음 읽을 때 참조 변환을 만든다.
    Result<void> TryPrepare() noexcept;
    // 다른 월드의 것이면 거짓이다. 순번이 oldest보다 앞서면 틀린 것이다.
    Result<bool> OpenState(NetBitReader& reader, uint32 oldest,
                           const NetValueContext& context) noexcept;
    Result<void> ReadRecords(NetBitReader& reader, const NetValueContext& context) noexcept;
    Result<void> ReadObject(NetBitReader& reader, uint32 index, bool create,
                            const NetValueContext& context) noexcept;
    Result<void> ReadCreate(NetBitReader& reader, uint32 index,
                            const NetValueContext& context) noexcept;
    Result<void> ReadUpdate(NetBitReader& reader, uint32 index,
                            const NetValueContext& context) noexcept;
    Result<void> ReadStructure(NetBitReader& reader, uint32 baseParts,
                               Structure& structure) const noexcept;
    Result<void> ApplyStructure(NetBitReader& reader, uint32 index, Slot& slot,
                                const Structure& structure) noexcept;
    Result<void> ReadFields(NetBitReader& reader, uint32 index, Slot& slot, NetStateRef ref,
                            bool whole, const NetValueContext& context) noexcept;
    Result<void> ReadSums(NetBitReader& reader, uint32 index, Slot& slot, uint32 from,
                          const NetValueContext& context) noexcept;
    Result<void> ReadDestroy(NetBitReader& reader, uint32 index,
                             const NetValueContext& context) noexcept;
    void Remove(uint32 index, Slot& slot, NetDestroyReason reason) noexcept;
    void Drop(uint32 index, Slot& slot) noexcept;
    void RemovePart(uint32 index, const Slot& slot, const Part& part, uint32 number) noexcept;
    void DropState(NetStateRef ref) noexcept;
    void ResetSlot(uint32 index, Slot& slot) noexcept;
    void Dequeue(uint32 index, Slot& slot) noexcept;
    void Enqueue(uint32 index, Slot& slot) noexcept;
    // 이 대상을 가리키는 필드를 객체에 다시 쓰게 한다.
    void RewriteUsers(const NetObjectReference& target) noexcept;
    void SpawnObject(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    void SpawnParts(uint32 index, Slot& slot) noexcept;
    // 필드 하나를 객체에 쓰고 그것이 가리키는 대상을 적는다.
    Result<void> WriteField(uint32 index, NetStateRef ref, usize field, Object& object,
                            NetValueContext& context) noexcept;
    // host가 만든 것을 이 상태의 객체로 써도 되는지다.
    Result<void> CheckMade(NetStateRef ref, ObjectHandle object) const noexcept;
    void ApplyObject(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    void FinishObject(uint32 index, Slot& slot) noexcept;
    void Release(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    void ReleaseDetaching(uint32 forced, const NetValueContext& context) noexcept;
    // forced 자리(또는 모든 자리)의 떼어 내기를 지금 끝낸다.
    void FinishDetaching(uint32 forced, const NetValueContext& context) noexcept;
    // 대기열의 객체와 부분을 만든다.
    void SpawnQueued(bool detachingOnly, const NetValueContext& context) noexcept;
    usize ApplyQueued(const NetValueContext& context) noexcept;
    void NoteWaits() noexcept;
    void NoteMismatch(uint32 index, Slot& slot) noexcept;
    bool IsWaiting(const Slot& slot) const noexcept;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetObjectHost* host_;
    const NetSchemaTable* table_;
    NetStateStore store_;
    NetReferenceIndex uses_;
    // 지금 쓰는 필드의 대상이다.
    Array<NetReferenceTarget> targets_;
    UniquePtr<NetClientReferences> references_;
    UniquePtr<NetSumReferences> sumReferences_;
    Array<UniquePtr<Page>> pages_;
    // 객체에 옮길 것이 있는 자리다. 실린 순서이고 겹치지 않는다(Slot::queued). 용량은 언제나 살아
    // 있는 객체 수 이상이라, 필드를 다시 쓰게 하는 일은 실패하지 않는다.
    Array<uint32> queue_;
    // 합이 달랐던 객체다.
    Array<NetObjectId> mismatches_;
    Array<uint8> sumScratch_;
    uint32 liveCount_ = 0;
    uint32 lastRevision_ = 0;
    // 지금 읽는 레코드의 순번이다. 메시지는 lastRevision_보다 앞설 수 있다.
    uint32 readRevision_ = 0;
    uint32 lastServerTick_ = 0;
    uint32 maxObjects_;
    uint32 maxNewNames_;
    uint32 indexBits_ = 0; // 첫 frame에서 정해진다
    uint8 worldEpoch_ = 0;
    bool recordGuards_ = false;
    bool checksum_ = false;
    // 불일치 목록이 찼다고 이미 알렸다.
    bool mismatchesFull_ = false;
    bool working_ = false;
};

} // namespace rocks::net
