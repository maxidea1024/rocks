#include "NetScalarCell.h"
#include "NetValueOps.h"

#include <NetReplication/NetReplicationStats.h>
#include <Platform/Fatal.h>

namespace rocks::net {

using scalar_cell::Load;
using scalar_cell::Store;

namespace {

constexpr usize HistoryCell = offsetof(NetKeyedCell, history);
static_assert(offsetof(NetKeyedCell, entries) == 0, "entries share the layout of Map and Set");

constexpr usize AlignBytes(usize value, usize alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

// 원소 단위 컨테이너의 블록을 보통 Map·Set으로 읽고 쓰기 위한 노드다. 자식과 칸 배치가 같다.
NetValueNode EntriesNode(const NetValueNode& node) noexcept {
    NetValueNode entries = node;
    entries.form = node.form == NetValueForm::KeyedMap ? NetValueForm::Map : NetValueForm::Set;
    return entries;
}

constexpr uint32 KeyAlignment(const NetValueNode& key) noexcept {
    return key.stateAlignment > alignof(uint32) ? key.stateAlignment : uint32{alignof(uint32)};
}

// 지운 키의 목록을 Set으로 읽고 쓰기 위한 노드다.
NetValueNode RemovedNode(const NetValueNode& node, const NetValueNode& key) noexcept {
    NetValueNode removed = node;
    removed.form = NetValueForm::Set;
    removed.childCount = 1;
    removed.entrySize = static_cast<uint32>(AlignBytes(key.stateSize, key.stateAlignment));
    removed.maxCount = NetTombstoneLimit(node.maxCount);
    return removed;
}

// 이력 블록의 배치다: 바닥 순번, 원소 수, 원소마다의 변경 순번(원소 블록과 같은 순서), 묘비(키 순).
// 묘비는 키의 칸과 지운 순번이다. 블록의 count가 묘비 수다. 이력이 없으면 모든 순번이 0이고 지운
// 것이 없다.
class HistoryView {
public:
    static constexpr usize HeaderBytes = 2 * sizeof(uint32);

    HistoryView(NetStateBlock* block, const NetValueNode& key) noexcept
        : data_(block != nullptr ? block->Data() : nullptr),
          tombstoneCount_(block != nullptr ? block->count : 0),
          revisionOffset_(AlignBytes(key.stateSize, alignof(uint32))), stride_(Stride(key)),
          tombstones_(block != nullptr ? TombstoneOffset(Load<uint32>(data_ + sizeof(uint32)))
                                       : usize{0}) {
    }

    static usize Stride(const NetValueNode& key) noexcept {
        return AlignBytes(AlignBytes(key.stateSize, alignof(uint32)) + sizeof(uint32),
                          KeyAlignment(key));
    }

    static usize BytesFor(const NetValueNode& key, uint32 entries, usize tombstones) noexcept {
        return TombstoneOffset(entries) + tombstones * Stride(key);
    }

    uint32 Floor() const noexcept {
        return data_ != nullptr ? Load<uint32>(data_) : 0;
    }

    uint32 RevisionAt(uint32 entry) const noexcept {
        return data_ != nullptr ? Load<uint32>(data_ + HeaderBytes + entry * sizeof(uint32)) : 0;
    }

    uint32 TombstoneCount() const noexcept {
        return tombstoneCount_;
    }

    uint8* TombstoneKey(uint32 index) const noexcept {
        return data_ + tombstones_ + index * stride_;
    }

    uint32 TombstoneRevision(uint32 index) const noexcept {
        return Load<uint32>(TombstoneKey(index) + revisionOffset_);
    }

    void SetTombstoneRevision(uint32 index, uint32 revision) const noexcept {
        Store(TombstoneKey(index) + revisionOffset_, revision);
    }

private:
    static usize TombstoneOffset(uint32 entries) noexcept {
        return AlignBytes(HeaderBytes + entries * sizeof(uint32), NetStateAlignment);
    }

    uint8* data_;
    uint32 tombstoneCount_;
    usize revisionOffset_;
    usize stride_;
    usize tombstones_;
};

// 자리를 미리 잡은 배열에 더한다.
template <class T>
void PushReserved(Array<T>& target, T value) noexcept {
    if (!target.TryPushBack(value)) {
        platform::Fatal("Reserved keyed state push failed");
    }
}

// 합친 원소가 지금 있는 칸이다. isNew면 이쪽에 없던 키다.
struct MergedEntry {
    uint8* cell = nullptr;
    bool isNew = false;
};

struct Tombstone {
    uint8* key = nullptr;
    uint32 revision = 0;
};

// 칸의 내용을 옮긴다. 칸이 가진 블록의 주인도 옮겨 가므로 원래 칸은 0이 된다.
void MoveCell(uint8* target, uint8* source, usize size) noexcept {
    platform::MemoryCopy(target, source, size);
    platform::MemoryZero(source, size);
}

} // namespace

// 키 순서로 정렬된 블록 셋을 키마다 한 번씩 함께 지난다.
struct NetValueOps::KeyCursor {
    uint8* next = nullptr;
    usize stride = 0;
    uint32 left = 0;
    uint8* at = nullptr; // 이번 키가 여기에 있으면 그 칸이다

