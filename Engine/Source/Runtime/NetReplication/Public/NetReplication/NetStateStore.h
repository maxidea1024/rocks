#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {

// NetStateStore 안의 자리다. 그 객체를 뺄 때까지 바뀌지 않는다.
struct NetStateRef {
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    uint32 pool = None;
    uint32 cell = 0;

    bool IsValid() const noexcept {
        return pool != None;
    }

    friend constexpr bool operator==(const NetStateRef&, const NetStateRef&) noexcept = default;
};

// 순번을 아직 정하지 않았다(NetStateStore::Creation).
inline constexpr uint32 NetRevisionPending = NumericLimits<uint32>::Max();

// 저장소의 상태를 보내는지 받는지다. 받는 쪽은 단위의 순번을 쓰지 않으므로 두지 않는다.
enum class NetStoreSide : uint8 {
    Sending,
    Receiving
};

// 복제 객체의 양자화 상태를 게임 객체 밖에 모아 둔다(Docs/Design/GameNetworking 6.5·6.16절). 값만
// 알고 Registry는 모른다. 서버에서는 NetStateCapture가 채우고, 클라이언트에서는 받은 값이 들어온다.
//
// 순번은 송신 패스마다 오르는 수다. 필드의 순번은 그 값이 마지막으로 바뀐 패스이고, 0은 쿠킹된 값
// 그대로라는 뜻이다. 연결은 자기가 보낸 순번보다 큰 필드만 보내면 된다.
//
// 추가와 제거와 SetCreation은 한 스레드에서 한다. 그 밖의 때에는 여러 스레드가 함께 읽을 수 있고,
// 서로 다른 객체의 상태는 함께 쓸 수 있다(dirty는 제외 — chunk마다 한 스레드).
//
// 사용 예:
//   NetStateStore store;
//   auto ref = store.Add(schema, handle);
//   if (!ref) { return Result<void>::Failure(ref.Error()); }
//   schema->Schema().Read(field, reader, store.State(ref.Value()), audience, context);
//   store.SetFieldRevision(ref.Value(), field, revision);
//   ...
//   store.Remove(ref.Value());
class NetStateStore {
public:
    static constexpr uint32 ChunkObjects = 64;

    ROCKS_NETREPLICATION_API explicit NetStateStore(
        NetStoreSide side = NetStoreSide::Sending) noexcept;
    // 남은 상태의 블록을 돌려준다.
    ROCKS_NETREPLICATION_API ~NetStateStore();
    NetStateStore(const NetStateStore&) = delete;
    NetStateStore& operator=(const NetStateStore&) = delete;

    // 객체 하나의 자리를 만든다. 상태는 NetSchema::InitializeState의 값, 순번은 모두 0, dirty는
    // 없다. 저장소가 schema를 함께 쥔다. 오류: schema가 비면 InvalidArgument, OutOfMemory(저장소는
    // 그대로다).
    ROCKS_NETREPLICATION_API Result<NetStateRef> Add(const SharedPtr<const NetTypeSchema>& schema,
                                                     ObjectHandle object) noexcept;

    // 상태의 블록을 돌려주고 자리를 비운다. 비운 자리는 다음 Add가 다시 쓴다.
    ROCKS_NETREPLICATION_API void Remove(NetStateRef ref) noexcept;

    // 객체가 없는 pool과 그 메모리를 놓는다. schema가 타입 lease를 쥐므로 모듈을 내리기 전에
    // 부른다. 놓은 수를 돌려준다.
    ROCKS_NETREPLICATION_API usize ReleaseEmptyPools() noexcept;

    ROCKS_NETREPLICATION_API bool Contains(NetStateRef ref) const noexcept;

    usize Count() const noexcept {
        return count_;
    }

    // 이 schema로 든 객체의 수다.
    ROCKS_NETREPLICATION_API usize CountOf(const NetTypeSchema& type) const noexcept;

    const SharedPtr<const NetTypeSchema>& Type(NetStateRef ref) const noexcept {
        return PoolOf(ref).type;
    }

    ObjectHandle Object(NetStateRef ref) const noexcept {
        return HeadOf(ref).objects[ref.cell % ChunkObjects];
    }

    // 받는 쪽은 상태를 먼저 읽고 객체를 나중에 만든다.
    void SetObject(NetStateRef ref, ObjectHandle object) noexcept {
        HeadOf(ref).objects[ref.cell % ChunkObjects] = object;
    }

    Span<uint8> State(NetStateRef ref) noexcept {
        return StateOf(ref);
    }

