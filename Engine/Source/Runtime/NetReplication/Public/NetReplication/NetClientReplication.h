#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/NetBitReader.h>
#include <NetReplication/NetObjectId.h>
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
};

// 받는 쪽에서 복제 객체를 만들고 없앤다(Docs/Design/GameNetworking 6.17절). 게임에서는 World가,
// 시험에서는 Registry가 한다. 부르는 동안 NetClientReplication을 다시 부르지 않는다.
class NetObjectHost {
public:
    // 객체를 만들어 루트를 앞에, 기본 subobject를 권한 쪽 등록과 같은 순서로 parts에 채운다.
    // parts의 크기는 상대가 알린 수이고 같은 수를 채워야 한다. 아직 시작하지 않는다. 처음 상태를 쓴
    // 뒤 FinishSpawn이 온다. 실패하면 만든 것을 되돌린다. OutOfMemory면 다음 수신 단계에 다시
    // 부르고, 다른 오류면 그 객체를 다시 시도하지 않는다.
    virtual Result<void> Spawn(const NetSpawnRequest& request,
                               Span<ObjectHandle> parts) noexcept = 0;

    // 처음 상태를 다 썼다. 같은 frame에 온 다른 객체도 모두 만들어져 있다.
    virtual void FinishSpawn(NetObjectId id, ObjectHandle root) noexcept = 0;

    // FinishSpawn이 오지 않은 객체에도 올 수 있다. 게임이 이미 없앤 객체일 수도 있다.
    virtual void Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept = 0;

protected:
    ~NetObjectHost() = default;
};

struct NetClientReplicationDesc {
    // 보내는 쪽의 recordGuards와 같아야 한다.
    bool recordGuards = false;
    // 이보다 큰 객체 번호는 위반이다. 상대가 보낸 번호로 이쪽 메모리를 끝없이 잡지 못하게 한다.
    // 보내는 쪽의 maxObjects 이상이어야 한다.
    uint32 maxObjects = 1'048'576;
};

// 받는 쪽의 복제다(Docs/Design/GameNetworking 7.11절). State frame을 읽어 상태를 저장소에 쓰고,
// frame이 끝나면 객체에 옮긴다. 상대가 보낸 bit는 모두 믿지 않는다.
//
// Registry의 소유 스레드에서만 쓴다. registry·host·table은 이것보다 오래 살아야 한다.
//
// 사용 예:
//   NetClientReplication replication(registry, access, host, table, {});
//   // NetConnectionClient::OnFrame
//   if (auto read = replication.ReadState(reader, context); !read) {
//       return read.Error() == ErrorCode::OutOfMemory ? NetFrameOutcome::Retry
//                                                     : NetFrameOutcome::Rejected;
//   }
//   ...
//   // 패킷이 없던 수신 단계에도
//   replication.ApplyPending(context);
class NetClientReplication {
public:
    ROCKS_NETREPLICATION_API NetClientReplication(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  NetObjectHost& host, const NetSchemaTable& table,
                                                  const NetClientReplicationDesc& desc) noexcept;
    // 객체는 남긴다. 없애려면 먼저 Clear를 부른다.
    ROCKS_NETREPLICATION_API ~NetClientReplication();
    NetClientReplication(const NetClientReplication&) = delete;
    NetClientReplication& operator=(const NetClientReplication&) = delete;

    // frame의 내용 하나를 읽고 객체에 쓴다. 실패해도 그 앞의 레코드는 적용한다(상대는 이 패킷을
    // 손실로 보고 다시 보낸다). 실패한 패킷은 반드시 ACK하지 않는다. ACK하면 상대가 받은 것으로
    // 알아 그 객체가 영구히 어긋난다. 오류: 틀린 내용이면 CorruptData, OutOfMemory(상대의 잘못이
    // 아니다). 다른 월드의 frame은 건너뛰고 성공이다.
    ROCKS_NETREPLICATION_API Result<void> ReadState(NetBitReader& reader,
                                                    const NetValueContext& context) noexcept;

    // 메모리가 없어 만들지 못한 객체와 쓰지 못한 값을 다시 시도한다. 남은 객체의 수를 돌려준다.
    ROCKS_NETREPLICATION_API usize ApplyPending(const NetValueContext& context) noexcept;

    // 받은 객체를 모두 없애고 처음으로 돌아간다(월드 전환, 재접속).
    ROCKS_NETREPLICATION_API void Clear() noexcept;

    // 지금 월드의 번호다. 하위 4 bit만 비교한다.
    void SetWorldEpoch(uint8 epoch) noexcept {
        worldEpoch_ = epoch;
    }

    // 이 번호의 루트다. 없거나 만들지 못했으면 null이다.
    ROCKS_NETREPLICATION_API ObjectHandle Find(NetObjectId id) const noexcept;

    // 이 번호의 상태다. part 0이 루트다. 없으면 IsValid()가 거짓이다.
    ROCKS_NETREPLICATION_API NetStateRef StateOf(NetObjectId id, usize part = 0) const noexcept;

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
    struct Slot {
        Slot() noexcept;

        Array<NetStateRef> parts; // 비었으면 없는 객체다
        uint8 generation = 0;
        bool owned = false;
        bool queued = false;
        bool spawned = false;
        bool finished = false;
        // 만들지 못했다. 레코드는 상태에만 쌓는다.
        bool discarded = false;
    };

    static constexpr uint32 PageSlots = 256;

    struct Page {
        Slot slots[PageSlots];
    };

    const Slot* FindSlot(uint32 index) const noexcept;
    Slot* FindSlot(uint32 index) noexcept;
    Result<Slot*> TrySlot(uint32 index) noexcept;
    Result<void> ReadRecords(NetBitReader& reader, uint32 indexBits,
                             const NetValueContext& context) noexcept;
    Result<void> ReadCreate(NetBitReader& reader, uint32 index,
                            const NetValueContext& context) noexcept;
    Result<void> ReadUpdate(NetBitReader& reader, uint32 index,
                            const NetValueContext& context) noexcept;
    Result<void> ReadFields(NetBitReader& reader, NetStateRef ref,
                            const NetValueContext& context) noexcept;
    void ReadDestroy(uint32 index, NetDestroyReason reason,
                     const NetValueContext& context) noexcept;
    void Remove(uint32 index, Slot& slot, NetDestroyReason reason) noexcept;
    void RemoveParts(Slot& slot) noexcept;
    void SpawnObject(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    void ApplyObject(uint32 index, Slot& slot, const NetValueContext& context) noexcept;
    bool IsDirty(const Slot& slot) const noexcept;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetObjectHost* host_;
    const NetSchemaTable* table_;
    NetStateStore store_;
    Array<UniquePtr<Page>> pages_;
    // 객체에 옮길 것이 있는 자리다. 실린 순서다.
    Array<uint32> queue_;
    uint32 liveCount_ = 0;
    uint32 lastRevision_ = 0;
    uint32 lastServerTick_ = 0;
    uint32 maxObjects_;
    uint32 indexBits_ = 0; // 첫 frame에서 정해진다
    uint8 worldEpoch_ = 0;
    bool recordGuards_ = false;
};

} // namespace rocks::net
