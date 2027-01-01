#include "EditorAssetSourceImpl.h"
#include "EditorSlotGeneration.h"

#include <AssetCooker/CookDerivedEdges.h>
#include <AssetDatabase/AssetIndex.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>
#include <Platform/Clock.h>

// 소스의 준비 기록·handle 테이블이다(Docs/Design/AssetSystem 22.4절 5 "AS5d2 세부" — AS5d2a).
namespace rocks {

namespace {

bool PrepareIdLess(AssetId left, AssetId right) noexcept {
    return GuidLess(left.value, right.value);
}

bool PrepareClosureHas(const EditorPrepareRecord& record, AssetId asset) noexcept {
    return algo::BinarySearch(record.closure.View(), asset, PrepareIdLess) != algo::NotFound;
}

LoadPriority PrepareHigher(LoadPriority left, LoadPriority right) noexcept {
    return static_cast<uint8>(left) >= static_cast<uint8>(right) ? left : right;
}

// 폐포 탐색이다: 셸 색인에서 뿌리부터 처리기 판정을 거친 Hard 의존(과 Follow한 Soft 의존)과
// (PrimaryAsset이면) bundle 구성원을 따라간다.
// 색인에서 찾을 수 없는 대상(없음·같은 id 둘)은 넣지 않는다(쿠킹 진단이 답한다).
class PrepareClosureWalk {
public:
    PrepareClosureWalk(EditorAssetSource::Impl& impl, Array<AssetId>& out) noexcept
        : impl_(impl), out_(out), targets_(impl.allocator), followed_(impl.allocator),
          queue_(impl.allocator) {
    }

    // rootId는 물은 id다(미리보기 사본이면 root의 id와 다르다).
    Result<void> Run(const AssetIndexEntry& root, AssetId rootId) noexcept {
        if (auto added = targets_.Add(rootId); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed = queue_.TryPushBack(Step{&root, rootId, true}); !pushed) {
            return pushed;
        }

        for (usize at = 0; at < queue_.Size(); ++at) {
            const Step step = queue_[at];
            const AssetIndexEntry& entry = *step.entry;
            if (step.isTarget) {
                if (auto pushed = out_.TryPushBack(step.asset); !pushed) {
                    return pushed;
                }

                if (auto followed = FollowBundles(entry); !followed) {
                    return followed;
                }
            }

            if (auto followed = FollowDependencies(entry); !followed) {
                return followed;
            }
        }

        algo::Sort(out_.View(), PrepareIdLess);
        return Result<void>::Success();
    }

private:
    // 폐포를 넓힐 에셋이다. 대상이 아니면 거쳐 가기만 한다(CookDependencyRule::Through).
    struct Step {
        const AssetIndexEntry* entry = nullptr;
        // 폐포에 적을 id다(미리보기 사본이면 entry의 id와 다르다).
        AssetId asset{};
        bool isTarget = false;
    };

    // entry의 의존을 따라간다. 거쳐 간 에셋이 뒤에 대상이 되어도 한 번만 한다.
    Result<void> FollowDependencies(const AssetIndexEntry& entry) noexcept {
        auto first = followed_.Add(entry.id);
        if (!first) {
            return Result<void>::Failure(first.Error());
        }

        if (first.Value() != InsertOutcome::Inserted) {
            return Result<void>::Success();
        }

        // 대상 계산(EditorSource 모드)과 같은 판정이다 — Skip한 Hard는 빠지고 Follow한 Soft는
        // 따라간다(AssetSystem 10.2절 "IG1c1 개정").
        auto classifier = FindCookDependencyClassifier(impl_.config.processors, entry);
        if (!classifier) {
            return Result<void>::Failure(classifier.Error());
        }

        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            const CookDependencyReach reach = CookDependencyFollowed(
                classifier.Value(), &impl_.profile, entry, dependency, false, impl_.config.index);
            if (reach == CookDependencyReach::None) {
                continue;
            }

            if (auto visited = Visit(dependency.asset, reach == CookDependencyReach::Target);
                !visited) {
                return visited;
            }
        }

        // 선언한 파생 에셋은 Hard 의존과 같다(24.5절). 풀리지 않은 것은 쿠킹 진단이 답한다.
        const CookDerivedEdges declared(*impl_.config.index, impl_.config.processors,
                                        &impl_.profile);
        if (auto visited = declared.ForEach(
                entry.id, [&](AssetId derived) noexcept { return Visit(derived, true); });
            !visited) {
            return visited;
        }

        return classifier.Value() != nullptr ? FollowAdded(*classifier.Value(), entry)
                                             : Result<void>::Success();
    }