    Span<const uint8> State(NetStateRef ref) const noexcept {
        return StateOf(ref);
    }

    // schema 필드마다의 순번이다.
    Span<const uint32> FieldRevisions(NetStateRef ref) const noexcept {
        return RevisionsOf(ref);
    }

    // NetDelta 필드의 단위마다의 순번이다. 그 단위가 마지막으로 바뀐 패스이고, 가장 큰 것이 필드의
    // 순번이다. 받는 쪽의 저장소와 단위가 없는 필드에서는 비었다.
    Span<const uint32> UnitRevisions(NetStateRef ref, usize field) const noexcept {
        return UnitsOf(ref, field);
    }

    // 필드 순번 가운데 가장 큰 것이다.
    uint32 Revision(NetStateRef ref) const noexcept {
        return HeadOf(ref).revisions[ref.cell % ChunkObjects];
    }

    // 이 객체가 생긴 패스의 순번이다. 레벨에 배치된 객체는 0, 아직 첫 패스를 지나지 않은 객체는
    // NetRevisionPending이다.
    uint32 Creation(NetStateRef ref) const noexcept {
        return HeadOf(ref).creations[ref.cell % ChunkObjects];
    }

    void SetCreation(NetStateRef ref, uint32 revision) noexcept {
        uint32& creation = HeadOf(ref).creations[ref.cell % ChunkObjects];
        pendingCreations_ += revision == NetRevisionPending ? 1 : 0;
        pendingCreations_ -= creation == NetRevisionPending ? 1 : 0;
        creation = revision;
    }

    // Creation이 NetRevisionPending인 객체의 수다.
    usize PendingCreations() const noexcept {
        return pendingCreations_;
    }

    // revision은 지금까지의 순번보다 작지 않아야 한다. NetDelta 필드면 모든 단위의 순번도 적는다.
    void SetFieldRevision(NetStateRef ref, usize field, uint32 revision) noexcept {
        SetUnitRevisions(ref, field, NetAllUnits, revision);
    }

    // units에 든 단위만 바뀌었을 때다. 필드의 순번이 0이었으면 모든 단위를 적는다: 쿠킹된 값을 가진
    // 상대의 상태는 그 값이 아니라 schema의 처음 값에서 시작한다.
    ROCKS_NETREPLICATION_API void SetUnitRevisions(NetStateRef ref, usize field, uint64 units,
                                                   uint32 revision) noexcept;

    // 다시 양자화할 필드다. 필드가 없는 schema의 객체도 dirty일 수 있다(생성을 알려야 한다).
    NetFieldMask DirtyFields(NetStateRef ref) const noexcept {
        NetFieldMask fields;
        const Span<const uint64> words = DirtyWordsOf(ref);
        for (usize word = 0; word < words.Size(); ++word) {
            fields.words[word] = words[word];
        }

        return fields;
    }

    bool IsDirty(NetStateRef ref) const noexcept {
        return (HeadOf(ref).dirty >> (ref.cell % ChunkObjects) & 1) != 0;
    }

    ROCKS_NETREPLICATION_API void MarkDirty(NetStateRef ref,
                                            NetTypeSchema::FieldRange fields) noexcept;
    ROCKS_NETREPLICATION_API void MarkAllDirty(NetStateRef ref) noexcept;

    // remaining에 든 필드만 dirty로 남긴다. 비었으면 객체의 dirty도 끈다.
    ROCKS_NETREPLICATION_API void KeepDirty(NetStateRef ref,
                                            const NetFieldMask& remaining) noexcept;

    ROCKS_NETREPLICATION_API usize DirtyCount() const noexcept;

    // 상태를 담은 chunk가 쓰는 byte 수다.
    ROCKS_NETREPLICATION_API usize MemoryBytes() const noexcept;

    // dirty 객체마다 visit(NetStateRef)를 부른다. 참을 돌려주면 이어 가고 거짓이면 멈춘다. 순서는
    // 자리 순서라 같은 등록 순서면 언제나 같다. 안에서 그 객체의 dirty를 바꿔도 되지만 추가·제거는
    // 하지 않는다.
    template <class Visitor>
    void VisitDirty(Visitor&& visit) noexcept {
        for (uint32 pool = 0; pool < pools_.Size(); ++pool) {
            if (!pools_[pool]) {
                continue;
            }

            const Array<uint8*>& chunks = pools_[pool]->chunks;
            for (uint32 chunk = 0; chunk < chunks.Size(); ++chunk) {
                uint64 rest = reinterpret_cast<const ChunkHead*>(chunks[chunk])->dirty;
                while (rest != 0) {
                    const uint32 bit = platform::PlatformMath::CountTrailingZeros64(rest);
                    rest &= rest - 1;
                    if (!visit(NetStateRef{pool, chunk * ChunkObjects + bit})) {
                        return;
                    }
                }
            }
        }
    }

private:
    // chunk의 앞부분이다. 뒤에 객체마다의 dirty 필드(필드 64개마다 word 하나), 필드 순번, 단위
    // 순번, 상태가 차례로 이어진다.
    struct ChunkHead {
        uint64 used = 0;
        uint64 dirty = 0;
        uint32 revisions[ChunkObjects]{};
        uint32 creations[ChunkObjects]{};
        ObjectHandle objects[ChunkObjects]{};
    };