    static KeyCursor Over(NetStateBlock* block, usize stride) noexcept {
        return block != nullptr ? KeyCursor{block->Data(), stride, block->count, nullptr}
                                : KeyCursor{};
    }
};

// 남은 것 가운데 가장 앞선 키로 간다. 남은 것이 없으면 거짓이다. 키 칸은 언제나 원소 칸의 맨
// 앞이다.
bool NetValueOps::NextKey(const NetValueNode& key, Span<KeyCursor> cursors) const noexcept {
    const uint8* lowest = nullptr;
    for (KeyCursor& cursor : cursors) {
        cursor.at = nullptr;
        if (cursor.left == 0) {
            continue;
        }

        const int order = lowest != nullptr ? CompareKeys(key, cursor.next, lowest) : -1;
        if (order > 0) {
            continue;
        }

        if (order < 0) {
            lowest = cursor.next;
            // 앞에서 고른 것은 더 뒤의 키다.
            for (KeyCursor& earlier : cursors) {
                if (&earlier == &cursor) {
                    break;
                }

                earlier.at = nullptr;
            }
        }

        cursor.at = cursor.next;
    }

    for (KeyCursor& cursor : cursors) {
        if (cursor.at != nullptr) {
            cursor.next += cursor.stride;
            --cursor.left;
        }
    }

    return lowest != nullptr;
}

void NetValueOps::DiffKeyed(const NetValueNode& node, const OrderedCell& before,
                            const OrderedCell& after, NetElementDiff& out) noexcept {
    const NetValueNode& key = Child(node, 0);
    KeyCursor cursors[] = {
        KeyCursor::Over(Load<NetStateBlock*>(before.cell), node.entrySize),
        KeyCursor::Over(Load<NetStateBlock*>(after.cell), node.entrySize),
    };
    const auto& [old, now] = cursors;
    const auto visited = [](const OrderedCell& value, uint32 entry) noexcept {
        return value.order.IsEmpty() ? entry : value.order[entry];
    };
    uint32 oldEntry = 0;
    uint32 newEntry = 0;
    while (NextKey(key, Span<KeyCursor>(cursors))) {
        if (now.at == nullptr) {
            PushReserved(out.removed, visited(before, oldEntry));
        } else if (old.at == nullptr) {
            PushReserved(out.added, visited(after, newEntry));
        } else if (!IsSameEntry(node, old.at, now.at)) {
            PushReserved(out.changed, visited(after, newEntry));
        }

        oldEntry += old.at != nullptr ? 1 : 0;
        newEntry += now.at != nullptr ? 1 : 0;
    }
}

Result<bool> NetValueOps::AdoptKeyed(const NetValueNode& node, uint8* cell, uint8* fresh) noexcept {
    if (IsSame(node, cell, fresh)) {
        Release(node, fresh);
        return Result<bool>::Success(false);
    }

    if (context_.revision == 0) {
        ROCKS_ASSERT(Load<NetStateBlock*>(cell + HistoryCell) == nullptr);
    } else {
        auto history = MakeHistory(node, cell, fresh);
        if (!history) {
            Release(node, fresh);
            return Result<bool>::Failure(history.Error());
        }

        Store(fresh + HistoryCell, history.Value());
    }

    Release(node, cell);
    platform::MemoryCopy(cell, fresh, node.stateSize);
    return Result<bool>::Success(true);
}

Result<NetStateBlock*> NetValueOps::MakeHistory(const NetValueNode& node, uint8* cell,
                                                const uint8* fresh) noexcept {
    using Made = Result<NetStateBlock*>;
    const NetValueNode& key = Child(node, 0);
    auto* oldEntries = Load<NetStateBlock*>(cell);
    auto* newEntries = Load<NetStateBlock*>(fresh);
    const HistoryView old(Load<NetStateBlock*>(cell + HistoryCell), key);
    const uint32 oldCount = oldEntries != nullptr ? oldEntries->count : 0;
    const uint32 newCount = newEntries != nullptr ? newEntries->count : 0;

    Array<uint32> revisions(allocator_);
    if (auto reserved = revisions.TryReserve(newCount); !reserved) {
        return Made::Failure(reserved.Error());
    }

    Array<Tombstone> tombstones(allocator_);
    if (auto reserved = tombstones.TryReserve(usize{oldCount} + old.TombstoneCount()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    KeyCursor cursors[] = {
        KeyCursor::Over(oldEntries, node.entrySize),
        KeyCursor::Over(newEntries, node.entrySize),
        KeyCursor{old.TombstoneCount() != 0 ? old.TombstoneKey(0) : nullptr,
                  HistoryView::Stride(key), old.TombstoneCount(), nullptr},
    };
    const auto& [before, after, removed] = cursors;
    uint32 oldIndex = 0;
    uint32 tombstoneIndex = 0;
    while (NextKey(key, Span<KeyCursor>(cursors))) {
        if (after.at != nullptr) {
            const bool same = before.at != nullptr && IsSameEntry(node, before.at, after.at);
            PushReserved(revisions, same ? old.RevisionAt(oldIndex) : context_.revision);
        } else if (before.at != nullptr) {
            PushReserved(tombstones, Tombstone{before.at, context_.revision});
        } else if (old.TombstoneRevision(tombstoneIndex) > old.Floor()) {
            // 바닥 이하의 묘비는 쓰이지 않는다. 남기면 아래의 정리가 바닥을 도로 내린다.
            PushReserved(tombstones, Tombstone{removed.at, old.TombstoneRevision(tombstoneIndex)});
        }

        oldIndex += before.at != nullptr ? 1 : 0;
        tombstoneIndex += removed.at != nullptr ? 1 : 0;
    }

    uint32 floor = old.Floor();
    usize kept = tombstones.Size();
    if (const uint32 limit = NetTombstoneLimit(newCount); kept > limit) {
        // 절반만 남긴다. 꽉 찬 채로 두면 다음 패스마다 다시 정리한다. 같은 순번은 함께 버린다.
        Array<uint32> order(allocator_);
        if (auto reserved = order.TryReserve(kept); !reserved) {
            return Made::Failure(reserved.Error());
        }

        for (const Tombstone& tombstone : tombstones) {
            PushReserved(order, tombstone.revision);
        }

        order.Sort([](uint32 left, uint32 right) noexcept { return left < right; });
        floor = order[kept - limit / 2 - 1];
        kept = 0;
        for (const Tombstone& tombstone : tombstones) {
            if (tombstone.revision > floor) {
                tombstones[kept++] = tombstone;
            }
        }
    }

    auto block =
        AllocateBlock(static_cast<uint32>(kept), HistoryView::BytesFor(key, newCount, kept));
    if (!block) {
        return block;
    }

    // 여기서부터는 실패하지 않는다.
    uint8* data = block.Value()->Data();
    Store(data, floor);
    Store(data + sizeof(uint32), newCount);
    if (newCount != 0) {
        platform::MemoryCopy(data + HistoryView::HeaderBytes, revisions.Data(),
                             newCount * sizeof(uint32));
    }

    const HistoryView made(block.Value(), key);
    for (uint32 index = 0; index < kept; ++index) {
        MoveCell(made.TombstoneKey(index), tombstones[index].key, key.stateSize);
        made.SetTombstoneRevision(index, tombstones[index].revision);
    }

    return block;
}

void NetValueOps::ReleaseHistory(const NetValueNode& node, uint8* cell) noexcept {
    auto* block = Load<NetStateBlock*>(cell + HistoryCell);
    if (block == nullptr) {
        return;
    }

    const NetValueNode& key = Child(node, 0);
    const HistoryView history(block, key);
    for (uint32 index = 0; key.hasBlocks && index < history.TombstoneCount(); ++index) {
        Release(key, history.TombstoneKey(index));
    }

    FreeBlock(block);
    Store<NetStateBlock*>(cell + HistoryCell, nullptr);
}

void NetValueOps::RaiseFloor(uint8* cell, uint32 revision) noexcept {
    auto* block = Load<NetStateBlock*>(cell + HistoryCell);
    if (block == nullptr) {
        // 비어 있는 컨테이너다. 언제나 전체를 싣는다.
        ROCKS_ASSERT(Load<NetStateBlock*>(cell) == nullptr);
        return;
    }

    if (Load<uint32>(block->Data()) < revision) {
        Store(block->Data(), revision);
    }
}

void NetValueOps::WriteKeyed(const NetValueNode& node, const uint8* cell, uint32 since,
                             NetBitWriter& writer, NetAudience audience) noexcept {
    const NetValueNode& key = Child(node, 0);
    const auto* entries = Load<NetStateBlock*>(cell);
    const HistoryView history(Load<NetStateBlock*>(cell + HistoryCell), key);
    const uint32 count = entries != nullptr ? entries->count : 0;
    uint32 changed = 0;
    uint32 removed = 0;
    const bool known = since != 0 && since >= history.Floor();
    if (known) {
        for (uint32 index = 0; index < count; ++index) {
            changed += history.RevisionAt(index) > since ? 1 : 0;
        }

        for (uint32 index = 0; index < history.TombstoneCount(); ++index) {
            removed += history.TombstoneRevision(index) > since ? 1 : 0;
        }
    }

    const bool delta = known && uint64{changed} + removed < count;
    writer.WriteBool(delta);
    if (!delta) {
        Write(EntriesNode(node), cell, writer, audience);
        return;
    }

    writer.WriteBounded(changed, node.maxCount);
    for (uint32 index = 0; changed != 0 && index < count; ++index) {
        if (history.RevisionAt(index) <= since) {
            continue;
        }

        const uint8* entry = entries->Data() + usize{index} * node.entrySize;
        for (uint32 child = 0; child < node.childCount; ++child) {
            const NetValueNode& part = Child(node, child);
            Write(part, entry + part.stateOffset, writer, audience);
        }
    }

    writer.WriteBounded(removed, NetTombstoneLimit(node.maxCount));
    for (uint32 index = 0; removed != 0 && index < history.TombstoneCount(); ++index) {
        if (history.TombstoneRevision(index) > since) {
            Write(key, history.TombstoneKey(index), writer, audience);
        }
    }
}

Result<bool> NetValueOps::ReadKeyed(const NetValueNode& node, NetBitReader& reader, uint8* cell,
                                    NetAudience audience) noexcept {
    const NetValueNode entriesNode = EntriesNode(node);
    const NetValueNode removedNode = RemovedNode(node, Child(node, 0));
    alignas(NetStateBlock*) uint8 entries[sizeof(NetStateBlock*)] = {};
    alignas(NetStateBlock*) uint8 removed[sizeof(NetStateBlock*)] = {};
    const bool delta = reader.ReadBool();
    auto done = Read(entriesNode, reader, entries, audience);
    if (done && delta && !reader.HasFailed()) {
        done = Read(removedNode, reader, removed, audience);
    }

    auto result = Result<bool>::Success(false);
    if (!done) {
        result = Result<bool>::Failure(done.Error());
    } else if (reader.HasFailed()) {
        // 아무것도 바꾸지 않는다.
    } else if (delta) {
        result = MergeDelta(node, cell, entries, removed, reader);
    } else if (!IsSame(entriesNode, cell, entries)) {
        Release(node, cell);
        MoveCell(cell, entries, sizeof(entries));
        result = Result<bool>::Success(true);
    }

    Release(entriesNode, entries);
    Release(removedNode, removed);
    return result;
}

Result<bool> NetValueOps::MergeDelta(const NetValueNode& node, uint8* cell, uint8* changed,
                                     uint8* removed, NetBitReader& reader) noexcept {
    const NetValueNode& key = Child(node, 0);
    auto* oldEntries = Load<NetStateBlock*>(cell);
    auto* newEntries = Load<NetStateBlock*>(changed);
    const usize most = usize{oldEntries != nullptr ? oldEntries->count : 0} +
                       (newEntries != nullptr ? newEntries->count : 0);
    Array<MergedEntry> merged(allocator_);
    if (auto reserved = merged.TryReserve(most); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    KeyCursor cursors[] = {
        KeyCursor::Over(oldEntries, node.entrySize),
        KeyCursor::Over(newEntries, node.entrySize),
        KeyCursor::Over(Load<NetStateBlock*>(removed), RemovedNode(node, key).entrySize),
    };
    const auto& [before, after, gone] = cursors;
    bool differs = false;
    usize added = 0;
    while (NextKey(key, Span<KeyCursor>(cursors))) {
        if (after.at != nullptr) {
            // 바뀌면서 지워진 키는 없다.
            if (gone.at != nullptr) {
                reader.MarkFailed();
                return Result<bool>::Success(false);
            }

            const bool isNew = before.at == nullptr;
            added += isNew ? 1 : 0;
            differs = differs || (!isNew && !IsSameEntry(node, before.at, after.at));
            PushReserved(merged, MergedEntry{after.at, isNew});
        } else if (before.at != nullptr && gone.at == nullptr) {
            PushReserved(merged, MergedEntry{before.at, false});
        } else {
            differs = differs || before.at != nullptr; // 모르는 키를 지우라는 것은 이미 지운 것이다
        }
    }

    // 지웠다는 앞 레코드를 잃으면 이쪽에 옛 원소가 남아 정상인 상대도 상한을 넘길 수 있다. 넘는
    // 만큼 새 원소를 받지 않는다. 잃은 구간을 다시 받을 때 함께 온다(확정된 순번부터 다시 보낸다).
    if (merged.Size() > node.maxCount) {
        const usize excess = merged.Size() - node.maxCount;
        const usize accepted = added - excess; // 옛 원소만으로는 상한을 넘지 않는다
        usize kept = 0;
        usize seen = 0;
        for (const MergedEntry entry : merged) {
            if (!entry.isNew || seen++ < accepted) {
                merged[kept++] = entry;
            }
        }

        if (auto trimmed = merged.TryResize(kept); !trimmed) {
            platform::Fatal("Shrinking merged keyed entries failed");
        }

        added = accepted;
        if (context_.stats != nullptr) {
            context_.stats->Add(StatReplEntriesSkipped, static_cast<uint32>(excess));
        }
    }

    if (!differs && added == 0) {
        return Result<bool>::Success(false);
    }

    NetStateBlock* made = nullptr;
    if (!merged.IsEmpty()) {
        auto block =
            AllocateBlock(static_cast<uint32>(merged.Size()), merged.Size() * node.entrySize);
        if (!block) {
            return Result<bool>::Failure(block.Error());
        }

        made = block.Value();
        for (usize index = 0; index < merged.Size(); ++index) {
            MoveCell(made->Data() + index * node.entrySize, merged[index].cell, node.entrySize);
        }
    }

    Release(node, cell);
    Store(cell, made);
    return Result<bool>::Success(true);
}

} // namespace rocks::net
