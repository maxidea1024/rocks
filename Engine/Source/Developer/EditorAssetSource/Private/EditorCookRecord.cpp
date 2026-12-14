#include "EditorCookRecord.h"

#include <Core/Move.h>

// 원천 기록 정리다(Docs/Design/AssetSystem 22.4절 5 "AS5d 세부").
namespace rocks::detail {

namespace {

// asset이 기록에 있고 빼기로 표시됐는지다.
bool RecordEntryDropped(const CookedManifest& record, Span<uint8> drop, AssetId asset) noexcept {
    const CookedManifestEntry* entry = record.Find(asset);
    return entry != nullptr && drop[static_cast<usize>(entry - record.entries.Data())] != 0;
}

// entry가 빼는 항목을 Hard 의존이나 bundle 구성원으로 가리키는지다.
bool RecordEntryReachesDropped(const CookedManifest& record, Span<uint8> drop,
                               const CookedManifestEntry& entry) noexcept {
    for (const CookedManifestDependency& dependency : entry.dependencies) {
        if (dependency.kind == PackageDependencyKind::Hard &&
            RecordEntryDropped(record, drop, dependency.asset)) {
            return true;
        }
    }

    for (const CookedManifestBundle& bundle : entry.bundles) {
        for (const AssetId member : bundle.members) {
            if (RecordEntryDropped(record, drop, member)) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

usize DropCookRecordEntries(CookedManifest& record, Span<uint8> drop,
                            Array<uint8>& verified) noexcept {
    const usize count = record.entries.Size();
    // 고정점: 한 바퀴에 새로 뺀 것이 없을 때까지 되풀이한다(항목 수 바퀴 이하).
    bool changed = true;
    while (changed) {
        changed = false;
        for (usize at = 0; at < count; ++at) {
            if (drop[at] == 0 && RecordEntryReachesDropped(record, drop, record.entries[at])) {
                drop[at] = 1;
                changed = true;
            }
        }
    }

    const bool marked = !verified.IsEmpty();
    usize kept = 0;
    for (usize at = 0; at < count; ++at) {
        if (drop[at] != 0) {
            continue;
        }

        if (kept != at) {
            record.entries[kept] = Move(record.entries[at]);
            if (marked) {
                verified[kept] = verified[at];
            }
        }

        ++kept;
    }

    const usize removed = count - kept;
    if (removed != 0) {
        // 뒤 꼬리를 지운다(축소라 할당하지 않는다).
        (void)record.entries.TryRemoveAt(kept, removed);
        if (marked) {
            (void)verified.TryRemoveAt(kept, removed);
        }
    }

    return removed;
}

Result<void> AlignCookRecordHeader(CookedManifest& record, const CookedManifest& header) noexcept {
    if (auto assigned = record.profileId.TryAssign(header.profileId.View()); !assigned) {
        return assigned;
    }

    record.profileSettings = header.profileSettings;
    record.cookSettings = header.cookSettings;
    record.engineContentSettings = header.engineContentSettings;
    record.shaderSettings = header.shaderSettings;
    record.cookerVersion = header.cookerVersion;
    record.cookedBy = header.cookedBy;
    Allocator& allocator = record.entries.GetAllocator();
    Array<CookedManifestBackend> backends(allocator);
    if (auto reserved = backends.TryReserve(header.backends.Size()); !reserved) {
        return reserved;
    }

    for (const CookedManifestBackend& source : header.backends) {
        CookedManifestBackend copy(allocator);
        copy.preview = source.preview;
        if (auto assigned = copy.name.TryAssign(source.name.View()); !assigned) {
            return assigned;
        }

        if (auto reserved = copy.formats.TryReserve(source.formats.Size()); !reserved) {
            return reserved;
        }

        for (const String& format : source.formats) {
            String formatCopy(allocator);
            if (auto assigned = formatCopy.TryAssign(format.View()); !assigned) {
                return assigned;
            }

            (void)copy.formats.TryPushBack(Move(formatCopy));
        }

        (void)backends.TryPushBack(Move(copy));
    }

    record.backends = Move(backends);
    return Result<void>::Success();
}

} // namespace rocks::detail
