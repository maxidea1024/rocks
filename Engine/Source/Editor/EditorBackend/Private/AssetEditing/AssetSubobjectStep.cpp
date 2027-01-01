#include "AssetSubobjectStep.h"

#include "../Transactions/RegistryCollect.h"
#include "../WorldEditing/ImportExternals.h"
#include "../WorldEditing/StructuralGraphLimits.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <EditorBackend/Transactions/StepClaim.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/NativeEditData.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>

namespace rocks::editor::detail {

Result<void> CollectAssetSubtree(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle root, Array<ObjectHandle>& out) noexcept {
    auto state = registry.InspectLifecycle(access, root);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (state.Value() != ObjectLifecycle::Alive) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    const usize before = out.Size();
    if (auto pushed = out.TryPushBack(root); !pushed) {
        return pushed;
    }

    if (auto collected = registry.CollectInners(access, root, InnerOrder::DepthFirst, out);
        !collected) {
        (void)out.TryResize(before);
        return collected;
    }

    return Result<void>::Success();
}

AssetSubobjectStep::AssetSubobjectStep(Allocator& allocator, ObjectRegistry& registry,
                                       const ObjectAccessContext& access, Kind kind) noexcept
    : allocator_(allocator), registry_(registry), access_(access), kind_(kind), entries_(allocator),
      objects_(allocator) {
}

Result<void> AssetSubobjectStep::AddRoot(ObjectHandle root,
                                         const AssetSubobjectSlot& slot) noexcept {
    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->root = root;
    made.Value()->slot = slot;
    return entries_.TryPushBack(Move(made.Value()));
}

Result<void> AssetSubobjectStep::DescribePresent() noexcept {
    return DescribeEntries(DescribeMode::Final);
}

Result<void> AssetSubobjectStep::DescribeEntries(DescribeMode mode) noexcept {
    for (UniquePtr<Entry>& entry : entries_) {
        if (!entry->present) {
            continue;
        }

        if (auto described = Describe(*entry, mode); !described) {
            return described;
        }
    }

    return RebuildObjects();
}

Result<void> AssetSubobjectStep::Describe(Entry& entry, DescribeMode mode) noexcept {
    entry.nodes.Clear();
    auto state = registry_.InspectLifecycle(access_, entry.root);
    if (!state || state.Value() != ObjectLifecycle::Alive) {
        if (mode == DescribeMode::Final && !entry.lost) {
            Log::Warning(LogEditorBackend,
                         "Asset object #{Slot} was destroyed outside the transaction history; its "
                         "recorded change is skipped",
                         entry.root.slot);
            entry.lost = true;
        }

        return Result<void>::Success();
    }

    auto outer = registry_.GetOuter(access_, entry.root);
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    entry.owner = outer.Value();
    // 앞의 적용에서 다른 기록이 되살리지 못했던 루트가 돌아왔을 수 있다.
    entry.lost = false;
    return CollectAssetSubtree(registry_, access_, entry.root, entry.nodes);
}

Result<void> AssetSubobjectStep::RebuildObjects() noexcept {
    usize total = 0;
    for (const UniquePtr<Entry>& entry : entries_) {
        total += entry->nodes.Size();
    }

    Array<ObjectHandle> objects(allocator_);
    if (auto reserved = objects.TryReserve(total); !reserved) {
        return reserved;
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        (void)objects.TryAppend(entry->nodes.View()); // 예약했다
    }

    objects_ = Move(objects);
    return Result<void>::Success();
}

void AssetSubobjectStep::DropSnapshot(Entry& entry) noexcept {
    entry.snapshot.Empty();
    entry.nativeData.Empty();
    entry.imports.Empty();
    entry.pins.Clear();
    entry.hold.Release();
    entry.captured = false;
}

Result<void> AssetSubobjectStep::CaptureEntry(Entry& entry) noexcept {
    ImportAllExternals hooks;
    ObjectGraphSaveOptions options;
    options.limits = MakeStructuralGraphLimits();
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.writeNodeTable = true;
    options.unsaveable = UnsaveablePolicy::Keep;
    options.hooks = &hooks;
    auto saved = SaveObjectGraphSet(allocator_, registry_, access_, entry.nodes.View(), options);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    const Span<const GraphExternal> externals = saved.Value().Externals();
    entry.imports.Clear();
    if (auto reserved = entry.imports.TryReserve(externals.Size()); !reserved) {
        return reserved;
    }

    for (const GraphExternal& external : externals) {
        (void)entry.imports.TryPushBack(external.target); // 예약했다
    }

    entry.nativeData.Clear();
    if (auto appended =
            AppendNativeEditData(registry_, access_, entry.nodes.View(), entry.nativeData);
        !appended) {
        return appended;
    }

    // 이름은 등록할 때 읽는다. 없애기 전에 붙잡아야 하나가 실패해도 아무것도 바뀌지 않는다.
    auto held = registry_.HoldSlots(access_, entry.nodes.View());
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    entry.hold = Move(held.Value());
    if (auto pinned = entry.pins.Pin(registry_, access_, externals, entry.root); !pinned) {
        return pinned;
    }

    entry.snapshot = saved.Value().TakeBytes();
    entry.captured = true;
    return Result<void>::Success();
}

Result<void> AssetSubobjectStep::Capture() noexcept {
    if (auto described = DescribePresent(); !described) {
        return described;
    }

    for (UniquePtr<Entry>& entry : entries_) {
        if (!entry->present || entry->lost) {
            continue;
        }

        if (auto captured = CaptureEntry(*entry); !captured) {
            DropSnapshot(*entry);
            DropCaptured();
            return captured;
        }
    }

    return Result<void>::Success();
}

void AssetSubobjectStep::DropCaptured() noexcept {
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->captured) {
            DropSnapshot(*entry);
        }
    }
}