    // 처리기가 entry에 더하는 Hard 의존을 따라간다(대상 계산과 같다).
    Result<void> FollowAdded(const CookProcessor& processor,
                             const AssetIndexEntry& entry) noexcept {
        Array<AssetId> added(impl_.allocator);
        if (auto collected = CollectAddedCookDependencies(*impl_.config.processors, processor,
                                                          entry, *impl_.config.index, added);
            !collected) {
            return collected;
        }

        for (const AssetId asset : added) {
            if (auto visited = Visit(asset, true); !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    Result<void> FollowBundles(const AssetIndexEntry& entry) noexcept {
        auto primary = impl_.judge.Judge(entry);
        if (!primary) {
            return Result<void>::Failure(primary.Error());
        }

        if (!primary.Value()) {
            return Result<void>::Success();
        }

        // 형식이 틀린 태그는 건너뛴다(쿠킹이 CorruptPackage로 Failed).
        Array<CookTargetBundle> bundles(impl_.allocator);
        if (auto collected = CollectCookBundles(impl_.allocator, entry, bundles); !collected) {
            return collected;
        }

        for (const CookTargetBundle& bundle : bundles) {
            for (const AssetId member : bundle.members) {
                if (auto visited = Visit(member, true); !visited) {
                    return visited;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Visit(AssetId asset, bool isTarget) noexcept {
        if (targets_.Contains(asset) || (!isTarget && followed_.Contains(asset))) {
            return Result<void>::Success();
        }

        if (isTarget) {
            if (auto added = targets_.Add(asset); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        auto found = detail::FindEditorSourceEntry(impl_, asset);
        if (!found) {
            return Result<void>::Success();
        }

        return queue_.TryPushBack(Step{found.Value().entry, asset, isTarget});
    }

    EditorAssetSource::Impl& impl_;
    Array<AssetId>& out_;
    HashSet<AssetId, SeededHash<AssetId>> targets_;
    // 의존을 이미 따라간 에셋이다.
    HashSet<AssetId, SeededHash<AssetId>> followed_;
    Array<Step> queue_;
};

// 붙을 Pending 기록이다(폐포에 asset이 든 것 중 Begin 순번이 가장 이른 것 — 없으면 null). 일에
// 있는 기록(cooking·abandoned)에는 붙지 않는다(새 판은 새 기록이 쿠킹한다 — 22.4.2 5).
EditorPrepareRecord* FindPrepareRecordFor(EditorAssetSource::Impl& impl, AssetId asset,
                                          uint32& index) noexcept {
    EditorPrepareRecord* best = nullptr;
    for (usize at = 0; at < impl.records.Size(); ++at) {
        EditorPrepareRecord& record = impl.records[at];
        if (!record.live || record.state != EditorPrepareRecordState::Pending || record.cooking ||
            record.abandoned || !PrepareClosureHas(record, asset)) {
            continue;
        }

        if (best == nullptr || record.sequence < best->sequence) {
            best = &record;
            index = static_cast<uint32>(at);
        }
    }

    return best;
}

// 칸 하나를 더 쓸 용량을 잡는다(테이블과 빈 칸 목록 — 빈 칸 목록은 칸 수만큼이라 놓기가 할당하지
// 않는다). 테이블이 uint32 번호를 넘으면 CapacityExceeded다.
template <typename Slot>
Result<void> ReservePrepareSlot(Array<Slot>& table, Array<uint32>& free) noexcept {
    if (!free.IsEmpty()) {
        return Result<void>::Success();
    }

    if (table.Size() >= static_cast<usize>(NumericLimits<uint32>::Max())) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = table.TryReserve(table.Size() + 1); !reserved) {
        return reserved;
    }

    return free.TryReserve(table.Size() + 1);
}

const EditorPrepareHandleSlot& RequirePrepareHandle(const EditorAssetSource::Impl& impl,
                                                    const EditorAssetSourceClient& client,
                                                    AssetPrepareHandle handle) noexcept {
    detail::RequireEditorSourceThread(impl);
    if (handle.index >= impl.handles.Size()) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSourceClient got an unknown prepare handle");
    }

    const EditorPrepareHandleSlot& slot = impl.handles[handle.index];
    if (!slot.live || slot.generation != handle.generation || slot.client != &client) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSourceClient got an unknown prepare handle");
    }

    return slot;
}

// 기록 우선순위를 남은 handle의 최댓값으로 다시 정한다.
void RecomputePreparePriority(EditorAssetSource::Impl& impl, uint32 index) noexcept {
    LoadPriority highest = LoadPriority::Low;
    for (const EditorPrepareHandleSlot& slot : impl.handles) {
        if (slot.live && slot.record == index) {
            highest = PrepareHigher(highest, slot.priority);
        }
    }

    impl.records[index].priority = highest;
}

} // namespace

namespace detail {

bool OnEditorSourceThread(const EditorAssetSource::Impl& impl) noexcept {
    return platform::CurrentThreadId() == impl.ownerThread;
}

void RequireEditorSourceThread(const EditorAssetSource::Impl& impl) noexcept {
    if (!OnEditorSourceThread(impl)) {
        Log::Fatal(LogEditorAssetSource, "EditorAssetSource used from another thread");
    }
}

Result<AssetPrepareHandle> BeginEditorPrepare(EditorAssetSource::Impl& impl,
                                              const EditorAssetSourceClient& client, AssetId asset,
                                              LoadPriority priority) noexcept {
    if (!OnEditorSourceThread(impl)) {
        return Result<AssetPrepareHandle>::Failure(ErrorCode::WrongThread);
    }

    if (impl.inListener) {
        return Result<AssetPrepareHandle>::Failure(ErrorCode::WrongContext);
    }

    // 범위 밖 값은 우선순위 비교를 흐리므로 받지 않는다.
    if (static_cast<uint32>(priority) >= LoadPriorityCount) {
        return Result<AssetPrepareHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (impl.broken != ErrorCode::None) {
        return Result<AssetPrepareHandle>::Failure(impl.broken);
    }

    if (auto refreshed = impl.derived.Refresh(); !refreshed) {
        return Result<AssetPrepareHandle>::Failure(refreshed.Error());
    }

    auto found = detail::FindEditorSourceEntry(impl, asset);
    if (!found) {
        return Result<AssetPrepareHandle>::Failure(found.Error());
    }

    auto editorOnly = IsCookEditorOnlyType(*impl.config.types, found.Value().entry->type);
    if (!editorOnly) {
        return Result<AssetPrepareHandle>::Failure(editorOnly.Error());
    }

    if (editorOnly.Value()) {
        return Result<AssetPrepareHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = ReservePrepareSlot(impl.handles, impl.freeHandles); !reserved) {
        return Result<AssetPrepareHandle>::Failure(reserved.Error());
    }

    uint32 recordIndex = 0;
    EditorPrepareRecord* record = FindPrepareRecordFor(impl, asset, recordIndex);
    if (record == nullptr) {
        EditorPrepareRecord created(impl.allocator);
        PrepareClosureWalk walk(impl, created.closure);
        if (auto walked = walk.Run(*found.Value().entry, asset); !walked) {
            return Result<AssetPrepareHandle>::Failure(walked.Error());
        }

        if (auto reserved = ReservePrepareSlot(impl.records, impl.freeRecords); !reserved) {
            return Result<AssetPrepareHandle>::Failure(reserved.Error());
        }

        created.live = true;
        created.root = asset;
        created.priority = priority;
        created.sequence = impl.nextSequence++;
        if (impl.freeRecords.IsEmpty()) {
            recordIndex = static_cast<uint32>(impl.records.Size());
            (void)impl.records.TryPushBack(Move(created));
        } else {
            recordIndex = impl.freeRecords.TryPopBack().Value();
            impl.records[recordIndex] = Move(created);
        }

        record = &impl.records[recordIndex];
    } else {
        record->priority = PrepareHigher(record->priority, priority);
    }

    uint32 handleIndex = 0;
    if (impl.freeHandles.IsEmpty()) {
        handleIndex = static_cast<uint32>(impl.handles.Size());
        (void)impl.handles.TryPushBack(EditorPrepareHandleSlot{});
    } else {
        handleIndex = impl.freeHandles.TryPopBack().Value();
    }

    EditorPrepareHandleSlot& slot = impl.handles[handleIndex];
    const uint32 generation = NextEditorSlotGeneration(slot.generation);
    slot = EditorPrepareHandleSlot{};
    slot.generation = generation;
    slot.live = true;
    slot.client = &client;
    slot.record = recordIndex;
    slot.asset = asset;
    slot.priority = priority;
    ++record->handles;
    return Result<AssetPrepareHandle>::Success(AssetPrepareHandle{handleIndex, generation});
}

Result<void> SetEditorPreparePriority(EditorAssetSource::Impl& impl,
                                      const EditorAssetSourceClient& client,
                                      AssetPrepareHandle handle, LoadPriority priority) noexcept {
    const uint32 recordIndex = RequirePrepareHandle(impl, client, handle).record;
    if (impl.inListener) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (static_cast<uint32>(priority) >= LoadPriorityCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    impl.handles[handle.index].priority = priority;
    RecomputePreparePriority(impl, recordIndex);
    return Result<void>::Success();
}

void LogEditorHandleFailures(EditorAssetSource::Impl& impl, uint32 record) noexcept {
    for (usize at = 0; at < impl.handles.Size(); ++at) {
        const EditorPrepareHandleSlot& failed = impl.handles[at];
        if (!failed.live || failed.record != record || failed.error == ErrorCode::None ||
            failed.error == ErrorCode::Cancelled || failed.diagnostic.reported) {
            continue;
        }

        const AssetId asset = failed.asset;
        const ErrorCode error = failed.error;
        Log::Error(LogEditorAssetSource,
                   "Editor source preparation of {Asset} failed: {Error} ({Code})", asset,
                   ErrorCodeName(error), AssetDiagnosticName(failed.diagnostic.code));
        // 같은 에셋을 기다린 handle은 같은 실패다.
        for (usize same = at; same < impl.handles.Size(); ++same) {
            EditorPrepareHandleSlot& slot = impl.handles[same];
            if (slot.live && slot.record == record && slot.asset == asset && slot.error == error) {
                slot.diagnostic.reported = true;
            }
        }
    }
}

AssetPrepareStatus EditorPrepareStatus(const EditorAssetSource::Impl& impl,
                                       const EditorAssetSourceClient& client,
                                       AssetPrepareHandle handle) noexcept {
    const EditorPrepareHandleSlot& slot = RequirePrepareHandle(impl, client, handle);
    AssetPrepareStatus status;
    if (slot.error != ErrorCode::None) {
        status.state = AssetPrepareState::Failed;
        status.error = slot.error;
        status.diagnostic = slot.diagnostic;
        return status;
    }

    const EditorPrepareRecord& record = impl.records[slot.record];
    if (record.state == EditorPrepareRecordState::Failed) {
        status.state = AssetPrepareState::Failed;
        status.error = record.error;
        status.diagnostic = record.diagnostic;
    } else if (slot.ready) {
        status.state = AssetPrepareState::Ready;
    }

    return status;
}

void ReleaseEditorPrepare(EditorAssetSource::Impl& impl, const EditorAssetSourceClient& client,
                          AssetPrepareHandle handle) noexcept {
    RequireEditorSourceThread(impl);
    RequireOutsideEditorListener(impl);
    const uint32 recordIndex = RequirePrepareHandle(impl, client, handle).record;
    EditorPrepareHandleSlot& slot = impl.handles[handle.index];
    slot.live = false;
    slot.client = nullptr;
    // 용량은 Begin이 잡았다(빈 칸 목록은 칸 수만큼).
    (void)impl.freeHandles.TryPushBack(handle.index);
    EditorPrepareRecord& record = impl.records[recordIndex];
    --record.handles;
    if (record.handles != 0) {
        RecomputePreparePriority(impl, recordIndex);
        return;
    }

    // 일에 있으면 취소를 요청하고 칸은 거둘 때 놓는다(Release는 기다리지 않는다 — 22.4.2 5).
    if (record.cooking) {
        AbandonEditorRecord(impl, record);
        return;
    }

    // 붙은 handle이 모두 놓였다 — 기록을 버린다(쿠킹 전이면 쿠킹하지 않는다).
    record = EditorPrepareRecord(impl.allocator);
    (void)impl.freeRecords.TryPushBack(recordIndex);
}

usize CountEditorClientHandles(const EditorAssetSource::Impl& impl,
                               const EditorAssetSourceClient& client) noexcept {
    usize count = 0;
    for (const EditorPrepareHandleSlot& slot : impl.handles) {
        if (slot.live && slot.client == &client) {
            ++count;
        }
    }

    return count;
}

void DescribeEditorPrepareTables(const EditorAssetSource::Impl& impl,
                                 EditorAssetSourceStats& out) noexcept {
    out = impl.totals;
    out.clients = impl.clients.Size();
    out.listeners = impl.listenerOrder.Size();
    out.preparing = impl.job.active;
    out.derivedRecipes = impl.derived.RecipeCount();
    out.derivedUses = impl.derived.UseCount();
    out.handles = 0;
    out.pendingRecords = 0;
    out.cookedRecords = 0;
    out.failedRecords = 0;
    for (const EditorPrepareHandleSlot& slot : impl.handles) {
        if (slot.live) {
            ++out.handles;
        }
    }

    for (const EditorPrepareRecord& record : impl.records) {
        // 놓인 일의 기록은 handle이 없다(거둘 때 칸을 놓는다).
        if (!record.live || record.abandoned) {
            continue;
        }

        switch (record.state) {
        case EditorPrepareRecordState::Pending:
            ++out.pendingRecords;
            break;
        case EditorPrepareRecordState::Cooked:
            ++out.cookedRecords;
            break;
        case EditorPrepareRecordState::Failed:
            ++out.failedRecords;
            break;
        }
    }
}

} // namespace detail

} // namespace rocks
