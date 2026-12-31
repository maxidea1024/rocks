#include "AssetLoaderInternal.h"
#include "PackageInternal.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

// 로더 항목 표에 항목을 덧붙이고 바꾸고 뺀다(AS 22.4절 1 — 에디터 원천의 AddEntries). 준비가 검증과
// 할당을 모두 끝내고, 확정은 할당 없이 표를 바꾼다.
namespace rocks {

namespace {

// 정렬한 id 목록에 asset이 있는지다.
bool LoaderSortedHasId(const Array<AssetId>& sorted, AssetId asset) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(sorted[middle].value, asset.value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < sorted.Size() && sorted[low] == asset;
}

// 정렬한 id 목록에 이웃한 같은 값이 있으면 그 id다(없으면 null).
AssetId LoaderDuplicateId(const Array<AssetId>& sorted) noexcept {
    for (usize index = 1; index < sorted.Size(); ++index) {
        if (sorted[index - 1] == sorted[index]) {
            return sorted[index];
        }
    }

    return AssetId{};
}

void LoaderSortIds(Array<AssetId>& ids) noexcept {
    ids.Sort(
        [](AssetId left, AssetId right) noexcept { return GuidLess(left.value, right.value); });
}

} // namespace

Result<uint32> AssetLoader::Impl::PrepareEntries(Span<const CookedManifestEntry> add,
                                                 Span<const AssetId> remove,
                                                 AssetDiagnostic* failure) noexcept {
    auto fail = [failure](ErrorCode error, AssetDiagnosticCode code, AssetId asset,
                          AssetId related = {}, uint64 detail = 0) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->code = code;
            failure->error = error;
            failure->asset = asset;
            failure->related = related;
            failure->detail = detail;
        }

