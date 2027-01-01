#include "EditorAssetSourceImpl.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <string.h>

// client Pump와 넘기기다(Docs/Design/AssetSystem 22.4절 5 "넘기기"·"AS5d3 세부").
namespace rocks {

namespace {

bool DeliverEntryIdLess(const CookedManifestEntry& entry, AssetId asset) noexcept {
    return GuidLess(entry.asset.value, asset.value);
}

// entry가 target을 Hard 의존이나 bundle 구성원으로 가리키는지다.
bool DeliverEntryReferences(const CookedManifestEntry& entry, AssetId target) noexcept {
    for (const CookedManifestDependency& dependency : entry.dependencies) {
        if (dependency.kind == PackageDependencyKind::Hard && dependency.asset == target) {
            return true;
        }
    }

    for (const CookedManifestBundle& bundle : entry.bundles) {
        for (const AssetId member : bundle.members) {
            if (member == target) {
                return true;
            }
        }
    }

    return false;
}

// 복사본에서 asset 칸이다(없으면 algo::NotFound).
usize DeliveredPosition(Span<const CookedManifestEntry> delivered, AssetId asset) noexcept {
    const usize at = algo::LowerBound(delivered, asset, &DeliverEntryIdLess);
    return at < delivered.Size() && delivered[at].asset == asset ? at : algo::NotFound;
}

AssetDiagnostic DeliverDiagnostic(ErrorCode error, AssetDiagnosticCode code, AssetId asset,
                                  AssetId related) noexcept {
    AssetDiagnostic diagnostic{};
    diagnostic.code = code;
    diagnostic.error = error;
    diagnostic.asset = asset;
    diagnostic.related = related;
    return diagnostic;
}

// 넘기기를 기다리는 이 client handle을 모두 실패로 둔다(handle 실패 — 기록은 그대로).
void FailDeliverHandles(EditorAssetSource::Impl& impl, const EditorAssetSourceClient& client,
                        uint32 record, ErrorCode error,
                        const AssetDiagnostic& diagnostic) noexcept {
    for (EditorPrepareHandleSlot& slot : impl.handles) {
        if (detail::EditorHandleWaiting(slot, client, record)) {
            slot.error = error;
            slot.diagnostic = diagnostic;
        }
    }

    detail::LogEditorHandleFailures(impl, record);
}

// 넘기기를 기다리는 이 client handle을 모두 Ready로 둔다.
void ReadyDeliverHandles(EditorAssetSource::Impl& impl, const EditorAssetSourceClient& client,
                         uint32 record) noexcept {
    for (EditorPrepareHandleSlot& slot : impl.handles) {
        if (detail::EditorHandleWaiting(slot, client, record)) {
            slot.ready = true;
        }
    }
}

enum class DeliverStep : uint8 {
    // 판정을 마쳤다(sink를 바꿀 수 있다).
    Planned,
    // Draining이라 이 기록의 넘기기를 미룬다.
    Deferred
};

// 경로 제외를 직접 받은 까닭(R 항목의 막힘 종류 — Warning 문구)이다.
enum class DeliverBlock : uint8 {
    // 직접 받지 않았다(남았거나 전이 제외).
    None,
    // R 항목이 Held다.
    Held,
    // R 항목이 B에서 빠졌다(옛 판이 sink에 남는다).
    Excluded,
    // R 항목이 이 기록보다 늦게 쿠킹해 넘긴 판이다.
    Newer
};

bool DeliverIdLess(AssetId left, AssetId right) noexcept {
    return GuidLess(left.value, right.value);
}

// 정렬된 ids에 asset이 있는지다.
bool DeliverSortedHas(Span<const AssetId> ids, AssetId asset) noexcept {
    const usize at = algo::LowerBound(ids, asset, &DeliverIdLess);
    return at < ids.Size() && ids[at] == asset;
}

// 넘기기를 마친 기록의 결과 항목 중 sink·복사본과 같아 뺀 것의 복사본 순번을 이 기록 순번까지
// 올린다(그 사이 쿠킹한 옛 판이 나중에 넘어와도 덮지 않게 — 할당 없음).
void RaiseDeliveredOrders(const EditorPrepareRecord& record, const AssetEntrySink& sink,
                          Span<const CookedManifestEntry> delivered, Span<uint64> order) noexcept {
    for (const CookedManifestEntry& entry : record.entries) {
        const usize at = DeliveredPosition(delivered, entry.asset);
        if (at == algo::NotFound || order[at] >= record.cookSequence ||
            !SameCookedManifestEntry(delivered[at], entry)) {
            continue;
        }

        const CookedManifestEntry* current = sink.FindEntry(entry.asset);
        if (current != nullptr && SameCookedManifestEntry(*current, entry)) {
            order[at] = record.cookSequence;
        }
    }
}

// 기록 하나의 넘기기 판정이다(넘기기 한 번 1–3). sink는 바꾸지 않는다.
class DeliverPlan {
public:
    DeliverPlan(Allocator& allocator, const EditorPrepareRecord& record, AssetEntrySink& sink,
                Span<const CookedManifestEntry> delivered, Span<const uint64> order) noexcept
        : batch(allocator), holders(allocator), blockers(allocator), direct(allocator),
          heldWarnings(allocator), removes(allocator), origins(allocator), removeSet(allocator),
          record_(record), sink_(sink), delivered_(delivered), order_(order) {
    }

