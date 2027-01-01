#include <NetReplication/NetStateStore.h>

#include <NetBase/NetMemory.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>

namespace rocks::net {

namespace {

constexpr usize AlignState(usize bytes) noexcept {
    return (bytes + NetStateAlignment - 1) / NetStateAlignment * NetStateAlignment;
}

} // namespace

NetStateStore::NetStateStore(NetStoreSide side) noexcept
    : allocator_(&NetAllocator()), pools_(*allocator_), poolOf_(*allocator_), side_(side) {
}

NetStateStore::~NetStateStore() {
    for (uint32 index = 0; index < pools_.Size(); ++index) {
        if (pools_[index]) {
            FreePool(index);
        }
    }
}

bool NetStateStore::Contains(NetStateRef ref) const noexcept {
    if (ref.pool >= pools_.Size() || !pools_[ref.pool]) {
        return false;
    }

    const Pool& pool = *pools_[ref.pool];
    const uint32 chunk = ref.cell / ChunkObjects;
    return chunk < pool.chunks.Size() &&
           (reinterpret_cast<const ChunkHead*>(pool.chunks[chunk])->used >>
                (ref.cell % ChunkObjects) &
            1) != 0;
}

Result<uint32> NetStateStore::PoolFor(const SharedPtr<const NetTypeSchema>& schema) noexcept {
    if (const uint32* known = poolOf_.Find(schema.Get())) {
        return Result<uint32>::Success(*known);
    }

    uint32 index = 0;
    while (index < pools_.Size() && pools_[index]) {
        ++index;
    }

    if (index == pools_.Size()) {
        if (auto grown = pools_.TryResize(index + 1); !grown) {
            return Result<uint32>::Failure(grown.Error());
        }
    }

    auto made = UniquePtr<Pool>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<uint32>::Failure(made.Error());
    }

    Pool& pool = *made.Value();
    pool.type = schema;
    pool.fieldCount = static_cast<uint32>(schema->Schema().Fields().Size());
    pool.stateSize = AlignState(schema->Schema().StateSize());
    pool.dirtyWords = static_cast<uint32>((pool.fieldCount + NetFieldMask::WordBits - 1) /
                                          NetFieldMask::WordBits);
    pool.revisionOffset = sizeof(ChunkHead) + sizeof(uint64) * pool.dirtyWords * ChunkObjects;
    pool.unitCount = side_ == NetStoreSide::Sending ? schema->Schema().UnitCount() : 0;
    pool.unitOffset = pool.revisionOffset + sizeof(uint32) * pool.fieldCount * ChunkObjects;
    pool.stateOffset = AlignState(pool.unitOffset + sizeof(uint32) * pool.unitCount * ChunkObjects);
    pool.chunkBytes = pool.stateOffset + pool.stateSize * ChunkObjects;
    if (auto stored = poolOf_.InsertOrAssign(schema.Get(), index); !stored) {
        return Result<uint32>::Failure(stored.Error());
    }

    pools_[index] = Move(made.Value());
    return Result<uint32>::Success(index);
}

