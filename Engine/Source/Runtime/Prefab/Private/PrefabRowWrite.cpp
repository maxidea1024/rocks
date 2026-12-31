#include "PrefabRowWrite.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Object/PathTarget.h>
#include <Object/PreparedReferences.h>
#include <Object/PropertyPath.h>

// 본문 → 중첩 참조 행 쓰기 공용 부품이다(Docs/Design/Prefab 15.24·15.25·15.29.10절).
namespace rocks::prefab_row_write {

namespace {

constexpr LogCategory LogPrefabRowWrite{"Prefab"};

// ResolvePathFields NotFound의 갈래다(15.25절).
enum class MissingStep : uint8 {
    // 에디터 데이터를 뺀 빌드의 EditorOnly 필드다(행을 진단 없이 건너뛴다).
    EditorOnly,
    // 스키마에 없는 필드다(클래스가 바뀜 — 고아).
    Unknown,
    // 앞 단계가 struct가 아니다(비어 있는 InstancedStruct 등 — 타입 진단).
    Shape
};

// referrer 클래스 스키마를 최상위 → struct 멤버·struct 원소 순서로 따라가 없는 단계를 가른다.
MissingStep FindMissingStep(const TypeLease& lease, const PrefabCrossReference& row) noexcept {
    StructView view{};
    for (usize step = 0; step < row.path.Size(); ++step) {
        const bool top = step == 0;
        const TypeSchema& owner = top ? lease.Schema() : view.Schema();
        const Guid id = row.path[step].field;
        const usize index = top ? lease.FieldIndex(id) : view.FieldIndex(id);
        if (index == TypeLease::NoField) {
            return IsEditorOnlyFieldId(owner, id) ? MissingStep::EditorOnly : MissingStep::Unknown;
        }

        if (step + 1 == row.path.Size()) {
            break;
        }

        view = top ? lease.FieldStruct(index) : view.FieldStruct(index);
        if (view.IsEmpty()) {
            return MissingStep::Shape;
        }
    }

    return MissingStep::Shape;
}

// 두 행이 같은 referrer의 같은 컨테이너 원소인지다(마지막 단계 index만 다르다).
bool SameContainer(const PrefabCrossReference& left, const PrefabCrossReference& right) noexcept {
    if (left.referrer != right.referrer || left.path.Size() != right.path.Size()) {
        return false;
    }

    const usize last = left.path.Size() - 1;
    for (usize index = 0; index < last; ++index) {
        const LevelExpandedReferenceStep& a = left.path[index];
        const LevelExpandedReferenceStep& b = right.path[index];
        if (!(a.field == b.field) || a.indexed != b.indexed || a.index != b.index) {
            return false;
        }
    }

    return left.path[last].field == right.path[last].field &&
           left.path[last].indexed == right.path[last].indexed;
}

} // namespace

PropertyPath RowPath(const PrefabCrossReference& row,
                     PathStep (&steps)[MaxPropertyPathSteps]) noexcept {
    for (usize index = 0; index < row.path.Size(); ++index) {
        const LevelExpandedReferenceStep& saved = row.path[index];
        steps[index].fieldId = saved.field;
        steps[index].index = saved.indexed ? saved.index : 0;
        steps[index].selector = saved.indexed ? PathSelector::Index : PathSelector::None;
    }

    return PropertyPath{Span<const PathStep>(steps, row.path.Size())};
}

RowWriter::RowWriter(Allocator& allocator, bool cooked, AssetId asset, AssetDiagnostic* failure,
                     RowIssueSink issue, void* issueUser) noexcept
    : allocator_(allocator), cooked_(cooked), asset_(asset), failure_(failure), issue_(issue),
      issueUser_(issueUser), slots_(allocator), referrers_(allocator), targets_(allocator) {
}

Result<void> RowWriter::Prepare(Span<const PrefabCrossReference> rows) noexcept {
    rows_ = rows;
    slots_.Clear();
    referrers_.Clear();
    targets_.Clear();
    if (!slots_.TryResize(rows.Size()) || !referrers_.TryResize(rows.Size()) ||
        !targets_.TryResize(rows.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (ExpandRowSlot& slot : slots_) {
        slot = ExpandRowSlot::Skip;
    }

    return Result<void>::Success();
}

Result<void> RowWriter::Fail(ErrorCode error, AssetDiagnosticCode code) const noexcept {
    if (failure_ != nullptr) {
        *failure_ = AssetDiagnostic{};
        failure_->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure_->error = error;
        failure_->asset = asset_;
    }

    return Result<void>::Failure(error);
}

Result<void> RowWriter::Issue(AssetDiagnosticCode code, usize row) noexcept {
    if (auto reported = issue_(issueUser_, code, row); !reported) {
        return Fail(reported.Error());
    }

    // Cooked는 고아·타입 진단을 실패로 바꾼다(override 항목과 같은 13.6.4절 규칙 — 지운 대상은
    // 진단만).
    const bool rejected = code == AssetDiagnosticCode::PrefabOverrideOrphaned ||
                          code == AssetDiagnosticCode::PrefabOverrideTypeMismatch;
    if (cooked_ && rejected) {
        Log::Error(LogPrefabRowWrite,
                   "Prefab {Prefab} reference row {Row} is orphaned or mismatched ({Code}); a "
                   "cooked expansion rejects it",
                   asset_.value, row, AssetDiagnosticName(code));
        return Fail(ErrorCode::InvalidArgument, code);
    }

    return Result<void>::Success();
}

Result<void> RowWriter::RowFailed(usize row, ErrorCode error, PropertyPathError reason) noexcept {
    // 쓰기의 TypeMismatch는 대상 타입이 자리 기대 타입과 다름이고(모양은 분류가 이미 봤다), 경로가
    // 닿을 수 없는 값·묶음 값은 참조가 아닌 자리다.
    const bool unreachable =
        error == ErrorCode::Unsupported &&
        (reason == PropertyPathError::NoPathAccess || reason == PropertyPathError::AggregateValue);
    if (error == ErrorCode::TypeMismatch || unreachable) {
        return Issue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, row);
    }

    if (error == ErrorCode::OutOfMemory) {
        return Fail(error);
    }

    if (error == ErrorCode::InvalidArgument && reason == PropertyPathError::IndexOutOfRange) {
        Log::Error(LogPrefabRowWrite,
                   "Prefab {Prefab} reference row {Row} does not fit its referrer's body (an "
                   "element index past the end)",
                   asset_.value, row);
        return Fail(ErrorCode::CorruptData);
    }

    Log::Error(LogPrefabRowWrite,
               "Prefab {Prefab} reference row {Row} could not be written: {Error} (path reason "
               "{Reason})",
               asset_.value, row, ErrorCodeName(error), static_cast<uint32>(reason));
    return Fail(error);
}

Result<void> RowWriter::Classify(ConstructionContext& transaction, ObjectRegistry& registry,
                                 const ObjectAccessContext& access, usize row,
                                 ObjectHandle referrer, ObjectHandle target) noexcept {
    slots_[row] = ExpandRowSlot::Skip;
    referrers_[row] = referrer;
    targets_[row] = target;
    if (target.IsNull()) {
        return Issue(AssetDiagnosticCode::PrefabReferenceToRemovedNode, row);
    }

    const PrefabCrossReference& saved = rows_[row];
    PathStep steps[MaxPropertyPathSteps];
    PathFieldChain chain;
    auto resolved = ResolvePathFields(registry, access, PathTarget::Staged(transaction, referrer),
                                      RowPath(saved, steps), chain);
    if (!resolved) {
        const ErrorCode error = resolved.Error();
        if (error == ErrorCode::TypeMismatch || error == ErrorCode::Unsupported) {
            return Issue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, row);
        }

        if (error != ErrorCode::NotFound) {
            return RowFailed(row, error, PropertyPathError::None);
        }

        auto lease = transaction.AcquireType(referrer);
        if (!lease) {
            return Fail(lease.Error());
        }

        switch (FindMissingStep(lease.Value(), saved)) {
        case MissingStep::EditorOnly:
            return Result<void>::Success();
        case MissingStep::Unknown:
            return Issue(AssetDiagnosticCode::PrefabOverrideOrphaned, row);
        case MissingStep::Shape:
            break;
        }

        return Issue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, row);
    }

