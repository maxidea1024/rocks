#include <Object/EditObjects.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditReplaceWeak.h"

#include <Core/Algorithms.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>

// 참조 교체다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.32절 c2-D4 — 클래스 재생성의 옛 →
// 새 객체 참조 바꾸기, UE FArchiveReplaceObjectRef 대응): 강한 참조자 찾기(CollectStrongReferrers)
// → 참조 기록(CaptureUndoReferences) → 기록 교체(ReplaceTargets), weak는 살아 있는 객체 순회와 값
// 상자 경로 교체(32.36절 c2c — EditReplaceWeak.cpp), 둘을 owner마다 묶어 강제 되쓰기(ApplyUndo).
namespace rocks {

namespace {

inline constexpr LogCategory LogObjectReplace{"Object.Replace"};

bool FromLess(const ObjectReplacement& left, const ObjectReplacement& right) noexcept {
    return ObjectHandleLess(left.from, right.from);
}

// 기록 교체의 replace다(user는 정렬한 표의 Span).
ObjectHandle ReplaceFromTable(void* user, ObjectHandle handle) noexcept {
    const auto& table = *static_cast<const Span<const ObjectReplacement>*>(user);
    const usize at = detail::FindReplacement(table, handle);
    return at == table.Size() ? handle : table[at].to;
}

// owner 타입에서 field가 객체 밖 필드인지다.
bool IsExternalField(const TypeLease& lease, Guid field) noexcept {
    for (const RuntimeFieldOps& ops : lease.Ops().fields) {
        if (ops.fieldId == field) {
            return ops.external != nullptr;
        }
    }

    return false;
}

} // namespace

Result<void> ReplaceReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                               Span<const ObjectReplacement> replacements,
                               ReferenceFieldFilter filter, void* user,
                               ReferenceReplaceOutcome& outcome) noexcept {
    outcome = ReferenceReplaceOutcome{};
    if (replacements.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = registry.ObjectAllocator();
    Array<ObjectReplacement> table(allocator);
    if (auto appended = table.TryAppend(replacements); !appended) {
        return appended;
    }

    algo::Sort(table.View(), &FromLess);
    for (usize index = 0; index < table.Size(); ++index) {
        const ObjectReplacement& pair = table[index];
        if (pair.from.IsNull() || pair.to.IsNull() || pair.from == pair.to ||
            (index > 0 && table[index - 1].from == pair.from)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const Span<const ObjectReplacement> sorted = table.View();
    Array<ObjectHandle> olds(allocator);
    if (auto reserved = olds.TryReserve(sorted.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectReplacement& pair : sorted) {
        if (detail::FindReplacement(sorted, pair.to) != sorted.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        static_cast<void>(olds.TryPushBack(pair.from)); // 예약했다
    }

    Array<StrongReferenceField> found(allocator);
    if (auto collected = CollectStrongReferrers(registry, access, olds.View(), found); !collected) {
        return collected;
    }

    // 거른 항목만 앞으로 모은다(owner마다 연속인 순서는 그대로). 곧 사라질 from 객체 안의 참조는
    // 두고, 객체 밖 필드는 host 몫으로 센다.
    usize kept = 0;
    uint32 external = 0;
    bool unsupported = false;
    for (usize index = 0; index < found.Size(); ++index) {
        const StrongReferenceField entry = found[index];
        if (detail::FindReplacement(sorted, entry.owner) != sorted.Size()) {
            continue;
        }

        if (entry.shape == UndoReferenceShape::None) {
            Log::Warning(LogObjectReplace,
                         "Object #{Slot} holds {Count} strong reference(s) to a replaced object "
                         "outside top-level reference fields (struct member, struct array, static "
                         "array or hand-written Trace); the references are not replaced",
                         entry.owner.slot, entry.edgeCount);
            unsupported = true;
            continue;
        }

        if (filter != nullptr && !filter(user, entry.owner, entry.field)) {
            continue;
        }

        auto lease = registry.AcquireType(access, entry.owner);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (IsExternalField(lease.Value(), entry.field)) {
            ++external;
            continue;
        }

        found[kept++] = entry;
    }

    // weak는 살아 있는 객체를 돌며 값 상자에서 바꿔 둔다(객체에는 아직 쓰지 않는다 — c2c-D3).
    Array<detail::WeakFieldEdit> weak(allocator);
    if (auto collected =
            detail::CollectWeakEdits(registry, access, sorted, filter, user, weak, unsupported);
        !collected) {
        return collected;
    }

    if (unsupported) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // owner마다 바꿀 필드의 기록을 찍고 바꾼다(쓰기 전 할당·읽기 실패는 아무것도 쓰지 않는다).
    // 강한 항목과 weak 항목은 모두 owner 슬롯 순서라 합쳐 가며 owner 하나에 UndoTarget 하나를
    // 만든다.
    Array<UniquePtr<UndoReferenceValue>> records(allocator);
    Array<Guid> referenceFields(allocator);
    Array<UndoReferenceValue*> references(allocator);
    Array<Guid> valueFields(allocator);
    Array<DetachedValue*> values(allocator);
    Array<UndoTarget> targets(allocator);
    Array<ErrorCode> results(allocator);
    Array<RootRef<Object>> pins(allocator);
    const Result<void> reserved[] = {records.TryReserve(kept),
                                     referenceFields.TryReserve(kept),
                                     references.TryReserve(kept),
                                     valueFields.TryReserve(weak.Size()),
                                     values.TryReserve(weak.Size()),
                                     targets.TryReserve(kept + weak.Size()),
                                     results.TryResize(kept + weak.Size()),
                                     pins.TryReserve(sorted.Size() * 2)};
    for (const Result<void>& step : reserved) {
        if (!step) {
            return Result<void>::Failure(step.Error());
        }
    }

    uint32 handles = 0;
    uint32 weakHandles = 0;
    Span<const ObjectReplacement> lookup = sorted;
    usize strong = 0;
    usize weakAt = 0;
    while (strong < kept || weakAt < weak.Size()) {
        const ObjectHandle owner =
            weakAt == weak.Size() ||
                    (strong < kept && found[strong].owner.slot <= weak[weakAt].owner.slot)
                ? found[strong].owner
                : weak[weakAt].owner;
        const usize firstReference = records.Size();
        for (; strong < kept && found[strong].owner == owner; ++strong) {
            auto record = UniquePtr<UndoReferenceValue>::TryMake(allocator, allocator);
            if (!record) {
                return Result<void>::Failure(record.Error());
            }

            if (auto captured = CaptureUndoReferences(registry, access, owner, found[strong].field,
                                                      *record.Value());
                !captured) {
                return captured;
            }

            const usize count = record.Value()->ReplaceTargets(
                &ReplaceFromTable, const_cast<Span<const ObjectReplacement>*>(&lookup));
            if (count == 0) {
                continue;
            }

            handles += static_cast<uint32>(count);
            static_cast<void>(referenceFields.TryPushBack(found[strong].field)); // 예약했다
            static_cast<void>(references.TryPushBack(record.Value().Get()));     // 예약했다
            static_cast<void>(records.TryPushBack(Move(record.Value())));        // 예약했다
        }

        const usize firstValue = values.Size();
        for (; weakAt < weak.Size() && weak[weakAt].owner == owner; ++weakAt) {
            weakHandles += weak[weakAt].count;
            static_cast<void>(valueFields.TryPushBack(weak[weakAt].field)); // 예약했다
            static_cast<void>(values.TryPushBack(weak[weakAt].box.Get()));  // 예약했다
        }

        const usize referenceCount = records.Size() - firstReference;
        const usize valueCount = values.Size() - firstValue;
        if (referenceCount != 0 || valueCount != 0) {
            static_cast<void>(targets.TryPushBack(UndoTarget{
                owner, Span<const Guid>(valueFields.Data() + firstValue, valueCount),
                Span<DetachedValue* const>(values.Data() + firstValue, valueCount),
                Span<const Guid>(referenceFields.Data() + firstReference, referenceCount),
                Span<UndoReferenceValue* const>(references.Data() + firstReference,
                                                referenceCount)})); // 예약했다
        }
    }

    if (targets.IsEmpty()) {
        outcome.externalFields = external;
        return Result<void>::Success();
    }

    // 적용·되돌리기 동안 관찰자가 수집을 불러도 from·to가 남게 고정한다(살아 있지 않으면 가리키는
    // 강한 참조도 없다 — 건너뛴다).
    const auto pinAlive = [&](ObjectHandle handle) noexcept {
        if (auto pin = registry.TryPin<Object>(access, handle); pin) {
            static_cast<void>(pins.TryPushBack(Move(pin.Value()))); // 예약했다
        }
    };
    for (const ObjectReplacement& pair : sorted) {
        pinAlive(pair.from);
        pinAlive(pair.to);
    }

    const Span<ErrorCode> perTarget(results.Data(), targets.Size());
    auto applied = ApplyUndo(registry, access, targets.View(), perTarget);
    if (!applied) {
        return Result<void>::Failure(applied.Error());
    }

    if (applied.Value().failed == 0) {
        outcome.owners = static_cast<uint32>(targets.Size());
        outcome.fields = static_cast<uint32>(records.Size() + values.Size());
        outcome.handles = handles + weakHandles;
        outcome.weakHandles = weakHandles;
        outcome.externalFields = external;
        return Result<void>::Success();
    }

    // 쓴 owner만 같은 기록(지금은 적용 전 내용)으로 되돌린다.
    usize written = 0;
    for (usize index = 0; index < targets.Size(); ++index) {
        if (perTarget[index] == ErrorCode::None) {
            targets[written++] = targets[index];
        }
    }

    const ErrorCode first = applied.Value().firstError;
    if (written != 0) {
        const Span<const UndoTarget> back(targets.Data(), written);
        const Span<ErrorCode> backResults(results.Data(), written);
        auto reverted = ApplyUndo(registry, access, back, backResults);
        for (usize index = 0; index < written; ++index) {
            const ErrorCode error = reverted ? backResults[index] : reverted.Error();
            if (error == ErrorCode::None) {
                continue;
            }

            Log::Error(LogObjectReplace,
                       "Object #{Slot} keeps replaced references after a failed reference "
                       "replacement because restoring it failed ({Error})",
                       back[index].object.slot, ErrorCodeName(error));
            ++outcome.unreverted;
        }
    }

    return Result<void>::Failure(first);
}

} // namespace rocks

#endif
