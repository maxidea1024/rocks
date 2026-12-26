#include "PrefabOverrideOrder.h"
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Meta/TypeSchema.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabOverride.h>
#include <Serialization/Record.h>

// 프리팹 override 집합 payload 안 Soft 값 모으기다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.3절 N2).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabSoftValues{"Prefab"};

// 걷기 동안 찾은 값과 걷지 못한 자리 수다.
struct SoftValueWalk {
    Array<SoftObjectRef<>>& found;
    usize opaque = 0;
};

Result<void> PushSoftValue(AssetId asset, StringView path, void* user) noexcept {
    auto& walk = *static_cast<SoftValueWalk*>(user);
    SoftObjectRef<> value(walk.found.GetAllocator());
    if (auto assigned = value.TryAssign(asset, path); !assigned) {
        return assigned;
    }

    return walk.found.TryPushBack(Move(value));
}

Result<void> ScanSoftValues(Allocator& allocator, uint32 wireType, Span<const uint8> payload,
                            SoftValueWalk& walk) noexcept {
    auto scanned = ScanWireSoftReferences(allocator, wireType, payload, &PushSoftValue, &walk);
    if (!scanned) {
        return Result<void>::Failure(scanned.Error());
    }

    walk.opaque += scanned.Value().opaque;
    return Result<void>::Success();
}

Result<void> PushOverrideGuid(const Guid& value, void* user) noexcept {
    return static_cast<Array<Guid>*>(user)->TryPushBack(value);
}

// (asset Guid high·low, 경로 byte) 순서다.
int CompareSoftValues(const SoftObjectRef<>& left, const SoftObjectRef<>& right) noexcept {
    if (left.asset.value.high != right.asset.value.high) {
        return left.asset.value.high < right.asset.value.high ? -1 : 1;
    }

    if (left.asset.value.low != right.asset.value.low) {
        return left.asset.value.low < right.asset.value.low ? -1 : 1;
    }

    return StringView::CompareBytes(left.objectPath.View(), right.objectPath.View());
}

bool SoftValueLess(const SoftObjectRef<>& left, const SoftObjectRef<>& right) noexcept {
    return CompareSoftValues(left, right) < 0;
}

// 다시 쓰기 표 조회다(RewriteWireSoftReferences 콜백 — user는 표 Span).
AssetId RemapOverrideSoftValue(void* user, AssetId asset) noexcept {
    return RemapPackageAssetId(*static_cast<const Span<const PackageAssetRemap>*>(user), asset);
}

// 다시 쓰기 동안 바꾼 값과 걷지 못한 자리 수다.
struct SoftValueRewrite {
    Allocator& scratch;
    WireSoftRemap remap;
    void* user;
    usize rewritten = 0;
    usize opaque = 0;
};

Result<void> RewriteSoftPayload(SoftValueRewrite& walk, uint32 wireType,
                                Span<uint8> payload) noexcept {
    auto rewritten =
        RewriteWireSoftReferences(walk.scratch, wireType, payload, walk.remap, walk.user);
    if (!rewritten) {
        return Result<void>::Failure(rewritten.Error());
    }

    walk.rewritten += rewritten.Value().rewritten;
    walk.opaque += rewritten.Value().opaque;
    return Result<void>::Success();
}

bool KeyOverrideLess(const PrefabKeyOverride& left, const PrefabKeyOverride& right) noexcept {
    return ComparePrefabKeyOverride(left, right) < 0;
}

// merged 끝에 value 사본을 더한다(끝과 같으면 넘긴다).
Result<void> AppendUniqueSoftValue(Array<SoftObjectRef<>>& merged,
                                   const SoftObjectRef<>& value) noexcept {
    if (!merged.IsEmpty() && merged[merged.Size() - 1] == value) {
        return Result<void>::Success();
    }

    SoftObjectRef<> copy(merged.GetAllocator());
    if (auto assigned = copy.TryAssign(value); !assigned) {
        return assigned;
    }

    return merged.TryPushBack(Move(copy));
}

