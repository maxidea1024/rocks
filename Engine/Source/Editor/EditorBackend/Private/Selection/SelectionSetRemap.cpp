#include <EditorBackend/Selection/SelectionSet.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/ObjectRemap.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

// 선택 집합의 reload remap이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.4절, 15장
// 15.13절 2).
namespace rocks::editor {

Result<bool> SelectionSet::Remap(const ObjectRemapInput& input) noexcept {
    TransactionHistory& history = document_.History();
    if (!history.IsReplacingObjects()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (input.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    ObjectRemapTable table(allocator_);
    Array<ObjectHandle> next(allocator_);
    Result<void> prepared = table.Build(input);
    if (!prepared && prepared.Error() == ErrorCode::InvalidArgument) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (prepared) {
        prepared = next.TryReserve(elements_.Size());
    }

    if (prepared) {
        prepared = index_.Reserve(elements_.Size());
    }

    if (!prepared) {
        // 옛 handle을 남기지 않는다.
        Log::Warning(LogEditorBackend,
                     "The selection could not be remapped after the Sparks reload ({Error}); it "
                     "was cleared",
                     ErrorCodeName(prepared.Error()));
        if (elements_.IsEmpty()) {
            return Result<bool>::Success(false);
        }

        elements_.Clear();
        index_.Clear();
        Changed(SelectionCause::Reinstanced);
        return Result<bool>::Success(true);
    }

    bool changed = false;
    for (const ObjectHandle handle : elements_) {
        const ObjectHandle mapped = table.Map(handle);
        if (mapped.IsNull() || !document_.Contains(mapped)) {
            changed = true;
            continue;
        }

        if (!(mapped == handle)) {
            changed = true;
            // 새 handle이 이미 원소면 옛 자리를 뺀다(색인은 아직 옛 목록이다 — to는 서로 다르다).
            if (index_.Contains(mapped)) {
                continue;
            }
        }

        (void)next.TryPushBack(mapped); // 확보했다
    }

    // handle이 같아도 형이 새 revision이면 Inspector가 새 스키마로 다시 지어야 한다. 형을 읽지
    // 못하면 바뀐 것으로 알린다(옛 스키마를 그대로 두지 않는다).
    bool revised = false;
    for (usize index = 0; !revised && table.HasRevisedTypes() && index < next.Size(); ++index) {
        auto lease = history.Registry().AcquireType(history.Access(), next[index]);
        if (!lease) {
            Log::Warning(LogEditorBackend,
                         "The selection could not check the revised types after the Sparks reload "
                         "({Error}); it is reported as reinstanced",
                         ErrorCodeName(lease.Error()));
            revised = true;
            break;
        }

        revised = table.IsRevised(lease.Value().Id());
    }

    if (!changed && !revised) {
        return Result<bool>::Success(false);
    }

    if (changed) {
        Replace(next);
    }

    Changed(SelectionCause::Reinstanced);
    return Result<bool>::Success(true);
}

Result<bool> SelectionSet::ClearReinstanced() noexcept {
    if (!document_.History().IsReplacingObjects()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (elements_.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    elements_.Clear();
    index_.Clear();
    Changed(SelectionCause::Reinstanced);
    return Result<bool>::Success(true);
}

} // namespace rocks::editor