bool AssetSubobjectStep::HasLinkBetweenRoots() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        for (const UniquePtr<Entry>& other : entries_) {
            if (entry.Get() == other.Get()) {
                continue;
            }

            for (const ObjectHandle node : other->nodes) {
                if (entry->pins.Has(node)) {
                    return true;
                }
            }
        }
    }

    return false;
}

Result<void> AssetSubobjectStep::DiscardCaptured() noexcept {
    ErrorCode firstError = ErrorCode::None;
    for (UniquePtr<Entry>& entry : entries_) {
        if (!entry->captured) {
            continue;
        }

        if (auto discarded = registry_.Discard(access_, entry->root); !discarded) {
            Log::Warning(LogEditorBackend, "Asset object #{Slot} could not be deleted ({Error})",
                         entry->root.slot, ErrorCodeName(discarded.Error()));
            firstError = firstError == ErrorCode::None ? discarded.Error() : firstError;
            DropSnapshot(*entry);
            continue;
        }

        entry->captured = false;
        entry->present = false;
        entry->changed = true;
    }

    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

bool AssetSubobjectStep::HasUnreclaimed() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->present) {
            continue;
        }

        for (const ObjectHandle node : entry->nodes) {
            auto state = registry_.InspectLifecycle(access_, node);
            if (!state || state.Value() != ObjectLifecycle::Retired) {
                return true;
            }
        }
    }

    return false;
}

bool AssetSubobjectStep::IsRestored(const Entry& entry, ObjectHandle root) const noexcept {
    auto outer = registry_.GetOuter(access_, root);
    return root == entry.root && outer && outer.Value() == entry.owner;
}