    // 사슬 플래그(15.25절): Cooked의 EditorOnly는 진단 없이 건너뛰고, Transient(저장하지 않는
    // 자리)는 타입 진단이다.
    uint32 flags = 0;
    for (usize step = 0; step < chain.count; ++step) {
        flags |= chain.fields[step]->flags;
    }

    if (cooked_ && HasFlag(flags, FieldFlags::EditorOnly)) {
        return Result<void>::Success();
    }

    const ExpandRowSlot classified = ExpandClassifyRow(chain, saved);
    if (HasFlag(flags, FieldFlags::Transient) || classified == ExpandRowSlot::Mismatch) {
        return Issue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, row);
    }

    slots_[row] = classified;
    return Result<void>::Success();
}

Result<void> RowWriter::WriteStrong(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ConstructionContext& transaction) noexcept {
    // 같은 컨테이너의 이웃 원소 행은 준비 사본 하나로 모은다.
    PathStep steps[MaxPropertyPathSteps];
    FieldValue value(allocator_);
    value.kind = ValueKind::ObjectReference;
    for (usize index = 0; index < rows_.Size();) {
        if (slots_[index] == ExpandRowSlot::Strong) {
            value.reference = targets_[index];
            PropertyPathFailure reason;
            if (auto written =
                    PathWrite(registry, access, PathTarget::Staged(transaction, referrers_[index]),
                              RowPath(rows_[index], steps), value, nullptr, &reason);
                !written) {
                if (auto failed = RowFailed(index, written.Error(), reason.reason); !failed) {
                    return failed;
                }
            }

            ++index;
            continue;
        }

        if (slots_[index] != ExpandRowSlot::StrongElement) {
            ++index;
            continue;
        }

        usize end = index + 1;
        while (end < rows_.Size() && slots_[end] == ExpandRowSlot::StrongElement &&
               SameContainer(rows_[index], rows_[end])) {
            ++end;
        }

        if (auto written = WriteElements(registry, access, transaction, index, end); !written) {
            return written;
        }

        index = end;
    }

    return Result<void>::Success();
}

