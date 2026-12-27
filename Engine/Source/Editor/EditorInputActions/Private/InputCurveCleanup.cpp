#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorInputActionsLog.h"
#include "InputCurveAssets.h"
#include "InputCurveCleanup.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

namespace rocks::editor {

InputCurveCleanup::~InputCurveCleanup() noexcept {
    Release();
}

Result<void> InputCurveCleanup::Start(const InputCurveCleanupArgs& args) noexcept {
    if (isStarted_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.packages == nullptr || args.document == nullptr || args.commands == nullptr ||
        args.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto added = args.document->History().AddClosingListener(*this);
    if (added) {
        args_ = args;
        isStarted_ = true;
    }

    return added;
}

void InputCurveCleanup::Release() noexcept {
    if (isStarted_) {
        args_.document->History().RemoveClosingListener(*this);
        isStarted_ = false;
    }
}

void InputCurveCleanup::OnTransactionClosing(TransactionHistory& history, uint64) noexcept {
    // 기록부는 모든 에셋 문서가 나눠 쓴다. 남의 편집이나 바꾼 것이 없는 편집에 끼어들지 않는다.
    if (args_.document->IsReadOnly() || !history.HasOpenEdit(args_.object)) {
        return;
    }

    // 정리하지 못해도 데이터는 맞다. 다음 편집이 다시 정리한다.
    if (auto cleaned = Clean(); !cleaned) {
        Log::Warning(LogEditorInputActions,
                     "The unused curve assets of the input asset could not be removed ({Error})",
                     ErrorCodeName(cleaned.Error()));
    }
}

Result<void> InputCurveCleanup::Clean() noexcept {
    ObjectRegistry& registry = args_.packages->Registry();
    const ObjectAccessContext access = args_.packages->Access();
    const Result<bool> unused = HasUnusedInputCurves(registry, access, args_.object);
    if (!unused || !unused.Value()) {
        return unused ? Result<void>::Success() : Result<void>::Failure(unused.Error());
    }

    const Result<InputCurveFields> fields = InputCurveFieldsOf(registry, access, args_.object);
    if (!fields) {
        return Result<void>::Failure(fields.Error());
    }

    CommandHeader header;
    header.document = args_.document->Id();
    const CommandResult result = args_.commands->EditFields(
        header, Span<const ObjectHandle>(&args_.object, 1), fields.Value().ids,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&registry, &access](ObjectHandle object, uint32) noexcept {
                return RemoveUnusedInputCurves(registry, access, object);
            }),
        "Remove Unused Curve Assets");
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