        return Result<uint32>::Failure(error);
    };
    auto resource = [&fail](ErrorCode error) noexcept {
        return fail(error, AssetDiagnosticCode::None, AssetId{});
    };
    // 준비 묶음이 없음은 호출자(PrepareAddEntries)가 확인했다.
    // 실패하면 잡은 준비 묶음을 버린다(표는 처음부터 바꾸지 않았다).
    struct ClearOnFailure {
        LoaderEntryBatch& batch;
        bool keep = false;
        ~ClearOnFailure() {
            if (!keep) {
                batch.Clear();
            }
        }
    } clearOnFailure{batch};

    // 1. 항목 규칙·경로 키, id 중복, remove 대상.
    Array<char> addKeyBytes(allocator);
    Array<uint64> addKeyEnd(allocator);
    Array<AssetId> addIds(allocator);
    Array<AssetId> removeIds(allocator);
    ErrorCode sized = ErrorCode::None;
    LoaderKeepFirst(sized, addKeyEnd.TryReserve(add.Size()));
    LoaderKeepFirst(sized, addIds.TryReserve(add.Size()));
    LoaderKeepFirst(sized, removeIds.TryReserve(remove.Size()));
    if (sized != ErrorCode::None) {
        return resource(sized);
    }

    for (usize index = 0; index < add.Size(); ++index) {
        StringBuilder<LoaderKeyInlineBytes> key(allocator);
        if (auto valid = package_detail::ValidateCookedManifestEntry(add[index], index, allocator,
                                                                     key, failure);
            !valid) {
            return Result<uint32>::Failure(valid.Error());
        }

        const StringView view = key.View();
        if (auto appended = addKeyBytes.TryAppend(Span<const char>(view.Data(), view.ByteCount()));
            !appended) {
            return resource(appended.Error());
        }

        (void)addKeyEnd.TryPushBack(static_cast<uint64>(addKeyBytes.Size()));
        (void)addIds.TryPushBack(add[index].asset);
    }

    auto addKey = [&](usize index) noexcept {
        const uint64 begin = index == 0 ? 0 : addKeyEnd[index - 1];
        return StringView(addKeyBytes.Data() + begin, static_cast<usize>(addKeyEnd[index] - begin));
    };
    LoaderSortIds(addIds);
    if (const AssetId duplicate = LoaderDuplicateId(addIds); !duplicate.IsNull()) {
        return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None, duplicate);
    }

    for (AssetId asset : remove) {
        if (asset.IsNull()) {
            return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None, asset);
        }

        (void)removeIds.TryPushBack(asset);
    }

    LoaderSortIds(removeIds);
    if (const AssetId duplicate = LoaderDuplicateId(removeIds); !duplicate.IsNull()) {
        return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None, duplicate);
    }

    for (AssetId asset : removeIds) {
        if (LoaderSortedHasId(addIds, asset)) {
            return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None, asset);
        }

        if (FindEntry(asset) == LoaderNoIndex) {
            return fail(ErrorCode::NotFound, AssetDiagnosticCode::None, asset);
        }
    }

    // 2. 같은 항목은 뺀다(상주 중이어도 아무것도 하지 않는다). 나머지가 바뀌는 항목이다.
    Array<uint32> changed(allocator);
    Array<AssetId> changedIds(allocator);
    LoaderKeepFirst(sized, changed.TryReserve(add.Size()));
    LoaderKeepFirst(sized, changedIds.TryReserve(add.Size()));
    LoaderKeepFirst(sized, batch.removeSlots.TryReserve(remove.Size()));
    if (sized != ErrorCode::None) {
        return resource(sized);
    }

    for (usize index = 0; index < add.Size(); ++index) {
        const uint32 slot = FindEntry(add[index].asset);
        if (slot != LoaderNoIndex && SameCookedManifestEntry(*entryData[slot], add[index])) {
            continue;
        }

        (void)changed.TryPushBack(static_cast<uint32>(index));
        (void)changedIds.TryPushBack(add[index].asset);
    }

    LoaderSortIds(changedIds);

    // 3. 바꿀 수 없는 칸(공개·진행 중·남은 작업)이면 묶음 전체가 Busy다(detail = 칸 상태).
    auto busy = [&](AssetId asset, uint32 slot) noexcept {
        return fail(ErrorCode::Busy, AssetDiagnosticCode::None, asset, AssetId{},
                    static_cast<uint64>(ReplaceState(slot)));
    };
    for (uint32 index : changed) {
        const uint32 slot = FindEntry(add[index].asset);
        if (slot != LoaderNoIndex && !CanReplaceSlot(slot)) {
            return busy(add[index].asset, slot);
        }
    }

    for (AssetId asset : removeIds) {
        const uint32 slot = FindEntry(asset);
        if (!CanReplaceSlot(slot)) {
            return busy(asset, slot);
        }

        (void)batch.removeSlots.TryPushBack(slot);
    }

    batch.removeSlots.Sort();

    // 4. Hard 의존·bundle 구성원은 남는 표나 이 묶음에 있다. 남는 항목이 remove를 가리키면 안 된다
    // (Hard 대상은 표에 있다는 불변식 — remove가 있을 때만 표를 훑는다, 22.4절 1).
    auto present = [&](AssetId target) noexcept {
        if (LoaderSortedHasId(addIds, target)) {
            return true;
        }

        return FindEntry(target) != LoaderNoIndex && !LoaderSortedHasId(removeIds, target);
    };
    auto missingTarget = [](const CookedManifestEntry& entry, auto&& isMissing) noexcept {
        for (const CookedManifestDependency& dependency : entry.dependencies) {
            if (dependency.kind == PackageDependencyKind::Hard && isMissing(dependency.asset)) {
                return dependency.asset;
            }
        }

        for (const CookedManifestBundle& bundle : entry.bundles) {
            for (AssetId member : bundle.members) {
                if (isMissing(member)) {
                    return member;
                }
            }
        }

        return AssetId{};
    };
    for (uint32 index : changed) {
        const AssetId missing =
            missingTarget(add[index], [&](AssetId target) noexcept { return !present(target); });
        if (!missing.IsNull()) {
            return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::MissingDependency,
                        add[index].asset, missing, index);
        }
    }

    if (!removeIds.IsEmpty()) {
        ++entryInvariantScans;
        for (usize slot = 0; slot < entryData.Size(); ++slot) {
            const CookedManifestEntry* entry = entryData[slot];
            if (entry == nullptr || LoaderSortedHasId(removeIds, entry->asset) ||
                LoaderSortedHasId(changedIds, entry->asset)) {
                continue;
            }

            const AssetId removed = missingTarget(*entry, [&](AssetId target) noexcept {
                return LoaderSortedHasId(removeIds, target);
            });
            if (!removed.IsNull()) {
                return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::MissingDependency,
                            entry->asset, removed, slot);
            }
        }
    }

    // 5. 경로 키는 다른 id와 겹치지 않는다(빼는 것·다른 키로 옮기는 같은 묶음의 항목과는 겹쳐도
    // 된다).
    if (auto reserved = batch.keyOrder.TryReserve(changed.Size()); !reserved) {
        return resource(reserved.Error());
    }

    for (usize position = 0; position < changed.Size(); ++position) {
        (void)batch.keyOrder.TryPushBack(static_cast<uint32>(position));
    }

    batch.keyOrder.Sort([&](uint32 left, uint32 right) noexcept {
        return package_detail::Utf8ByteLess(addKey(changed[left]), addKey(changed[right]));
    });
    for (usize position = 1; position < batch.keyOrder.Size(); ++position) {
        const uint32 previous = changed[batch.keyOrder[position - 1]];
        const uint32 current = changed[batch.keyOrder[position]];
        if (addKey(previous) == addKey(current)) {
            return fail(ErrorCode::AlreadyExists, AssetDiagnosticCode::None, add[current].asset,
                        add[previous].asset, current);
        }
    }

    for (uint32 index : changed) {
        const StringView wanted = addKey(index);
        usize low = 0;
        usize high = keyOrder.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (package_detail::Utf8ByteLess(KeyOf(keyOrder[middle]), wanted)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        if (low == keyOrder.Size() || !(KeyOf(keyOrder[low]) == wanted)) {
            continue;
        }

        const AssetId holder = entryData[keyOrder[low]]->asset;
        if (holder == add[index].asset || LoaderSortedHasId(removeIds, holder) ||
            LoaderSortedHasId(changedIds, holder)) {
            // 같은 묶음에서 holder가 다른 키로 옮기면 위 묶음 안 비교가 같은 키를 걸렀다.
            continue;
        }

        return fail(ErrorCode::AlreadyExists, AssetDiagnosticCode::None, add[index].asset, holder,
                    index);
    }

    // 6. 확정에 쓸 메모리를 모두 잡는다(항목 깊은 복사·키·표 용량).
    uint32 tableSize = static_cast<uint32>(entryData.Size());
    LoaderKeepFirst(sized, batch.entries.TryReserve(changed.Size()));
    LoaderKeepFirst(sized, batch.slots.TryReserve(changed.Size()));
    LoaderKeepFirst(sized, batch.keyBegin.TryReserve(changed.Size()));
    LoaderKeepFirst(sized, batch.keyEnd.TryReserve(changed.Size()));
    if (sized != ErrorCode::None) {
        return resource(sized);
    }

    for (uint32 index : changed) {
        auto made = UniquePtr<CookedManifestEntry>::TryMake(allocator, allocator);
        if (!made) {
            return resource(made.Error());
        }

        if (auto copied = CopyCookedManifestEntry(add[index], *made.Value()); !copied) {
            return resource(copied.Error());
        }

        (void)batch.entries.TryPushBack(Move(made.Value()));
        const uint32 slot = FindSlot(add[index].asset);
        if (slot == LoaderNoIndex && tableSize == NumericLimits<uint32>::Max() - 1) {
            return resource(ErrorCode::CapacityExceeded);
        }

        (void)batch.slots.TryPushBack(slot != LoaderNoIndex ? slot : tableSize++);
        const StringView key = addKey(index);
        (void)batch.keyBegin.TryPushBack(static_cast<uint64>(batch.keyBytes.Size()));
        if (auto appended = batch.keyBytes.TryAppend(Span<const char>(key.Data(), key.ByteCount()));
            !appended) {
            return resource(appended.Error());
        }

        (void)batch.keyEnd.TryPushBack(static_cast<uint64>(batch.keyBytes.Size()));
    }

    LoaderKeepFirst(sized, entryData.TryReserve(tableSize));
    LoaderKeepFirst(sized, entryOwned.TryReserve(tableSize));
    LoaderKeepFirst(sized, entryById.Reserve(tableSize));
    LoaderKeepFirst(sized, entryUnit.TryReserve(tableSize));
    LoaderKeepFirst(sized, entryLoaded.TryReserve(tableSize));
    LoaderKeepFirst(sized, entryJobs.TryReserve(tableSize));
    LoaderKeepFirst(sized, publishedHolds.TryReserve(tableSize));
    LoaderKeepFirst(sized, componentIndex.TryReserve(tableSize));
    LoaderKeepFirst(sized, keyBegin.TryReserve(tableSize));
    LoaderKeepFirst(sized, keyEnd.TryReserve(tableSize));
    LoaderKeepFirst(sized, keyOrder.TryReserve(tableSize));
    LoaderKeepFirst(sized, keyOrderNext.TryReserve(tableSize));
    LoaderKeepFirst(sized, entryMark.TryReserve(tableSize));
    LoaderKeepFirst(sized, keyBytes.TryReserve(keyBytes.Size() + batch.keyBytes.Size()));
    if (sized != ErrorCode::None) {
        return resource(sized);
    }

    batch.tableSize = tableSize;
    batch.pending = true;
    clearOnFailure.keep = true;
    return Result<uint32>::Success(tableSize);
}