    Result<DeliverStep> Run() noexcept {
        auto classified = Classify();
        if (!classified || classified.Value() == DeliverStep::Deferred) {
            return classified;
        }

        for (usize at = 0; at < batch.Size(); ++at) {
            const CookedManifestEntry& entry = Entry(at);
            const AssetId holder = sink_.FindEntryByPathKey(entry.pathHint.View());
            holders[at] = holder == entry.asset ? AssetId{} : holder;
        }

        return Resolve();
    }

    const CookedManifestEntry& Entry(usize position) const noexcept {
        return record_.entries[batch[position]];
    }

    // B에서 asset의 칸이다(없으면 algo::NotFound).
    usize BatchPosition(AssetId asset) const noexcept {
        const usize at =
            algo::LowerBound(batch.View(), asset, [this](uint32 index, AssetId key) noexcept {
                return GuidLess(record_.entries[index].asset.value, key.value);
            });
        return at < batch.Size() && Entry(at).asset == asset ? at : algo::NotFound;
    }

    bool Kept(usize position) const noexcept {
        return blockers[position].IsNull();
    }

    usize KeptCount() const noexcept {
        usize kept = 0;
        for (usize at = 0; at < batch.Size(); ++at) {
            if (Kept(at)) {
                ++kept;
            }
        }

        return kept;
    }

    // B: 올릴 결과 항목 번호(id 오름차순)다. 칸마다 경로 holder(없으면 null), 경로 제외의 blocker
    // (null이면 남음), 경로 제외를 직접 받은 까닭(Warning)을 둔다.
    Array<uint32> batch;
    Array<AssetId> holders;
    Array<AssetId> blockers;
    Array<DeliverBlock> direct;
    // Held라 빼면서 cookKey가 달라 Warning할 결과 항목 번호다.
    Array<uint32> heldWarnings;
    // R: remove id와 원인 B 칸(더한 순서)이고, removeSet은 같은 id의 오름차순이다(찾기·sink
    // remove).
    Array<AssetId> removes;
    Array<uint32> origins;
    Array<AssetId> removeSet;

private:
    // 1: 결과 항목을 sink와 대조해 B를 만든다.
    Result<DeliverStep> Classify() noexcept {
        const usize count = record_.entries.Size();
        if (auto reserved = ReserveBatch(count); !reserved) {
            return Result<DeliverStep>::Failure(reserved.Error());
        }

        for (usize at = 0; at < count; ++at) {
            const CookedManifestEntry& entry = record_.entries[at];
            const CookedManifestEntry* current = sink_.FindEntry(entry.asset);
            if (current != nullptr && (NewerDelivered(entry.asset, *current) ||
                                       SameCookedManifestEntry(*current, entry))) {
                continue;
            }

            const AssetEntryReplaceState state = sink_.EntryReplaceState(entry.asset);
            if (state == AssetEntryReplaceState::Draining) {
                return Result<DeliverStep>::Success(DeliverStep::Deferred);
            }

            const uint32 index = static_cast<uint32>(at);
            if (state == AssetEntryReplaceState::Held) {
                if (current != nullptr && !(current->cookKey == entry.cookKey)) {
                    (void)heldWarnings.TryPushBack(index);
                }

                continue;
            }

            (void)batch.TryPushBack(index);
            (void)holders.TryPushBack(AssetId{});
            (void)blockers.TryPushBack(AssetId{});
            (void)direct.TryPushBack(DeliverBlock::None);
        }

        return Result<DeliverStep>::Success(DeliverStep::Planned);
    }