bool AcceptsPath(const PrefabSoftValueFilter& filter, const Array<Guid>& path) noexcept {
    return filter.acceptPath == nullptr || filter.acceptPath(filter.user, path.View());
}

} // namespace

Result<void> CollectPrefabOverrideSoftValues(Allocator& allocator, const PrefabOverrideSet& set,
                                             Array<SoftObjectRef<>>& out) noexcept {
    return CollectPrefabOverrideSoftValues(allocator, set, PrefabSoftValueFilter{}, out);
}

Result<void> CollectPrefabOverrideSoftValues(Allocator& allocator, const PrefabOverrideSet& set,
                                             const PrefabSoftValueFilter& filter,
                                             Array<SoftObjectRef<>>& out) noexcept {
    Array<SoftObjectRef<>> found(allocator);
    SoftValueWalk walk{found};
    for (const PrefabValueOverride& value : set.values) {
        if (!AcceptsPath(filter, value.path)) {
            continue;
        }

        if (auto scanned = ScanSoftValues(allocator, value.wireType, value.payload.View(), walk);
            !scanned) {
            return scanned;
        }
    }

    const uint32 softWire = static_cast<uint32>(WireType::SoftObjectReference);
    for (const PrefabKeyOverride& key : set.keys) {
        if (!AcceptsPath(filter, key.path)) {
            continue;
        }

        // Soft 종류 key의 PathKey 정규형 byte는 그 wire payload와 같다(Object/PathKey.h).
        if (key.keyKind == static_cast<uint32>(ValueKind::SoftObjectReference)) {
            if (auto scanned = ScanSoftValues(allocator, softWire, key.key.View(), walk);
                !scanned) {
                return scanned;
            }
        }

        if (key.valueWireType != 0) {
            if (auto scanned = ScanSoftValues(allocator, key.valueWireType, key.value.View(), walk);
                !scanned) {
                return scanned;
            }
        }
    }

    const uint32 recordWire = static_cast<uint32>(WireType::Record);
    for (usize index = 0; index < set.added.Size(); ++index) {
        Span<const uint8> record = set.added[index].record.View();
        if (!record.IsEmpty() && filter.selectRecord != nullptr) {
            auto selected = filter.selectRecord(filter.user, index);
            if (!selected) {
                return Result<void>::Failure(selected.Error());
            }

            record = selected.Value();
        }

        if (record.IsEmpty()) {
            continue;
        }

        if (auto scanned = ScanSoftValues(allocator, recordWire, record, walk); !scanned) {
            return scanned;
        }
    }

    if (walk.opaque != 0) {
        Log::Debug(LogPrefabSoftValues,
                   "Prefab override set has {Count} opaque payload spots; soft references "
                   "inside them are not collected",
                   walk.opaque);
    }

    if (found.IsEmpty()) {
        return Result<void>::Success();
    }

    algo::Sort(found.View(), &SoftValueLess);
    // out(정렬)과 found(정렬)를 새 배열로 합친다 — 실패하면 out은 그대로다.
    Array<SoftObjectRef<>> merged(out.GetAllocator());
    if (auto reserved = merged.TryReserve(out.Size() + found.Size()); !reserved) {
        return reserved;
    }

    usize left = 0;
    usize right = 0;
    while (left < out.Size() || right < found.Size()) {
        const bool takeLeft =
            right == found.Size() ||
            (left < out.Size() && CompareSoftValues(out[left], found[right]) <= 0);
        const SoftObjectRef<>& next = takeLeft ? out[left++] : found[right++];
        if (auto appended = AppendUniqueSoftValue(merged, next); !appended) {
            return appended;
        }
    }

    out = Move(merged);
    return Result<void>::Success();
}