void AssetLoader::Impl::CommitEntries() noexcept {
    if (!batch.pending) {
        platform::Fatal("AssetLoader::CommitAddEntries without a prepared batch");
    }

    // 새 칸을 빈 칸으로 늘린다(용량은 준비가 잡았다).
    while (entryData.Size() < batch.tableSize) {
        (void)entryData.TryPushBack(nullptr);
        (void)entryOwned.TryEmplaceBack();
        (void)entryUnit.TryPushBack(LoaderNoIndex);
        (void)entryLoaded.TryPushBack(LoaderNoIndex);
        (void)entryJobs.TryPushBack(0u);
        (void)publishedHolds.TryPushBack(0u);
        (void)componentIndex.TryPushBack(LoaderNoIndex);
        (void)entryMark.TryPushBack(uint8{0});
        (void)keyBegin.TryPushBack(0u);
        (void)keyEnd.TryPushBack(0u);
    }

    Array<uint32>& merged = keyOrderNext;
    merged.Clear();
    for (usize index = 0; index < batch.entries.Size(); ++index) {
        const uint32 slot = batch.slots[index];
        const AssetId asset = batch.entries[index]->asset;
        if (FindSlot(asset) == LoaderNoIndex) {
            if (auto inserted = entryById.Insert(asset, slot); !inserted) {
                platform::Fatal("AssetLoader::CommitAddEntries lost a reserved id index slot");
            }
        }
    }

    // 옛 키 순서(옛 키로 정렬)에서 바뀌는 칸·빼는 칸을 거른다. 바뀌는 칸은 준비 묶음의 slots(정렬
    // 안 됨)라 칸마다 표시를 쓴다.
    constexpr uint8 ChangedMark = 1;
    for (uint32 slot : batch.slots) {
        entryMark[slot] = ChangedMark;
    }

    for (uint32 slot : batch.removeSlots) {
        entryMark[slot] = ChangedMark;
    }

    // 새 키를 쓰고 항목을 옮긴다(옛 소유 항목은 여기서 놓는다 — 바꿀 수 있는 칸이라 쥔 곳이 없다).
    for (usize index = 0; index < batch.entries.Size(); ++index) {
        const uint32 slot = batch.slots[index];
        entryOwned[slot] = Move(batch.entries[index]);
        entryData[slot] = entryOwned[slot].Get();
        keyBegin[slot] = static_cast<uint64>(keyBytes.Size());
        (void)keyBytes.TryAppend(
            Span<const char>(batch.keyBytes.Data() + batch.keyBegin[index],
                             static_cast<usize>(batch.keyEnd[index] - batch.keyBegin[index])));
        keyEnd[slot] = static_cast<uint64>(keyBytes.Size());
    }

    for (uint32 slot : batch.removeSlots) {
        entryOwned[slot].Reset();
        entryData[slot] = nullptr;
        keyBegin[slot] = 0;
        keyEnd[slot] = 0;
    }

    // 두 정렬 목록(남는 옛 칸, 묶음 칸)을 병합한다.
    usize old = 0;
    usize fresh = 0;
    auto skipChanged = [&]() noexcept {
        while (old < keyOrder.Size() && entryMark[keyOrder[old]] == ChangedMark) {
            ++old;
        }
    };
    skipChanged();
    while (old < keyOrder.Size() || fresh < batch.keyOrder.Size()) {
        const bool takeFresh =
            old == keyOrder.Size() ||
            (fresh < batch.keyOrder.Size() &&
             package_detail::Utf8ByteLess(KeyOf(batch.slots[batch.keyOrder[fresh]]),
                                          KeyOf(keyOrder[old])));
        if (takeFresh) {
            (void)merged.TryPushBack(batch.slots[batch.keyOrder[fresh]]);
            ++fresh;
        } else {
            (void)merged.TryPushBack(keyOrder[old]);
            ++old;
            skipChanged();
        }
    }

    for (uint32 slot : batch.slots) {
        entryMark[slot] = 0;
    }

    for (uint32 slot : batch.removeSlots) {
        entryMark[slot] = 0;
    }

    Array<uint32> previous = Move(keyOrder);
    keyOrder = Move(keyOrderNext);
    keyOrderNext = Move(previous);
    keyOrderNext.Clear();
    batch.Clear();
}

} // namespace rocks
