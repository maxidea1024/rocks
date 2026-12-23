#include "StateTreeExecutionCore.h"

#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreePropertyRef.h>

// property ref의 형식 없는 읽기·쓰기다(Docs/Design/StateTree 8.7절). 자리 찾기와 복사는 실행 핵심이
// 한다(StateTreeExecutionReferences.cpp).
namespace rocks {

Result<void> StateTreePropertyRef::Read(StateTreeExecutionContext& context,
                                        const StateTreePropertyRefType& type,
                                        const StateTreeCopyEnd& end, void* value) const noexcept {
    StateTreeExecutionCore* const core = context.CallbackCore();
    if (!IsBound() || core == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return core->ReadReference(index, type, end, value);
}

Result<void> StateTreePropertyRef::Write(StateTreeExecutionContext& context,
                                         const StateTreePropertyRefType& type,
                                         const StateTreeCopyEnd& end,
                                         const void* value) const noexcept {
    StateTreeExecutionCore* const core = context.CallbackCore();
    if (!IsBound() || core == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return core->WriteReference(index, type, end, value);
}

void* StateTreePropertyRef::Address(StateTreeExecutionContext& context,
                                    const StateTreePropertyRefType& type) const noexcept {
    StateTreeExecutionCore* const core = context.CallbackCore();
    return IsBound() && core != nullptr ? core->ReferenceAddress(index, type) : nullptr;
}

} // namespace rocks