    Result<void> ReserveBatch(usize count) noexcept {
        if (auto reserved = batch.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = holders.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = blockers.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = direct.TryReserve(count); !reserved) {
            return reserved;
        }

        return heldWarnings.TryReserve(count);
    }

    // 복사본에 asset이 이 기록보다 늦은 쿠킹 순번으로 있고 sink 칸이 그 복사본과 같은지다(더 새
    // 판이 이미 넘어갔다).
    bool NewerDelivered(AssetId asset, const CookedManifestEntry& current) const noexcept {
        const usize at = DeliveredPosition(delivered_, asset);
        return at != algo::NotFound && order_[at] > record_.cookSequence &&
               SameCookedManifestEntry(delivered_[at], current);
    }

    // 2: B 칸이 경로 충돌인지다(holder가 있고 B에 없거나 B에서 빠졌다).
    bool Conflicts(usize position) const noexcept {
        if (!Kept(position) || holders[position].IsNull()) {
            return false;
        }

        const usize holder = BatchPosition(holders[position]);
        return holder == algo::NotFound || !Kept(holder);
    }

    bool Removing(AssetId asset) const noexcept {
        return DeliverSortedHas(removeSet.View(), asset);
    }

    Result<void> AddRemove(AssetId asset, uint32 origin) noexcept {
        if (auto pushed = removes.TryPushBack(asset); !pushed) {
            return pushed;
        }

        if (auto pushed = origins.TryPushBack(origin); !pushed) {
            return pushed;
        }

        const usize at = algo::LowerBound(removeSet.View(), asset, &DeliverIdLess);
        return removeSet.TryInsert(asset, at);
    }

    // R 항목 id가 이 기록보다 늦게 쿠킹해 넘긴 판이고 sink 칸이 그 복사본과 같은지다.
    bool NewerRemove(AssetId asset) const noexcept {
        const CookedManifestEntry* current = sink_.FindEntry(asset);
        return current != nullptr && NewerDelivered(asset, *current);
    }