Result<void> AssetSubobjectStep::RestoreEntry(Entry& entry,
                                              Array<GraphDeferredEvent>& events) noexcept {
    ObjectAccessScope scope(access_);
    ObjectGraphLoadOptions options;
    // 스냅샷을 쓸 때와 같은 한도다.
    options.limits = MakeStructuralGraphLimits();
    options.baseOuter = entry.owner;
    options.imports = entry.imports.View();
    options.revive = &entry.hold;
    options.keepUnresolvedEventBindings = true;
    options.deferredEvents = &events;
    auto loaded = LoadObjectGraph(allocator_, registry_, registry_.Types(), access_,
                                  entry.snapshot.View(), Move(options));
    if (!loaded) {
        return Result<void>::Failure(loaded.Error());
    }

    const ObjectHandle root = loaded.Value().Handle();
    if (!IsRestored(entry, root)) {
        if (auto discarded = registry_.Discard(access_, root); !discarded) {
            Log::Error(LogEditorBackend,
                       "An asset object restored against its record could not be discarded "
                       "({Error}); it stays in its package",
                       ErrorCodeName(discarded.Error()));
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 객체는 이미 있다. 부가 byte를 읽지 못하면 타입이 정한 빈 상태로 남으므로 따로 센다.
    if (auto read =
            ApplyNativeEditData(registry_, access_, entry.nodes.View(), entry.nativeData.View());
        !read) {
        Log::Error(LogEditorBackend,
                   "Native edit data of asset object #{Slot} could not be restored ({Error})",
                   entry.root.slot, ErrorCodeName(read.Error()));
        ++lastNative_.failed;
        if (lastNative_.error == ErrorCode::None) {
            lastNative_.error = read.Error();
        }
    }

    return Result<void>::Success();
}

Result<void> AssetSubobjectStep::RestoreAll() noexcept {
    lastNative_ = {};
    // 슬롯이 비어야 같은 handle로 만들 수 있다. 평소의 회수가 이미 비웠으면 하지 않는다.
    if (AnyAbsent() && (HasRunningReclaim(registry_) || HasUnreclaimed())) {
        CollectNow(registry_, access_, "Restoring asset objects");
    }

    ErrorCode firstError = ErrorCode::None;
    // 아직 되살리지 않은 객체를 가리키는 이벤트 연결이다. 모두 되살린 뒤 잇는다.
    Array<GraphDeferredEvent> events(allocator_);
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->present) {
            continue;
        }

        if (auto restored = RestoreEntry(*entry, events); !restored) {
            Log::Warning(LogEditorBackend, "Asset object #{Slot} could not be restored ({Error})",
                         entry->root.slot, ErrorCodeName(restored.Error()));
            firstError = firstError == ErrorCode::None ? restored.Error() : firstError;
            continue;
        }

        // 남은 등록은 같은 객체를 다시 붙잡는 것을 막는다.
        DropSnapshot(*entry);
        entry->present = true;
        entry->changed = true;
    }

    (void)BindDeferredEvents(registry_, access_, events.View(), true);
    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

bool AssetSubobjectStep::AnyAbsent() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (!entry->present) {
            return true;
        }
    }

    return false;
}

Result<void> AssetSubobjectStep::CheckApply() const noexcept {
    return registry_.CheckCollectSafepoint(access_);
}

Result<void> AssetSubobjectStep::Prepare() noexcept {
    return DescribeEntries(DescribeMode::Prepare);
}

Result<void> AssetSubobjectStep::Apply(bool toRedoSide) noexcept {
    lastNative_ = {};
    for (UniquePtr<Entry>& entry : entries_) {
        entry->changed = false;
    }

    // redo 쪽은 작업 전 상태다: 지우기면 있음, 만들기면 없음이다.
    const bool wantPresent = toRedoSide == (kind_ == Kind::Destroy);
    if (wantPresent) {
        return RestoreAll();
    }

    if (auto captured = Capture(); !captured) {
        return captured;
    }

    return DiscardCaptured();
}

usize AssetSubobjectStep::AppendChanged(Array<ObjectHandle>& revived,
                                        Array<ObjectHandle>& removed) const noexcept {
    usize changed = 0;
    Result<void> listed = Result<void>::Success();
    for (const UniquePtr<Entry>& entry : entries_) {
        if (!entry->changed) {
            continue;
        }

        changed += entry->nodes.Size();
        if (listed) {
            listed = (entry->present ? revived : removed).TryAppend(entry->nodes.View());
        }
    }

    // 자리는 기록부가 Objects()의 크기로 확보했다.
    if (!listed) {
        Log::Warning(LogEditorBackend,
                     "Asset objects changed by an undo could not be listed ({Error}); listeners "
                     "may miss them",
                     ErrorCodeName(listed.Error()));
    }

    return changed;
}

bool AssetSubobjectStep::Covers(ObjectHandle handle) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->present) {
            continue;
        }

        for (const ObjectHandle node : entry->nodes) {
            if (node == handle) {
                return true;
            }
        }
    }

    return false;
}

void AssetSubobjectStep::ReleaseCoveredPins(const StructuralStep& covering) noexcept {
    for (UniquePtr<Entry>& entry : entries_) {
        entry->pins.ReleaseCovered(covering);
    }
}