// 빈 칸이 있는 chunk의 번호다. 없으면 새로 만든다. 앞에서부터 채워 양자화가 읽는 메모리를 모은다.
Result<uint32> NetStateStore::OpenChunk(Pool& pool) noexcept {
    constexpr uint64 Full = NumericLimits<uint64>::Max();
    for (uint32 chunk = pool.firstOpen; chunk < pool.chunks.Size(); ++chunk) {
        if (reinterpret_cast<const ChunkHead*>(pool.chunks[chunk])->used != Full) {
            pool.firstOpen = chunk;
            return Result<uint32>::Success(chunk);
        }
    }

    const auto added = static_cast<uint32>(pool.chunks.Size());
    if (auto reserved = pool.chunks.TryEnsureCapacity(added + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    auto memory = allocator_->Allocate(pool.chunkBytes, alignof(ChunkHead));
    if (!memory) {
        return Result<uint32>::Failure(memory.Error());
    }

    new (memory.Value()) ChunkHead();
    if (!pool.chunks.TryPushBack(static_cast<uint8*>(memory.Value()))) {
        platform::Fatal("Reserved net state chunk push failed");
    }

    pool.firstOpen = added;
    return Result<uint32>::Success(added);
}

Result<NetStateRef> NetStateStore::Add(const SharedPtr<const NetTypeSchema>& schema,
                                       ObjectHandle object) noexcept {
    if (!schema) {
        return Result<NetStateRef>::Failure(ErrorCode::InvalidArgument);
    }

    auto index = PoolFor(schema);
    if (!index) {
        return Result<NetStateRef>::Failure(index.Error());
    }

    Pool& pool = *pools_[index.Value()];
    auto chunk = OpenChunk(pool);
    if (!chunk) {
        // 방금 만든 pool이면 놓는다. 남기면 빈 pool이 타입 lease를 쥔다.
        if (pool.chunks.IsEmpty()) {
            FreePool(index.Value());
        }

        return Result<NetStateRef>::Failure(chunk.Error());
    }

    auto& head = *reinterpret_cast<ChunkHead*>(pool.chunks[chunk.Value()]);
    const uint32 bit = platform::PlatformMath::CountTrailingZeros64(~head.used);
    head.used |= uint64{1} << bit;
    head.revisions[bit] = 0;
    head.creations[bit] = 0;
    head.objects[bit] = object;
    ++pool.live;
    ++count_;
    const NetStateRef ref{index.Value(), chunk.Value() * ChunkObjects + bit};
    for (uint64& word : DirtyWordsOf(ref)) {
        word = 0;
    }

    for (uint32& revision : RevisionsOf(ref)) {
        revision = 0;
    }

    for (uint32& revision : AllUnitsOf(ref)) {
        revision = 0;
    }

    if (pool.stateSize != 0) {
        schema->Schema().InitializeState(StateOf(ref));
    }

    return Result<NetStateRef>::Success(ref);
}

void NetStateStore::Remove(NetStateRef ref) noexcept {
    Pool& pool = PoolOf(ref);
    if (pool.stateSize != 0) {
        pool.type->Schema().ReleaseState(StateOf(ref));
    }

    // 자리의 값은 남는다. 다음 Add는 그것을 보지 않고 0으로 덮는다.
    pendingCreations_ -= Creation(ref) == NetRevisionPending ? 1 : 0;
    ChunkHead& head = HeadOf(ref);
    const uint64 bit = uint64{1} << (ref.cell % ChunkObjects);
    head.used &= ~bit;
    head.dirty &= ~bit;
    const uint32 chunk = ref.cell / ChunkObjects;
    if (chunk < pool.firstOpen) {
        pool.firstOpen = chunk;
    }

    --pool.live;
    --count_;
}

void NetStateStore::FreePool(uint32 index) noexcept {
    Pool& pool = *pools_[index];
    for (uint32 chunk = 0; chunk < pool.chunks.Size(); ++chunk) {
        uint64 rest = reinterpret_cast<const ChunkHead*>(pool.chunks[chunk])->used;
        while (rest != 0) {
            const uint32 bit = platform::PlatformMath::CountTrailingZeros64(rest);
            rest &= rest - 1;
            Remove(NetStateRef{index, chunk * ChunkObjects + bit});
        }

        if (!allocator_->Deallocate(pool.chunks[chunk])) {
            platform::Fatal("Net state chunk allocation ownership mismatch");
        }
    }

    (void)poolOf_.Erase(pool.type.Get());
    pools_[index].Reset();
}

usize NetStateStore::ReleaseEmptyPools() noexcept {
    usize released = 0;
    for (uint32 index = 0; index < pools_.Size(); ++index) {
        if (pools_[index] && pools_[index]->live == 0) {
            FreePool(index);
            ++released;
        }
    }

    return released;
}

void NetStateStore::SetUnitRevisions(NetStateRef ref, usize field, uint64 units,
                                     uint32 revision) noexcept {
    ROCKS_ASSERT(units != 0);
    uint32& newest = HeadOf(ref).revisions[ref.cell % ChunkObjects];
    ROCKS_ASSERT(revision >= newest);
    uint32& own = RevisionsOf(ref)[field];
    const bool isFirst = own == 0;
    const Span<uint32> unitRevisions = UnitsOf(ref, field);
    for (usize unit = 0; unit < unitRevisions.Size(); ++unit) {
        if (isFirst || (units >> unit & 1) != 0) {
            unitRevisions[unit] = revision;
        }
    }

    own = revision;
    newest = revision;
}

void NetStateStore::MarkDirty(NetStateRef ref, NetTypeSchema::FieldRange fields) noexcept {
    ROCKS_ASSERT(fields.first + fields.count <= PoolOf(ref).fieldCount);
    const Span<uint64> words = DirtyWordsOf(ref);
    for (uint32 field = fields.first; field < fields.first + fields.count; ++field) {
        words[field / NetFieldMask::WordBits] |= uint64{1} << (field % NetFieldMask::WordBits);
    }

    HeadOf(ref).dirty |= uint64{1} << (ref.cell % ChunkObjects);
}

void NetStateStore::MarkAllDirty(NetStateRef ref) noexcept {
    MarkDirty(ref, NetTypeSchema::FieldRange{.first = 0, .count = PoolOf(ref).fieldCount});
}

void NetStateStore::KeepDirty(NetStateRef ref, const NetFieldMask& remaining) noexcept {
    ChunkHead& head = HeadOf(ref);
    const Span<uint64> words = DirtyWordsOf(ref);
    for (usize word = 0; word < NetFieldMask::WordCount; ++word) {
        ROCKS_ASSERT(word < words.Size() || remaining.words[word] == 0);
        if (word < words.Size()) {
            words[word] = remaining.words[word];
        }
    }

    const uint64 bit = uint64{1} << (ref.cell % ChunkObjects);
    if (remaining.IsEmpty()) {
        head.dirty &= ~bit;
    } else {
        head.dirty |= bit;
    }
}

usize NetStateStore::CountOf(const NetTypeSchema& type) const noexcept {
    const uint32* pool = poolOf_.Find(&type);
    return pool != nullptr ? pools_[*pool]->live : 0;
}

usize NetStateStore::MemoryBytes() const noexcept {
    usize bytes = 0;
    for (const UniquePtr<Pool>& pool : pools_) {
        bytes += pool ? pool->chunks.Size() * pool->chunkBytes : 0;
    }

    return bytes;
}

usize NetStateStore::DirtyCount() const noexcept {
    usize dirty = 0;
    for (const UniquePtr<Pool>& pool : pools_) {
        if (!pool) {
            continue;
        }

        for (const uint8* chunk : pool->chunks) {
            dirty += platform::PlatformMath::PopCount64(
                reinterpret_cast<const ChunkHead*>(chunk)->dirty);
        }
    }

    return dirty;
}

} // namespace rocks::net