Result<void> RowWriter::WriteElements(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ConstructionContext& transaction, usize first,
                                      usize end) noexcept {
    PreparedReferences stage(allocator_);
    const PathTarget target =
        PathTarget::Staged(transaction, referrers_[first]).WithReferences(stage);
    FieldValue value(allocator_);
    value.kind = ValueKind::ObjectReference;
    PathStep steps[MaxPropertyPathSteps];
    for (usize index = first; index < end; ++index) {
        value.reference = targets_[index];
        PropertyPathFailure reason;
        if (auto written = PathWrite(registry, access, target, RowPath(rows_[index], steps), value,
                                     nullptr, &reason);
            !written) {
            if (auto failed = RowFailed(index, written.Error(), reason.reason); !failed) {
                return failed;
            }
        }
    }

    // 모든 원소가 타입 진단이면 사본이 묶이지 않았다(바꿀 것이 없다).
    if (!stage.IsReady()) {
        return Result<void>::Success();
    }

    if (auto prepared = stage.PreparePublish(); !prepared) {
        return Fail(prepared.Error());
    }

    // 원소마다 검증을 마친 뒤의 게시 실패는 묶음 전체가 빠지므로 해석 실패다(15.25절).
    if (auto published = stage.Publish(); !published) {
        if (published.Error() != ErrorCode::OutOfMemory) {
            Log::Error(LogPrefabRowWrite,
                       "Prefab {Prefab} reference rows {First}..{Last} could not publish their "
                       "array: {Error}",
                       asset_.value, first, end - 1, ErrorCodeName(published.Error()));
        }

        return Fail(published.Error());
    }

    return Result<void>::Success();
}

Result<void> RowWriter::RestoreWeak(ObjectRegistry& registry,
                                    const ObjectAccessContext& access) noexcept {
    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < slots_.Size(); ++index) {
        if (slots_[index] != ExpandRowSlot::Weak) {
            continue;
        }

        PropertyPathFailure reason;
        if (auto restored =
                PathRestoreWeakReference(registry, access, referrers_[index],
                                         RowPath(rows_[index], steps), targets_[index], &reason);
            !restored) {
            if (auto failed = RowFailed(index, restored.Error(), reason.reason); !failed) {
                return failed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::prefab_row_write