Result<void> CollectPrefabOverrideGuids(Allocator& allocator, const PrefabOverrideSet& set,
                                        Array<Guid>& out) noexcept {
    auto scan = [&](uint32 wireType, Span<const uint8> payload) noexcept -> Result<void> {
        auto scanned = ScanWireGuids(allocator, wireType, payload, &PushOverrideGuid, &out);
        return scanned ? Result<void>::Success() : Result<void>::Failure(scanned.Error());
    };
    for (const PrefabValueOverride& value : set.values) {
        if (auto scanned = scan(value.wireType, value.payload.View()); !scanned) {
            return scanned;
        }
    }

    for (const PrefabKeyOverride& key : set.keys) {
        // ClassRef 종류 key의 PathKey 정규형 byte는 그 wire payload와 같다(Object/PathKey.h).
        if (key.keyKind == static_cast<uint32>(ValueKind::ClassReference)) {
            if (auto scanned = scan(static_cast<uint32>(WireType::Guid), key.key.View());
                !scanned) {
                return scanned;
            }
        }

        if (key.valueWireType != 0) {
            if (auto scanned = scan(key.valueWireType, key.value.View()); !scanned) {
                return scanned;
            }
        }
    }

    for (const PrefabAddedNode& node : set.added) {
        if (node.record.IsEmpty()) {
            continue;
        }

        if (auto scanned = scan(static_cast<uint32>(WireType::Record), node.record.View());
            !scanned) {
            return scanned;
        }
    }

    return Result<void>::Success();
}

Result<usize> RewritePrefabOverrideSoftValues(Allocator& scratch, PrefabOverrideSet& set,
                                              Span<const PackageAssetRemap> table) noexcept {
    if (table.IsEmpty()) {
        return Result<usize>::Success(0);
    }

    return RewritePrefabOverrideSoftValues(scratch, set, &RemapOverrideSoftValue, &table);
}

Result<usize> RewritePrefabOverrideSoftValues(Allocator& scratch, PrefabOverrideSet& set,
                                              WireSoftRemap remap, void* user) noexcept {
    if (remap == nullptr) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    SoftValueRewrite walk{scratch, remap, user};

    for (PrefabValueOverride& value : set.values) {
        if (auto done = RewriteSoftPayload(walk, value.wireType, value.payload.View()); !done) {
            return Result<usize>::Failure(done.Error());
        }
    }

    const uint32 softWire = static_cast<uint32>(WireType::SoftObjectReference);
    const usize keysBefore = walk.rewritten;
    for (PrefabKeyOverride& key : set.keys) {
        // Soft 종류 key의 PathKey 정규형 byte는 그 wire payload와 같다(Object/PathKey.h).
        if (key.keyKind == static_cast<uint32>(ValueKind::SoftObjectReference)) {
            if (auto done = RewriteSoftPayload(walk, softWire, key.key.View()); !done) {
                return Result<usize>::Failure(done.Error());
            }
        }
    }

    const bool keysChanged = walk.rewritten != keysBefore;
    for (PrefabKeyOverride& key : set.keys) {
        if (key.valueWireType != 0) {
            if (auto done = RewriteSoftPayload(walk, key.valueWireType, key.value.View()); !done) {
                return Result<usize>::Failure(done.Error());
            }
        }
    }

    const uint32 recordWire = static_cast<uint32>(WireType::Record);
    for (PrefabAddedNode& node : set.added) {
        if (node.record.IsEmpty()) {
            continue;
        }

        if (auto done = RewriteSoftPayload(walk, recordWire, node.record.View()); !done) {
            return Result<usize>::Failure(done.Error());
        }
    }

    // key byte가 바뀌면 차례 규칙(13.3절)이 깨질 수 있다 — 다시 정렬하고 같은 항목 둘을 본다.
    if (keysChanged) {
        algo::Sort(set.keys.View(), &KeyOverrideLess);
        for (usize index = 1; index < set.keys.Size(); ++index) {
            if (ComparePrefabKeyOverride(set.keys[index - 1], set.keys[index]) == 0) {
                Log::Error(LogPrefabSoftValues,
                           "Rewriting soft keys of a prefab override set made two key entries "
                           "equal; the remap table maps different keys to one value");
                return Result<usize>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    if (walk.opaque != 0) {
        Log::Debug(LogPrefabSoftValues,
                   "Prefab override set has {Count} opaque payload spots; soft references "
                   "inside them are not rewritten",
                   walk.opaque);
    }

    return Result<usize>::Success(walk.rewritten);
}

} // namespace rocks
