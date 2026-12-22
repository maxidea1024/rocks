#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Platform/Fatal.h>
#include <StateTree/Runtime/StateTreeRuntimePropertyFunction.h>

// 복사 묶음의 property function을 부른다(UE CopyBatchInternal의 앞부분·EvaluatePropertyFunctions… —
// Docs/Design/StateTree 10.7절).
namespace rocks {

namespace {

constexpr uint32 StateTreeNestedFunctionScopeTag = 0x53544646; // "STFF"

} // namespace

StateTreeExecutionCore::FunctionScope::FunctionScope(StateTreeExecutionCore& core,
                                                     const StateTreeCopyBatch& batch) noexcept
    : core_(core), previous_(core.functions_) {
    StateTreeInstanceData& data = core.data_;
    void* memory = data.functionScope_.Data();
    if (data.functionScopeInUse_) {
        auto allocated = data.allocator_.Allocate(
            batch.functionScopeSize, batch.functionScopeAlignment, StateTreeNestedFunctionScopeTag);
        if (!allocated) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) property function instances can't be made: {Code}",
                       core.templ_->AssetName(), ErrorCodeName(allocated.Error()));
            return;
        }

        owned_ = allocated.Value();
        memory = owned_;
    } else {
        data.functionScopeInUse_ = true;
        leased_ = true;
    }

    core.functions_ = FunctionFrame{&batch, static_cast<uint8*>(memory), 0};
    ready_ = core.MakeScopeInstances(memory, batch.functionsBegin,
                                     batch.functionsEnd - batch.functionsBegin, made_);
}

StateTreeExecutionCore::FunctionScope::~FunctionScope() noexcept {
    if (made_ != 0) {
        const FunctionFrame& frame = core_.functions_;
        core_.DestroyScopeInstances(frame.memory, frame.batch->functionsBegin, made_);
    }

    core_.functions_ = previous_;
    if (owned_ != nullptr && !core_.data_.allocator_.Deallocate(owned_)) {
        platform::Fatal("StateTree function scope ownership mismatch");
    }

    if (leased_) {
        core_.data_.functionScopeInUse_ = false;
    }
}

bool StateTreeExecutionCore::ExecuteFunctions() noexcept {
    const StateTreeCopyBatch& batch = *functions_.batch;
    const uint32 count = batch.functionsEnd - batch.functionsBegin;
    for (uint32 offset = 0; offset < count; ++offset) {
        const StateTreeRuntimePropertyFunction& function =
            FunctionAt(batch.functionsBegin + offset);
        const StateTreeIndex16 inputs = function.BindingsBatch();
        const StateTreeCopyBatchResult copied = inputs.IsValid()
                                                    ? CopyBatch(inputs, BindingTarget(function))
                                                    : StateTreeCopyBatchResult::Copied;
        if (copied == StateTreeCopyBatchResult::Failed) {
            return false;
        }

        // 읽지 못한 입력으로 계산한 값은 쓰지 않는다(SRD77).
        if (copied == StateTreeCopyBatchResult::Skipped) {
            continue;
        }

        CallNode(batch.functionState, function, [&]() noexcept { function.Execute(context_); });
        functions_.ready |= uint64{1} << offset;
    }

    return true;
}

const StateTreeRuntimePropertyFunction&
StateTreeExecutionCore::FunctionAt(uint32 nodeIndex) const noexcept {
    const StateTreeRuntimeNode& node = templ_->Node(nodeIndex);
    if (node.Kind() != StateTreeNodeKind::PropertyFunction) {
        platform::Fatal("StateTree node is not a property function");
    }

    return static_cast<const StateTreeRuntimePropertyFunction&>(node);
}

bool StateTreeExecutionCore::FindFunctionResult(StateTreeDataHandle handle,
                                                void*& memory) const noexcept {
    // 컴파일은 함수의 결과를 그 주인의 묶음에서만 읽게 한다.
    const StateTreeCopyBatch* const batch = functions_.batch;
    const uint32 count = batch != nullptr ? batch->functionsEnd - batch->functionsBegin : 0u;
    for (uint32 offset = 0; offset < count; ++offset) {
        const StateTreeRuntimeNode& node = templ_->Node(batch->functionsBegin + offset);
        if (node.InstanceDataHandle().index != handle.index) {
            continue;
        }

        if ((functions_.ready & (uint64{1} << offset)) == 0) {
            return false;
        }

        memory = functions_.memory + node.EvaluationScopeOffset();
        return true;
    }

    platform::Fatal("StateTree property function result is read outside its binding target");
}

uint8* StateTreeExecutionCore::ScopeOf(const StateTreeRuntimeNode& node) const noexcept {
    return node.Kind() == StateTreeNodeKind::PropertyFunction
               ? functions_.memory
               : static_cast<uint8*>(data_.evaluationScope_.Data());
}

} // namespace rocks