    struct Pool {
        explicit Pool(Allocator& allocator) noexcept : chunks(allocator) {
        }

        SharedPtr<const NetTypeSchema> type;
        Array<uint8*> chunks;
        uint32 live = 0;
        uint32 fieldCount = 0;
        uint32 dirtyWords = 0;
        uint32 unitCount = 0;
        // 이 번호 앞의 chunk는 모두 찼다.
        uint32 firstOpen = 0;
        usize stateSize = 0;
        usize revisionOffset = 0;
        usize unitOffset = 0;
        usize stateOffset = 0;
        usize chunkBytes = 0;
    };

    struct TypeAddressHash {
        uint64 operator()(const NetTypeSchema* type) const noexcept {
            return MixHash(reinterpret_cast<uptr>(type));
        }
    };

    Pool& PoolOf(NetStateRef ref) const noexcept {
        ROCKS_ASSERT(Contains(ref));
        return *pools_[ref.pool];
    }

    ChunkHead& HeadOf(NetStateRef ref) const noexcept {
        return *reinterpret_cast<ChunkHead*>(PoolOf(ref).chunks[ref.cell / ChunkObjects]);
    }

    Span<uint64> DirtyWordsOf(NetStateRef ref) const noexcept {
        const Pool& pool = PoolOf(ref);
        auto* first =
            reinterpret_cast<uint64*>(pool.chunks[ref.cell / ChunkObjects] + sizeof(ChunkHead));
        return Span<uint64>(first + usize{ref.cell % ChunkObjects} * pool.dirtyWords,
                            pool.dirtyWords);
    }

    Span<uint32> RevisionsOf(NetStateRef ref) const noexcept {
        const Pool& pool = PoolOf(ref);
        auto* first =
            reinterpret_cast<uint32*>(pool.chunks[ref.cell / ChunkObjects] + pool.revisionOffset);
        return Span<uint32>(first + usize{ref.cell % ChunkObjects} * pool.fieldCount,
                            pool.fieldCount);
    }

    // 객체 하나의 모든 단위다.
    Span<uint32> AllUnitsOf(NetStateRef ref) const noexcept {
        const Pool& pool = PoolOf(ref);
        auto* first =
            reinterpret_cast<uint32*>(pool.chunks[ref.cell / ChunkObjects] + pool.unitOffset);
        return Span<uint32>(first + usize{ref.cell % ChunkObjects} * pool.unitCount,
                            pool.unitCount);
    }

    Span<uint32> UnitsOf(NetStateRef ref, usize field) const noexcept {
        const Pool& pool = PoolOf(ref);
        if (pool.unitCount == 0) {
            return {};
        }

        const NetSchemaField& schema = pool.type->Schema().Fields()[field];
        return AllUnitsOf(ref).Slice(schema.firstUnit, schema.unitCount);
    }

    Span<uint8> StateOf(NetStateRef ref) const noexcept {
        const Pool& pool = PoolOf(ref);
        return Span<uint8>(pool.chunks[ref.cell / ChunkObjects] + pool.stateOffset +
                               (ref.cell % ChunkObjects) * pool.stateSize,
                           pool.stateSize);
    }

    Result<uint32> PoolFor(const SharedPtr<const NetTypeSchema>& schema) noexcept;
    Result<uint32> OpenChunk(Pool& pool) noexcept;
    void FreePool(uint32 index) noexcept;

    Allocator* allocator_;
    // 놓은 자리는 비어 있고 다음 schema가 다시 쓴다.
    Array<UniquePtr<Pool>> pools_;
    HashMap<const NetTypeSchema*, uint32, TypeAddressHash> poolOf_;
    usize count_ = 0;
    usize pendingCreations_ = 0;
    NetStoreSide side_;
};

} // namespace rocks::net