    // R을 만든다: 충돌 holder들과, 복사본 중 R을 가리키고 B에 남지 않은 항목(전이 — sink 칸이 그
    // 복사본과 같을 때만).
    Result<void> CollectRemoves() noexcept {
        removes.Clear();
        origins.Clear();
        removeSet.Clear();
        for (usize at = 0; at < batch.Size(); ++at) {
            if (Conflicts(at) && !Removing(holders[at])) {
                if (auto added = AddRemove(holders[at], static_cast<uint32>(at)); !added) {
                    return added;
                }
            }
        }

        for (usize at = 0; at < removes.Size(); ++at) {
            const AssetId target = removes[at];
            for (const CookedManifestEntry& copy : delivered_) {
                if (Removing(copy.asset) || !DeliverEntryReferences(copy, target)) {
                    continue;
                }

                const usize position = BatchPosition(copy.asset);
                if (position != algo::NotFound && Kept(position)) {
                    continue;
                }

                const CookedManifestEntry* current = sink_.FindEntry(copy.asset);
                if (current == nullptr || !SameCookedManifestEntry(*current, copy)) {
                    continue;
                }

                if (auto added = AddRemove(copy.asset, origins[at]); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // B에서 빠진 항목 중 sink에 없는 것을 가리키는 B 항목도 뺀다(Hard 대상 불변식 — 할당 없음).
    void SpreadExclusions() noexcept {
        bool grew = true;
        while (grew) {
            grew = false;
            for (usize at = 0; at < batch.Size(); ++at) {
                if (!Kept(at)) {
                    continue;
                }

                const AssetId cause = ExcludedTargetOf(Entry(at));
                if (!cause.IsNull()) {
                    blockers[at] = cause;
                    grew = true;
                }
            }
        }
    }

    // entry가 가리키는 대상 중 B에서 빠졌고 sink에 없는 것의 blocker다(없으면 null).
    AssetId ExcludedTargetOf(const CookedManifestEntry& entry) const noexcept {
        for (const CookedManifestDependency& dependency : entry.dependencies) {
            if (dependency.kind != PackageDependencyKind::Hard) {
                continue;
            }

            const AssetId blocker = ExcludedBlocker(dependency.asset);
            if (!blocker.IsNull()) {
                return blocker;
            }
        }

        for (const CookedManifestBundle& bundle : entry.bundles) {
            for (const AssetId member : bundle.members) {
                const AssetId blocker = ExcludedBlocker(member);
                if (!blocker.IsNull()) {
                    return blocker;
                }
            }
        }

        return AssetId{};
    }

    AssetId ExcludedBlocker(AssetId target) const noexcept {
        const usize position = BatchPosition(target);
        if (position == algo::NotFound || Kept(position) || sink_.FindEntry(target) != nullptr) {
            return AssetId{};
        }

        return blockers[position];
    }

    // 3: 경로 충돌의 고정점이다. 바퀴마다 충돌 판정과 R을 다시 하고, 막힌 R 항목의 원인 b를 뺀다.
    Result<DeliverStep> Resolve() noexcept {
        bool any = false;
        for (const AssetId holder : holders) {
            any = any || !holder.IsNull();
        }

        if (!any) {
            return Result<DeliverStep>::Success(DeliverStep::Planned);
        }

        for (;;) {
            if (auto collected = CollectRemoves(); !collected) {
                return Result<DeliverStep>::Failure(collected.Error());
            }

            bool changed = false;
            for (usize at = 0; at < removes.Size(); ++at) {
                const AssetId id = removes[at];
                const AssetEntryReplaceState state = sink_.EntryReplaceState(id);
                if (state == AssetEntryReplaceState::Draining) {
                    return Result<DeliverStep>::Success(DeliverStep::Deferred);
                }

                // 막힘: Held이거나, B에서 빠져 옛 판이 남는다고 보고 B 안 참조자를 남긴 항목이거나,
                // 이 기록보다 늦게 쿠킹해 넘긴 판(새 판 보호)이다.
                const uint32 origin = origins[at];
                if (!Kept(origin)) {
                    continue;
                }

                const usize position = BatchPosition(id);
                DeliverBlock block = DeliverBlock::None;
                if (state == AssetEntryReplaceState::Held) {
                    block = DeliverBlock::Held;
                } else if (position != algo::NotFound && !Kept(position)) {
                    block = DeliverBlock::Excluded;
                } else if (NewerRemove(id)) {
                    block = DeliverBlock::Newer;
                }

                if (block == DeliverBlock::None) {
                    continue;
                }

                blockers[origin] = id;
                direct[origin] = block;
                changed = true;
            }

            if (!changed) {
                return Result<DeliverStep>::Success(DeliverStep::Planned);
            }

            SpreadExclusions();
        }
    }

    const EditorPrepareRecord& record_;
    AssetEntrySink& sink_;
    Span<const CookedManifestEntry> delivered_;
    Span<const uint64> order_;
};

bool DeliverEntryPointerLess(const CookedManifestEntry* left,
                             const CookedManifestEntry* right) noexcept {
    return GuidLess(left->asset.value, right->asset.value);
}

// 이번 넘기기가 덮거나 remove할 복사본 수다(listener removed — 옮겨 둘 배열의 크기).
usize CountReplacedCopies(const DeliverPlan& plan,
                          Span<const CookedManifestEntry> delivered) noexcept {
    usize count = 0;
    for (const AssetId removed : plan.removeSet) {
        if (DeliveredPosition(delivered, removed) != algo::NotFound) {
            ++count;
        }
    }

    for (usize at = 0; at < plan.batch.Size(); ++at) {
        if (plan.Kept(at) && DeliveredPosition(delivered, plan.Entry(at).asset) != algo::NotFound) {
            ++count;
        }
    }

    return count;
}

bool HeldWarningLess(AssetId leftAsset, const ContentHash& leftKey, AssetId rightAsset,
                     const ContentHash& rightKey) noexcept {
    if (!(leftAsset == rightAsset)) {
        return GuidLess(leftAsset.value, rightAsset.value);
    }

    return memcmp(leftKey.bytes, rightKey.bytes, ContentHash::Bytes) < 0;
}

} // namespace

Result<void> EditorAssetSourceClient::Pump(AssetEntrySink& sink, AssetPrepareWork work) noexcept {
    EditorAssetSource::Impl& impl = *source_;
    if (!detail::OnEditorSourceThread(impl)) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl.inListener) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (work != AssetPrepareWork::Deliver && work != AssetPrepareWork::CookAndDeliver) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 끝난 일을 먼저 거둔다(두 work 모두 — Deliver는 기다리지 않는다, 22.4.2 5). 닫기 오류면 고장
    // 상태이고 넘긴 뒤 그 오류다.
    Result<void> outcome = detail::HarvestDoneEditorJob(impl);
    // 고장 상태면 쿠킹하지 않고, 이미 쿠킹한 기록을 넘긴 뒤 그 오류다(도착 경로와 상관없이 같은
    // 결과 — AS5d3 세부).
    if (work == AssetPrepareWork::CookAndDeliver) {
        for (;;) {
            // 일이 있으면 끝을 기다려 거둔다(그 client의 기록이든 다른 기록이든 — 22.4.2 5).
            // 실패는 고장 상태다(아래에서 그 오류).
            (void)detail::FinishEditorJob(impl);
            if (impl.broken != ErrorCode::None) {
                break;
            }

            uint32 best = 0;
            bool found = false;
            for (const EditorPrepareHandleSlot& slot : impl.handles) {
                if (!slot.live || slot.client != this) {
                    continue;
                }

                // 위에서 일을 거뒀으므로 cooking 기록은 없다(건너뛰기는 안전망이다).
                const EditorPrepareRecord& record = impl.records[slot.record];
                if (record.state != EditorPrepareRecordState::Pending || record.cooking) {
                    continue;
                }

                const bool higher = !found || record.priority > impl.records[best].priority ||
                                    (record.priority == impl.records[best].priority &&
                                     record.sequence < impl.records[best].sequence);
                if (higher) {
                    best = slot.record;
                    found = true;
                }
            }

            if (!found) {
                break;
            }

            // 실패는 원천 고장뿐이다 — 고장 처리가 남은 Pending 기록을 Failed로 바꿨다.
            (void)detail::CookEditorRecord(impl, best);
            if (impl.records[best].state == EditorPrepareRecordState::Pending) {
                Log::Fatal(detail::LogEditorAssetSource,
                           "EditorAssetSource left a cooked record pending");
            }
        }

        if (impl.broken != ErrorCode::None) {
            outcome = Result<void>::Failure(impl.broken);
        }
    }

    DeliverAll(sink);
    return outcome;
}

void EditorAssetSourceClient::DeliverAll(AssetEntrySink& sink) noexcept {
    EditorAssetSource::Impl& impl = *source_;
    uint64 next = 0;
    for (;;) {
        uint32 best = 0;
        bool found = false;
        for (const EditorPrepareHandleSlot& slot : impl.handles) {
            if (!detail::EditorHandleWaiting(slot, *this, slot.record)) {
                continue;
            }

            const EditorPrepareRecord& record = impl.records[slot.record];
            if (record.state != EditorPrepareRecordState::Cooked || record.cookSequence < next) {
                continue;
            }

            if (!found || record.cookSequence < impl.records[best].cookSequence) {
                best = slot.record;
                found = true;
            }
        }

        if (!found) {
            return;
        }

        next = impl.records[best].cookSequence + 1;
        DeliverRecord(sink, best);
    }
}

void EditorAssetSourceClient::DeliverRecord(AssetEntrySink& sink, uint32 recordIndex) noexcept {
    EditorAssetSource::Impl& impl = *source_;
    const EditorPrepareRecord& record = impl.records[recordIndex];
    const AssetDiagnostic outOfMemory = DeliverDiagnostic(
        ErrorCode::OutOfMemory, AssetDiagnosticCode::None, record.root, AssetId{});
    DeliverPlan plan(impl.allocator, record, sink, delivered_.View(), deliveredOrder_.View());
    auto planned = plan.Run();
    if (!planned) {
        FailDeliverHandles(
            impl, *this, recordIndex, planned.Error(),
            DeliverDiagnostic(planned.Error(), AssetDiagnosticCode::None, record.root, AssetId{}));
        return;
    }

    if (planned.Value() == DeliverStep::Deferred) {
        ++impl.totals.deferredDeliveries;
        return;
    }

    // 4: Warning과 경로 제외 handle의 Busy다.
    for (const uint32 index : plan.heldWarnings) {
        WarnHeld(record.entries[index]);
    }

    for (usize at = 0; at < plan.batch.Size(); ++at) {
        const StringView path = plan.Entry(at).pathHint.View();
        switch (plan.direct[at]) {
        case DeliverBlock::None:
            break;
        case DeliverBlock::Held:
            Log::Warning(detail::LogEditorAssetSource, "Path {Path} is held by loaded asset {Old}",
                         path, plan.blockers[at]);
            break;
        case DeliverBlock::Excluded:
            Log::Warning(detail::LogEditorAssetSource,
                         "Path {Path} stays with asset {Old}, which this delivery leaves out", path,
                         plan.blockers[at]);
            break;
        case DeliverBlock::Newer:
            Log::Warning(detail::LogEditorAssetSource,
                         "Path {Path} belongs to asset {Old} from a newer cook", path,
                         plan.blockers[at]);
            break;
        }
    }

    for (EditorPrepareHandleSlot& slot : impl.handles) {
        if (!detail::EditorHandleWaiting(slot, *this, recordIndex)) {
            continue;
        }

        const usize position = plan.BatchPosition(slot.asset);
        if (position != algo::NotFound && !plan.Kept(position)) {
            slot.error = ErrorCode::Busy;
            slot.diagnostic = DeliverDiagnostic(ErrorCode::Busy, AssetDiagnosticCode::DuplicatePath,
                                                slot.asset, plan.blockers[position]);
        }
    }

    detail::LogEditorHandleFailures(impl, recordIndex);

    // 5: 남은 묶음을 올린다.
    const usize kept = plan.KeptCount();
    if (kept == 0 && plan.removes.IsEmpty()) {
        RaiseDeliveredOrders(record, sink, delivered_.View(), deliveredOrder_.View());
        ReadyDeliverHandles(impl, *this, recordIndex);
        return;
    }

    // listener가 있으면 옛 복사본을 옮겨 둘 배열과 통지 포인터 배열도 sink 전에 잡는다(22.4.1 1).
    // 통지 배열 용량 delivered + kept는 removed + added와 넘기기 뒤 복사본 수 둘 다의 상한이다.
    const bool notify = detail::HasEditorListeners(impl);
    Array<CookedManifestEntry> moved(impl.allocator);
    Array<CookedManifestEntry> add(impl.allocator);
    bool copied = static_cast<bool>(add.TryReserve(kept)) &&
                  static_cast<bool>(delivered_.TryReserve(delivered_.Size() + kept)) &&
                  static_cast<bool>(deliveredOrder_.TryReserve(deliveredOrder_.Size() + kept));
    if (copied && notify) {
        copied =
            static_cast<bool>(moved.TryReserve(CountReplacedCopies(plan, delivered_.View()))) &&
            static_cast<bool>(notify_.TryReserve(delivered_.Size() + superseded_.Size() + kept));
    }
    for (usize at = 0; copied && at < plan.batch.Size(); ++at) {
        if (!plan.Kept(at)) {
            continue;
        }

        CookedManifestEntry* entry = add.TryEmplaceBack(impl.allocator).Value();
        copied = static_cast<bool>(CopyCookedManifestEntry(plan.Entry(at), *entry));
    }

    if (!copied) {
        FailDeliverHandles(impl, *this, recordIndex, ErrorCode::OutOfMemory, outOfMemory);
        return;
    }

    AssetDiagnostic failure{};
    if (auto added = sink.AddEntries(add.View(), plan.removeSet.View(), &failure); !added) {
        FailDeliverHandles(impl, *this, recordIndex, added.Error(), failure);
        return;
    }

    ++impl.totals.deliveries;
    // 복사본 갱신은 할당하지 않는다(용량은 위에서 잡았다).
    for (const AssetId removed : plan.removeSet) {
        const usize at = DeliveredPosition(delivered_.View(), removed);
        if (at != algo::NotFound) {
            if (notify) {
                (void)moved.TryPushBack(Move(delivered_[at]));
            }

            (void)delivered_.TryRemoveAt(at);
            (void)deliveredOrder_.TryRemoveAt(at);
        }
    }

    for (CookedManifestEntry& entry : add) {
        const usize at = algo::LowerBound(delivered_.View(), entry.asset, &DeliverEntryIdLess);
        if (at < delivered_.Size() && delivered_[at].asset == entry.asset) {
            if (notify) {
                (void)moved.TryPushBack(Move(delivered_[at]));
            }

            delivered_[at] = Move(entry);
            deliveredOrder_[at] = record.cookSequence;
        } else {
            (void)delivered_.TryInsert(Move(entry), at);
            (void)deliveredOrder_.TryInsert(record.cookSequence, at);
        }
    }

    RaiseDeliveredOrders(record, sink, delivered_.View(), deliveredOrder_.View());
    ReadyDeliverHandles(impl, *this, recordIndex);
    if (!notify) {
        return;
    }

    // 4: removed는 옮긴 옛 복사본(id 오름차순), added는 넣은 새 복사본(B 순서 = id 오름차순)이다.
    // 5: 옛 복사본은 moved와 함께 놓인다.
    notify_.Clear();
    for (const CookedManifestEntry& old : moved) {
        (void)notify_.TryPushBack(&old);
    }

    const usize removedCount = notify_.Size();
    algo::Sort(Span<const CookedManifestEntry*>(notify_.Data(), removedCount),
               &DeliverEntryPointerLess);
    for (usize at = 0; at < plan.batch.Size(); ++at) {
        if (plan.Kept(at)) {
            const usize position = DeliveredPosition(delivered_.View(), plan.Entry(at).asset);
            (void)notify_.TryPushBack(&delivered_[position]);
        }
    }

    const Span<const CookedManifestEntry* const> pointers(notify_.Data(), notify_.Size());
    detail::NotifyEditorEntriesChanged(
        impl, *this, pointers.Slice(0, removedCount),
        pointers.Slice(removedCount, pointers.Size() - removedCount));
    notify_.Clear();
}

void EditorAssetSourceClient::ReportDestroyed() noexcept {
    EditorAssetSource::Impl& impl = *source_;
    if ((delivered_.IsEmpty() && superseded_.IsEmpty()) || !detail::HasEditorListeners(impl)) {
        return;
    }

    // listener는 첫 client 전에만 더해지므로 이 client의 넘기기마다 용량을 잡았다(22.4.1).
    if (notify_.Capacity() < delivered_.Size() + superseded_.Size()) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSourceClient lost its listener notification capacity");
    }

    notify_.Clear();
    for (const CookedManifestEntry& entry : delivered_) {
        (void)notify_.TryPushBack(&entry);
    }

    for (const CookedManifestEntry& entry : superseded_) {
        (void)notify_.TryPushBack(&entry);
    }

    algo::Sort(notify_.View(), &DeliverEntryPointerLess);
    detail::NotifyEditorEntriesChanged(
        impl, *this, Span<const CookedManifestEntry* const>(notify_.Data(), notify_.Size()),
        Span<const CookedManifestEntry* const>());
    notify_.Clear();
}

Result<void>
EditorAssetSourceClient::HoldSuperseded(Span<const CookedManifestEntry* const> entries) noexcept {
    detail::RequireEditorSourceThread(*source_);
    EditorAssetSource::Impl& impl = *source_;
    if (entries.IsEmpty() || !detail::HasEditorListeners(impl)) {
        return Result<void>::Success();
    }

    // 파괴 통지 몫까지 잡는다(ReportDestroyed는 할당하지 않는다).
    const usize held = superseded_.Size();
    if (auto reserved = superseded_.TryReserve(held + entries.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = notify_.TryReserve(delivered_.Size() + held + entries.Size()); !reserved) {
        return reserved;
    }

    notify_.Clear();
    for (const CookedManifestEntry* entry : entries) {
        CookedManifestEntry& copy = *superseded_.TryEmplaceBack(impl.allocator).Value();
        copy.asset = entry->asset;
        copy.type = entry->type;
        copy.cookKey = entry->cookKey;
        (void)notify_.TryPushBack(&copy);
    }

    algo::Sort(notify_.View(), &DeliverEntryPointerLess);
    detail::NotifyEditorEntriesChanged(
        impl, *this, Span<const CookedManifestEntry* const>(),
        Span<const CookedManifestEntry* const>(notify_.Data(), notify_.Size()));
    notify_.Clear();
    return Result<void>::Success();
}

void EditorAssetSourceClient::ReleaseSuperseded(AssetId asset,
                                                const ContentHash& cookKey) noexcept {
    detail::RequireEditorSourceThread(*source_);
    for (usize at = 0; at < superseded_.Size(); ++at) {
        if (!(superseded_[at].asset == asset) || !(superseded_[at].cookKey == cookKey)) {
            continue;
        }

        const CookedManifestEntry old = Move(superseded_[at]);
        (void)superseded_.TryRemoveAt(at);
        const CookedManifestEntry* const removed[] = {&old};
        detail::NotifyEditorEntriesChanged(*source_, *this, removed,
                                           Span<const CookedManifestEntry* const>());
        return;
    }

    // listener는 첫 client 전에만 더해지므로, listener가 있으면 모든 지난 판을 붙들었다.
    if (detail::HasEditorListeners(*source_)) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSourceClient released a superseded entry it never held");
    }
}

void EditorAssetSourceClient::WarnHeld(const CookedManifestEntry& entry) noexcept {
    const usize at = algo::LowerBound(
        warned_.View(), entry,
        [](const HeldWarning& warned, const CookedManifestEntry& key) noexcept {
            return HeldWarningLess(warned.asset, warned.cookKey, key.asset, key.cookKey);
        });
    if (at < warned_.Size() && warned_[at].asset == entry.asset &&
        warned_[at].cookKey == entry.cookKey) {
        return;
    }

    Log::Warning(detail::LogEditorAssetSource,
                 "Asset {Path} changed on disk but stays loaded; the change appears after it "
                 "unloads",
                 entry.pathHint.View());
    // 기억하지 못하면 다음 넘기기에서 같은 Warning이 다시 나온다(중복 경고 — AS5d3 세부).
    (void)warned_.TryInsert(HeldWarning{entry.asset, entry.cookKey}, at);
}

usize EditorAssetSourceClient::DeliveredEntries() const noexcept {
    detail::RequireEditorSourceThread(*source_);
    return delivered_.Size();
}

} // namespace rocks
