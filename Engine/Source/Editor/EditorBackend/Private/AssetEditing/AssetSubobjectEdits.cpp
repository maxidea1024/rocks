#include <EditorBackend/AssetEditing/AssetSubobjectEdits.h>

#include "../WorldEditing/DuplicateGraph.h"
#include "../WorldEditing/ReservedRecord.h"
#include "../WorldEditing/SubtreeRecord.h"
#include "AssetSubobjectStep.h"
#include "PackageWritable.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <Meta/TypeSchema.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>

namespace rocks::editor {

using detail::AssetSubobjectStep;
using detail::ReservedRecord;

namespace {

Result<void> CheckAlive(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object) noexcept {
    auto state = registry.InspectLifecycle(access, object);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    return state.Value() == ObjectLifecycle::Alive ? Result<void>::Success()
                                                   : Result<void>::Failure(ErrorCode::Destroyed);
}

// 두 진입점의 첫 검사다: 같은 Registry인지, 지금 구조를 기록할 수 있는지.
Result<void> EnterAssetStructural(TransactionHistory& history,
                                  EditorPackageSet& packages) noexcept {
    if (&history.Registry() != &packages.Registry()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return history.CheckStructuralEntry();
}

// slot이 package 안 객체의 필드를 가리키는지다.
Result<void> CheckSlot(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle package, const AssetSubobjectSlot& slot) noexcept {
    const auto invalid = []() noexcept {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    if (!CheckAlive(registry, access, slot.holder)) {
        return invalid();
    }

    auto outermost = registry.GetOutermost(access, slot.holder);
    if (!outermost || outermost.Value() != package) {
        return invalid();
    }

    auto lease = registry.AcquireType(access, slot.holder);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (field.id == slot.field) {
            return Result<void>::Success();
        }
    }

    return invalid();
}

// outer 아래가 편집할 수 있는 자리인지다. outer가 패키지 자신이면 packageError다(만들기는
// InvalidArgument, 지우기는 대표 에셋이라 Unsupported).
Result<void> CheckPlace(EditorPackageSet& packages, ObjectHandle outer,
                        const AssetSubobjectSlot& slot, ErrorCode packageError) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    if (auto alive = CheckAlive(registry, access, outer); !alive) {
        return alive;
    }

    auto outermost = registry.GetOutermost(access, outer);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    const ObjectHandle package = outermost.Value();
    if (packages.FindByPackage(package) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (outer == package) {
        return Result<void>::Failure(packageError);
    }

    // 저장되지 않는 객체 아래는 통째로 파일에서 빠진다.
    for (ObjectHandle at = outer; at != package;) {
        auto lease = registry.AcquireType(access, at);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto unsaveable = IsUnsaveableObject(registry, access, at, lease.Value());
        if (!unsaveable) {
            return Result<void>::Failure(unsaveable.Error());
        }

        if (unsaveable.Value()) {
            Log::Warning(LogEditorBackend,
                         "Object #{Slot} is not saved, so the objects inside it cannot be edited "
                         "as part of the asset",
                         at.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        auto next = registry.GetOuter(access, at);
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        at = next.Value();
    }

    if (auto placed = CheckSlot(registry, access, package, slot); !placed) {
        return placed;
    }

    if (auto writable =
            detail::CheckPackagesWritable(packages, Span<const ObjectHandle>(&outer, 1));
        !writable) {
        return writable;
    }

    // 레벨 패키지의 dirty는 World 기록부가 맡는다(19.4절).
    auto representative = registry.FindChild(access, package, "");
    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    if (auto level = registry.Resolve<LevelAsset>(access, representative.Value()); level) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    } else if (level.Error() != ErrorCode::TypeMismatch) {
        return Result<void>::Failure(level.Error());
    }

    return Result<void>::Success();
}

// 에셋 안 하위 객체로 만들 수 있는 타입인지다.
Result<void> CheckType(TypeRegistry& types, TypeId type) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto ledger = detail::IsWorldLedgerType(types, type);
    if (!ledger) {
        return Result<void>::Failure(ledger.Error());
    }

    if (ledger.Value()) {
        Log::Warning(LogEditorBackend,
                     "An actor, component or level cannot be created inside an asset");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 에셋은 패키지마다 대표 하나다(AssetSystem 4장).
    if (lease.Value().IsA(ObjectTypeIdOf<Asset>())) {
        Log::Warning(LogEditorBackend,
                     "An asset cannot be created inside another asset; create a package for it");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 저장에서 빠지면 목록의 그 원소가 파일에서 null이 된다.
    if (IsUnsaveableType(lease.Value())) {
        Log::Warning(LogEditorBackend,
                     "A class that is not saved cannot be created inside an asset");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

Result<ObjectHandle> CreateObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle outer, TypeId type, StringView name) noexcept {
    ObjectAccessScope scope(access);
    ConstructionContext construction(registry, access);
    auto made = construction.Create<Object>(type, outer, name);
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    ObjectHandle parts[MaxClassSubobjects];
    if (auto declared = construction.CreateDeclaredSubobjects(made.Value(), parts); !declared) {
        return Result<ObjectHandle>::Failure(declared.Error());
    }

    auto committed = construction.Commit();
    if (!committed) {
        return Result<ObjectHandle>::Failure(committed.Error());
    }

    // 패키지 안에서는 Outer가 살리므로 RootRef를 놓아도 된다(AS1-D4).
    return Result<ObjectHandle>::Success(committed.Value().Handle());
}

Result<void> RecordCreated(TransactionHistory& history, ReservedRecord& reservation,
                           ObjectHandle object, const AssetSubobjectSlot& slot) noexcept {
    Allocator& allocator = history.GetAllocator();
    auto made =
        UniquePtr<AssetSubobjectStep>::TryMake(allocator, allocator, history.Registry(),
                                               history.Access(), AssetSubobjectStep::Kind::Create);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto added = made.Value()->AddRoot(object, slot); !added) {
        return added;
    }

    if (auto described = made.Value()->DescribePresent(); !described) {
        return described;
    }

    // 생성 hook이 그 객체를 없앴다.
    if (made.Value()->Objects().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    UniquePtr<StructuralStep> step = Move(made.Value());
    return reservation.Record(step);
}

// outer 아래에 name으로 만들 수 있는지다.
Result<void> CheckName(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle outer, StringView name) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto taken = registry.IsNameTaken(access, outer, name);
    if (!taken) {
        return Result<void>::Failure(taken.Error());
    }

    return taken.Value() ? Result<void>::Failure(ErrorCode::AlreadyExists)
                         : Result<void>::Success();
}

// subtree(첫 객체가 루트)의 사본을 outer 아래 name으로 만든다. 저장하지 않는 객체는 빠진다.
Result<ObjectHandle> CopyObject(Allocator& allocator, ObjectRegistry& registry,
                                const ObjectAccessContext& access, ObjectHandle outer,
                                Span<const ObjectHandle> subtree, StringView name) noexcept {
    using Out = Result<ObjectHandle>;
    Array<ObjectHandle> nodes(allocator);
    HashSet<ObjectHandle> skipped(allocator);
    if (auto picked = detail::AppendSavedNodes(registry, access, subtree, nodes, skipped);
        !picked) {
        return Out::Failure(picked.Error());
    }

    // 저장하지 않는 객체는 사본이 없다.
    if (nodes.IsEmpty()) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    ObjectAccessScope scope(access);
    detail::DuplicateGraph graph(allocator);
    if (auto saved = detail::SaveDuplicateGraph(registry, access, nodes.View(), graph); !saved) {
        return Out::Failure(saved.Error());
    }

    auto stage = detail::MakeDuplicateStage(registry, access, graph, outer,
                                            Span<const StringView>(&name, 1));
    if (!stage) {
        return Out::Failure(stage.Error());
    }

    ConstructionContext construction(registry, access);
    if (auto made = stage.Value()->CreateObjects(construction); !made) {
        return Out::Failure(made.Error());
    }

    if (auto applied = stage.Value()->ApplyFields(construction, graph.imports.View()); !applied) {
        return Out::Failure(applied.Error());
    }

    if (auto checked = stage.Value()->CheckRequired(construction); !checked) {
        return Out::Failure(checked.Error());
    }

    const ObjectHandle root = stage.Value()->Nodes()[0];
    RootRef<Object> held;
    if (auto committed = construction.Commit(Span<const ObjectHandle>(&root, 1),
                                             Span<RootRef<Object>>(&held, 1));
        !committed) {
        return Out::Failure(committed.Error());
    }

    if (auto copied = detail::CopyDuplicateNativeData(allocator, registry, access, nodes.View(),
                                                      stage.Value()->Nodes());
        !copied) {
        if (auto discarded = registry.Discard(access, root); !discarded) {
            Log::Error(LogEditorBackend,
                       "Incomplete copy #{Slot} of an asset object could not be discarded "
                       "({Error})",
                       root.slot, ErrorCodeName(discarded.Error()));
        }

        return Out::Failure(copied.Error());
    }

    // 패키지 안에서는 Outer가 살린다(AS1-D4).
    return Out::Success(root);
}

// 만든 객체를 기록하고 돌려준다. 기록하지 못하면 버린다.
Result<ObjectHandle> RecordOrDiscard(TransactionHistory& history, ReservedRecord& reservation,
                                     ObjectHandle object, const AssetSubobjectSlot& slot) noexcept {
    auto recorded = RecordCreated(history, reservation, object, slot);
    if (recorded) {
        return Result<ObjectHandle>::Success(object);
    }

    Log::Warning(LogEditorBackend,
                 "Creating asset object #{Slot} could not be recorded ({Error}); the object is "
                 "discarded",
                 object.slot, ErrorCodeName(recorded.Error()));
    if (auto discarded = history.Registry().Discard(history.Access(), object); !discarded) {
        Log::Error(LogEditorBackend,
                   "Unrecorded asset object #{Slot} could not be discarded ({Error}); it stays "
                   "and cannot be undone",
                   object.slot, ErrorCodeName(discarded.Error()));
        history.MarkPackages(Span<const ObjectHandle>(&object, 1));
        history.NoteUnrecorded();
    }

    return Result<ObjectHandle>::Failure(recorded.Error());
}

// 지우거나 복제할 루트 하나와 그 안을 검사한다. 부분 트리를 nodes에 붙인다.
Result<void> CheckContents(EditorPackageSet& packages, const AssetSubobjectRemoval& removal,
                           Array<ObjectHandle>& nodes) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    if (auto alive = CheckAlive(registry, access, removal.object); !alive) {
        return alive;
    }

    auto outer = registry.GetOuter(access, removal.object);
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    if (outer.Value().IsNull()) {
        // 패키지 자신이거나 어느 패키지에도 없는 객체다.
        return Result<void>::Failure(packages.FindByPackage(removal.object) != nullptr
                                         ? ErrorCode::Unsupported
                                         : ErrorCode::NotFound);
    }

    if (auto placed = CheckPlace(packages, outer.Value(), removal.slot, ErrorCode::Unsupported);
        !placed) {
        return placed;
    }

    const usize start = nodes.Size();
    if (auto collected = detail::CollectAssetSubtree(registry, access, removal.object, nodes);
        !collected) {
        return collected;
    }

    for (usize index = start; index < nodes.Size(); ++index) {
        auto lease = registry.AcquireType(access, nodes[index]);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto ledger = detail::IsWorldLedgerType(registry.Types(), lease.Value().Id());
        if (!ledger) {
            return Result<void>::Failure(ledger.Error());
        }

        if (ledger.Value()) {
            Log::Warning(LogEditorBackend,
                         "Object #{Slot} contains an actor, component or level and cannot be "
                         "deleted from or copied in an asset",
                         removal.object.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

// 지울 루트 하나의 검사다. 부분 트리를 nodes에 붙인다.
Result<void> CheckRemoval(EditorPackageSet& packages, const AssetSubobjectRemoval& removal,
                          Array<ObjectHandle>& nodes) noexcept {
    if (auto checked = CheckContents(packages, removal, nodes); !checked) {
        return checked;
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto origin = registry.GetOrigin(access, removal.object);
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    if (origin.Value() == ObjectOrigin::ClassSubobject) {
        Log::Warning(LogEditorBackend,
                     "Object #{Slot} is declared by the class of its owner and cannot be deleted",
                     removal.object.slot);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

// 같은 객체가 둘 있거나 한 객체가 다른 객체 안인지다. sorted는 handle 순이다.
bool HasRepeatedOrNested(ObjectRegistry& registry, const ObjectAccessContext& access,
                         Span<const ObjectHandle> sorted) noexcept {
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (index > 0 && sorted[index - 1] == sorted[index]) {
            return true;
        }

        auto outer = registry.GetOuter(access, sorted[index]);
        while (outer && !outer.Value().IsNull()) {
            if (algo::BinarySearch(sorted, outer.Value(), &ObjectHandleLess) != algo::NotFound) {
                return true;
            }

            outer = registry.GetOuter(access, outer.Value());
        }
    }

    return false;
}

// 지울 노드 밖에서 그 안을 강하게 가리키는 객체가 없는지다(AS1-D2). nodes는 정렬된다. 함께 지우는
// 루트 사이의 참조는 여기서 보이지 않으므로 AssetSubobjectStep::HasLinkBetweenRoots가 본다.
Result<void> CheckNoOutsideReferrers(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     Array<ObjectHandle>& nodes) noexcept {
    algo::Sort(nodes.View(), &ObjectHandleLess);
    Array<StrongReferrer> referrers(nodes.GetAllocator());
    if (auto found = registry.FindStrongReferrers(access, nodes.View(), referrers); !found) {
        return found;
    }

    for (const StrongReferrer& referrer : referrers) {
        if (algo::BinarySearch(nodes.View(), referrer.owner, &ObjectHandleLess) == algo::NotFound) {
            Log::Warning(LogEditorBackend,
                         "Object #{Owner} still references an asset object to delete; remove the "
                         "reference in the same transaction first",
                         referrer.owner.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

// 지웠지만 기록하지 못한 객체를 되살린다.
void RestoreUnrecorded(TransactionHistory& history, AssetSubobjectStep& step) noexcept {
    // 기록이 지운 노드를 쥐면 회수되지 않아 되살리지 못한다. 덮인 고정을 놓고 되살린 뒤 다시
    // 고정한다.
    history.ReleaseCoveredPins(step);
    if (auto restored = step.RestoreAll(); !restored) {
        Log::Error(LogEditorBackend,
                   "Some asset objects deleted by an unrecorded delete could not be restored "
                   "({Error}); they stay deleted and cannot be undone",
                   ErrorCodeName(restored.Error()));
    }

    history.RefreshAllPins();
    // 다 되살리지 못했을 수 있고 되살린 객체의 구독도 끊겼다. 기록 없이 바뀐 것으로 알린다.
    history.MarkStepPackages(step);
    history.NoteUnrecorded();
}

} // namespace

Result<ObjectHandle> NewAssetSubobjectRecorded(TransactionHistory& history,
                                               EditorPackageSet& packages, ObjectHandle outer,
                                               TypeId type, StringView name,
                                               const AssetSubobjectSlot& slot) noexcept {
    if (auto entered = EnterAssetStructural(history, packages); !entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    if (auto placed = CheckPlace(packages, outer, slot, ErrorCode::InvalidArgument); !placed) {
        return Result<ObjectHandle>::Failure(placed.Error());
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    if (auto allowed = CheckType(registry.Types(), type); !allowed) {
        return Result<ObjectHandle>::Failure(allowed.Error());
    }

    if (auto named = CheckName(registry, access, outer, name); !named) {
        return Result<ObjectHandle>::Failure(named.Error());
    }

    ReservedRecord reservation(history);
    if (auto reserved = reservation.Reserve(); !reserved) {
        return Result<ObjectHandle>::Failure(reserved.Error());
    }

    auto created = CreateObject(registry, access, outer, type, name);
    if (!created) {
        return created;
    }

    return RecordOrDiscard(history, reservation, created.Value(), slot);
}

Result<ObjectHandle> DuplicateAssetSubobjectRecorded(TransactionHistory& history,
                                                     EditorPackageSet& packages,
                                                     ObjectHandle source, StringView name,
                                                     const AssetSubobjectSlot& slot) noexcept {
    if (auto entered = EnterAssetStructural(history, packages); !entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> nodes(allocator);
    if (auto checked = CheckContents(packages, {source, slot}, nodes); !checked) {
        return Result<ObjectHandle>::Failure(checked.Error());
    }

    auto outer = registry.GetOuter(access, source);
    if (!outer) {
        return Result<ObjectHandle>::Failure(outer.Error());
    }

    if (auto named = CheckName(registry, access, outer.Value(), name); !named) {
        return Result<ObjectHandle>::Failure(named.Error());
    }

    ReservedRecord reservation(history);
    if (auto reserved = reservation.Reserve(); !reserved) {
        return Result<ObjectHandle>::Failure(reserved.Error());
    }

    auto created = CopyObject(allocator, registry, access, outer.Value(), nodes.View(), name);
    if (!created) {
        return created;
    }

    return RecordOrDiscard(history, reservation, created.Value(), slot);
}

Result<void> DestroyAssetSubobjectsRecorded(TransactionHistory& history, EditorPackageSet& packages,
                                            Span<const AssetSubobjectRemoval> objects) noexcept {
    if (auto entered = EnterAssetStructural(history, packages); !entered) {
        return entered;
    }

    if (objects.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> roots(allocator);
    Array<ObjectHandle> nodes(allocator);
    if (auto reserved = roots.TryReserve(objects.Size()); !reserved) {
        return reserved;
    }

    for (const AssetSubobjectRemoval& removal : objects) {
        if (auto checked = CheckRemoval(packages, removal, nodes); !checked) {
            return checked;
        }

        (void)roots.TryPushBack(removal.object); // 예약했다
    }

    algo::Sort(roots.View(), &ObjectHandleLess);
    if (HasRepeatedOrNested(registry, access, roots.View())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto collectable = registry.CheckCollectSafepoint(access); !collectable) {
        return collectable;
    }

    if (auto unreferenced = CheckNoOutsideReferrers(registry, access, nodes); !unreferenced) {
        return unreferenced;
    }

    ReservedRecord reservation(history);
    if (auto reserved = reservation.Reserve(); !reserved) {
        return reserved;
    }

    auto made = UniquePtr<AssetSubobjectStep>::TryMake(allocator, allocator, registry, access,
                                                       AssetSubobjectStep::Kind::Destroy);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    AssetSubobjectStep& record = *made.Value();
    for (const AssetSubobjectRemoval& removal : objects) {
        if (auto added = record.AddRoot(removal.object, removal.slot); !added) {
            return added;
        }
    }

    if (auto captured = record.Capture(); !captured) {
        return captured;
    }

    if (record.HasLinkBetweenRoots()) {
        Log::Warning(LogEditorBackend,
                     "Asset objects to delete together reference each other; remove those "
                     "references in the same transaction first");
        record.DropCaptured();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto discarded = record.DiscardCaptured(); !discarded) {
        if (record.AnyAbsent()) {
            RestoreUnrecorded(history, record);
        }

        return discarded;
    }

    // 확보한 기록도 그 사이 hook이 Transaction을 닫았으면 실패한다(17.11절 c2). 기록부는 실패하면
    // step을 가져가지 않는다.
    UniquePtr<StructuralStep> step = Move(made.Value());
    if (auto recorded = reservation.Record(step); !recorded) {
        Log::Error(LogEditorBackend,
                   "Deleting asset objects could not be recorded ({Error}); the deleted objects "
                   "are restored",
                   ErrorCodeName(recorded.Error()));
        RestoreUnrecorded(history, record);
        return recorded;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
