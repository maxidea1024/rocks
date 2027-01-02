#include <EditorBackend/WorldEditing/PlacedPrefabListing.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlacedPrefabListingRecord.h"
#include "PlacedPrefabLookup.h"
#include "ReservedRecord.h"
#include "StructuralEntry.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

using detail::PlacedPrefabListingRecord;
using detail::PlacedPrefabServices;
using detail::PlacedPrefabTarget;
using detail::ReservedRecord;

namespace {

// keys의 이름(label)이나 폴더(folders, keys와 같은 차례)를 바꾸고 기록한다. 쓰지 않는 쪽은 null과
// 빈 목록이다.
Result<void> ChangeListing(TransactionHistory& history, World& world, Span<const Guid> keys,
                           const StringView* label, Span<const Guid> folders) noexcept {
    auto entered = detail::EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (keys.IsEmpty() || (label == nullptr && keys.Size() != folders.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PlacedPrefabServices services = detail::FindPlacedPrefabServices(world);
    if (!services.IsValid()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Allocator& allocator = history.GetAllocator();
    Array<PlacedPrefabTarget> targets(allocator);
    if (auto found = detail::FindPlacedTargets(world, services, keys, targets); !found) {
        return found;
    }

    auto made =
        UniquePtr<PlacedPrefabListingRecord>::TryMake(allocator, allocator, world, services);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    PlacedPrefabListingRecord& record = *made.Value();
    for (usize index = 0; index < targets.Size(); ++index) {
        PackageDirtyState state;
        if (history.FindPackageState(targets[index].level, state) && state.readOnly) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const Guid* folder = label == nullptr ? &folders[index] : nullptr;
        if (auto added = record.Add(targets[index], label, folder); !added) {
            return added;
        }
    }

    if (record.Count() == 0) {
        return Result<void>::Success();
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    if (auto applied = record.Apply(false); !applied) {
        (void)record.Apply(true);
        return applied;
    }

    if (entered.Value()) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        auto recorded = reservation.Record(step);
        if (!recorded) {
            Log::Warning(LogEditorBackend,
                         "Changing the name or folder of {Count} prefab instance(s) could not be "
                         "recorded ({Error}); it is changed back",
                         keys.Size(), ErrorCodeName(recorded.Error()));
            (void)record.Apply(true);
        }

        return recorded;
    }

    // 기록 없는 편집 구간 안이면 알리지 않는다(RocksStrata 40장 40.17절 2).
    if (!history.IsUnrecordedOpen()) {
        Log::Warning(LogEditorBackend,
                     "The name or folder of {Count} prefab instance(s) was changed outside a "
                     "transaction; the change cannot be undone",
                     record.Count());
    }

    history.MarkStepPackages(record);
    history.NoteUnrecorded();
    return Result<void>::Success();
}

} // namespace

Result<void> SetPlacedPrefabLabelRecorded(TransactionHistory& history, World& world,
                                          const Guid& key, StringView label) noexcept {
    if (label.ByteCount() > Actor::MaxLabelBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ChangeListing(history, world, Span<const Guid>(&key, 1), &label, {});
}

Result<void> SetPlacedPrefabFolderRecorded(TransactionHistory& history, World& world,
                                           Span<const Guid> keys,
                                           Span<const Guid> folders) noexcept {
    return ChangeListing(history, world, keys, nullptr, folders);
}

Result<void> ReadPlacedPrefabLabel(World& world, const Guid& key, String& out) noexcept {
    const PlacedPrefabServices services = detail::FindPlacedPrefabServices(world);
    if (!services.IsValid()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Array<PlacedPrefabTarget> targets(out.GetAllocator());
    if (auto found = detail::FindPlacedTargets(world, services, Span<const Guid>(&key, 1), targets);
        !found) {
        return found;
    }

    detail::PlacedPrefabListing listing(out.GetAllocator());
    if (auto read = detail::ReadPlacedListing(world, services, targets[0], listing); !read) {
        return read;
    }

    return out.TryAssign(listing.label.View());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