void AssetSubobjectStep::RefreshPins(const TransactionHistory& history) noexcept {
    for (UniquePtr<Entry>& entry : entries_) {
        if (!entry->present) {
            entry->pins.Refresh(history, entry->root);
        }
    }
}

void AssetSubobjectStep::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (!entry->owner.IsNull()) {
            visitor.Visit(entry->owner);
        }
    }
}

Result<void> AssetSubobjectStep::VisitClaims(StepClaimVisitor& visitor) const noexcept {
    Array<ObjectHandle> now(allocator_);
    for (const UniquePtr<Entry>& entry : entries_) {
        for (const ObjectHandle node : entry->nodes) {
            visitor.Visit(StepClaim{node, {}, StepClaimKind::Exists});
        }

        // 기록한 뒤 안에 더한 객체도 함께 없어진다. 기록 밖에서 없어진 루트에는 더 볼 것이 없다.
        auto state = registry_.InspectLifecycle(access_, entry->root);
        if (entry->present && state && state.Value() == ObjectLifecycle::Alive) {
            now.Clear();
            if (auto collected = CollectAssetSubtree(registry_, access_, entry->root, now);
                !collected) {
                return collected;
            }

            for (const ObjectHandle node : now) {
                visitor.Visit(StepClaim{node, {}, StepClaimKind::Exists});
            }
        }

        if (!entry->owner.IsNull()) {
            visitor.Visit(StepClaim{entry->owner, {}, StepClaimKind::Inside});
        }

        if (!entry->slot.holder.IsNull()) {
            visitor.Visit(
                StepClaim{entry->slot.holder, entry->slot.field, StepClaimKind::Write, true});
        }
    }

    return Result<void>::Success();
}

Result<bool> AssetSubobjectStep::RemapObjects(const ObjectRemapTable& table) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        bool ended = table.IsEnded(entry->root) || table.IsEnded(entry->owner) ||
                     (!entry->present && !table.Fresh(entry->owner).IsNull());
        for (const ObjectHandle import : entry->imports) {
            ended = ended || table.IsEnded(import);
        }

        if (ended) {
            return Result<bool>::Failure(ErrorCode::Destroyed);
        }
    }

    bool changed = false;
    const auto map = [&](ObjectHandle& handle) noexcept {
        const ObjectHandle mapped = table.Map(handle);
        changed = changed || mapped != handle;
        handle = mapped;
    };
    for (UniquePtr<Entry>& entry : entries_) {
        map(entry->root);
        map(entry->owner);
        map(entry->slot.holder);
        for (ObjectHandle& import : entry->imports) {
            map(import);
        }

        changed = entry->pins.Remap(table) || changed;
        // 없음 쪽 노드는 살아 있지 않아 표에 없다. 있음 쪽에서 끝난 노드는 뺀다.
        if (entry->present) {
            usize kept = 0;
            for (usize index = 0; index < entry->nodes.Size(); ++index) {
                ObjectHandle node = entry->nodes[index];
                map(node);
                if (!node.IsNull()) {
                    entry->nodes[kept++] = node;
                }
            }

            (void)entry->nodes.TryResize(kept); // 줄이기는 실패하지 않는다
        }
    }

    if (!changed) {
        return Result<bool>::Success(false);
    }

    if (auto rebuilt = RebuildObjects(); !rebuilt) {
        return Result<bool>::Failure(rebuilt.Error());
    }

    return Result<bool>::Success(true);
}

usize AssetSubobjectStep::BoxCount() const noexcept {
    return entries_.Size();
}

Span<const ObjectHandle> AssetSubobjectStep::Objects() const noexcept {
    return objects_.View();
}

Span<const ObjectHandle> AssetSubobjectStep::CreatedObjects() const noexcept {
    return kind_ == Kind::Create ? objects_.View() : Span<const ObjectHandle>();
}

usize AssetSubobjectStep::SnapshotBytes() const noexcept {
    usize bytes = 0;
    for (const UniquePtr<Entry>& entry : entries_) {
        bytes += entry->snapshot.Size() + entry->nativeData.Size();
    }

    return bytes;
}

StructuralNativeData AssetSubobjectStep::LastNativeData() const noexcept {
    return lastNative_;
}

} // namespace rocks::editor::detail
