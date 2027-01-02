#include "EditRestore.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/ObjectBatchPublish.h>
#include <Object/ObjectRegistry.h>

namespace rocks::detail {

Result<void> SwapTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, Span<const Guid> fields,
                        Span<DetachedValue* const> boxes, Span<PreparedAttach> prepared,
                        Span<const Guid> referenceFields,
                        Span<UndoReferenceValue* const> references,
                        detail::UndoReferencePlan* plan) noexcept {
    auto stamp = registry.MutationStamp(access, object);
    if (!stamp) {
        return Result<void>::Failure(stamp.Error());
    }

    for (usize index = 0; index < fields.Size(); ++index) {
        const PathStep step{fields[index], 0, PathSelector::None};
        const PropertyPath unit{Span<const PathStep>(&step, 1), {}};
        if (auto located = PathPrepareAttach(registry, access, object, unit, *boxes[index],
                                             prepared[index], nullptr, false);
            !located) {
            return located;
        }
    }

    const bool referencing = !referenceFields.IsEmpty();
    if (referencing) {
        if (auto planned = plan->Prepare(registry, access, object, referenceFields, references);
            !planned) {
            plan->Abandon();
            return planned;
        }
    }

    // 게시 구간 동안 owner를 빌려 둔다(경로 쓰기의 게시와 같다 — PathRunner의 Attach).
    auto owner = registry.Resolve(access, object);
    if (!owner) {
        if (referencing) {
            plan->Abandon();
        }

        return Result<void>::Failure(owner.Error());
    }

    auto batch =
        registry.BeginBatchPublish(access, object, stamp.Value(),
                                   referencing ? plan->Targets() : Span<const BatchTargetCheck>(),
                                   referencing ? plan->Edges() : Span<const BatchEdgeChange>());
    if (!batch) {
        if (referencing) {
            plan->Abandon();
        }

        return Result<void>::Failure(batch.Error());
    }

    for (usize index = 0; index < fields.Size(); ++index) {
        prepared[index].Publish(batch.Value());
    }

    if (referencing) {
        plan->Publish(batch.Value());
    }

    batch.Value().End();
    if (referencing) {
        plan->Commit();
    }

    return Result<void>::Success();
}

void ApplyFields(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
                 Span<const Guid> fields, bool notify) noexcept {
    if (fields.IsEmpty()) {
        return;
    }

    auto lease = registry.AcquireType(access, object);
    auto borrowed = registry.Resolve<Object>(access, object);
    ErrorCode failed = !lease ? lease.Error() : (!borrowed ? borrowed.Error() : ErrorCode::None);
    for (usize index = 0; failed == ErrorCode::None && index < fields.Size(); ++index) {
        const usize position = lease.Value().FieldIndex(fields[index]);
        const RuntimeFieldOps* ops =
            position != TypeLease::NoField ? lease.Value().FieldOps(position) : nullptr;
        if (!ops || !ops->apply) {
            continue;
        }

        // Apply가 객체를 파괴 요청할 수 있으므로 필드마다 다시 꺼낸다(조회는 객체마다 한 번).
        auto target = borrowed.Value().Get();
        if (!target) {
            failed = target.Error();
            break;
        }

        ObjectAccessScope scope(access);
        ops->apply(*target.Value());
    }

    if (failed != ErrorCode::None) {
        Log::Error(LogObjectEdit, "Restored fields could not run Apply: {Error}",
                   StringView(ErrorCodeName(failed)));
    }

    for (const Guid& field : fields) {
        // 통지하지 않는 되쓰기도 값은 바뀌었으므로 복제 표시는 세운다.
        if (notify) {
            (void)registry.NotifyIfTarget(access, object, field);
        } else {
            (void)registry.MarkNetDirty(access, object, field);
        }
    }
}

Result<void> EditStartValues::Add(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, Guid field) noexcept {
    Allocator& allocator = registry.ObjectAllocator();
    auto box = UniquePtr<DetachedValue>::TryMake(allocator, allocator);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    auto captured = CaptureUndoValue(registry, access, object, field, *box.Value());
    if (captured) {
        if (auto pushed = boxFields.TryPushBack(field); !pushed) {
            return pushed;
        }

        if (auto pushed = boxPointers.TryPushBack(box.Value().Get()); !pushed) {
            return pushed;
        }

        return boxes.TryPushBack(Move(box.Value()));
    }

    if (captured.Error() != ErrorCode::Unsupported) {
        return captured;
    }

    auto record = UniquePtr<UndoReferenceValue>::TryMake(allocator, allocator);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    if (auto recorded = CaptureUndoReferences(registry, access, object, field, *record.Value());
        !recorded) {
        return recorded;
    }

    if (auto pushed = referenceFields.TryPushBack(field); !pushed) {
        return pushed;
    }

    if (auto pushed = recordPointers.TryPushBack(record.Value().Get()); !pushed) {
        return pushed;
    }

    return records.TryPushBack(Move(record.Value()));
}

} // namespace rocks::detail

#endif
