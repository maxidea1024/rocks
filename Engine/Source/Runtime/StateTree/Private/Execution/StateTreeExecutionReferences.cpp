#include "StateTreeExecutionCore.h"
#include "../StateTreeCopyValues.h"

#include <Object/ValueLocation.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreePropertyReference.h>

// property ref의 소스 자리 찾기와 읽기·쓰기다(UE UE::StateTree::PropertyRefHelpers — Docs/Design/
// StateTree 8.7절). 소스 root는 binding 복사와 같은 길로 찾으므로 enter condition 안의 ref는 고르는
// 중인 상태의 임시 매개변수를 본다.
namespace rocks {

namespace {

// event는 보낸 뒤 바뀌지 않는다(SRD63 — 쓰기와 쓸 수 있는 주소를 주지 않는다).
bool IsEventReference(const StateTreePropertyReference& reference) noexcept {
    return reference.sourceHandle.source == StateTreeDataSourceType::StateEventData ||
           reference.sourceHandle.source == StateTreeDataSourceType::TransitionEventData;
}

} // namespace

Result<void*>
StateTreeExecutionCore::ResolveReference(StateTreeIndex16 index,
                                         const StateTreePropertyRefType& type) noexcept {
    using Resolved = Result<void*>;
    const StateTreePropertyReference& reference = ReferenceAt(index);
    if (reference.type != type) {
        return Resolved::Failure(ErrorCode::TypeMismatch);
    }

    void* root = nullptr;
    ObjectHandle object;
    if (!FindSourceRoot(reference.sourceHandle, reference.sourceType, root, object)) {
        return Resolved::Failure(ErrorCode::NotFound);
    }

    // 컴파일은 매개변수·노드 instance·event만 가리키게 한다(객체 소스는 없다).
    if (root == nullptr) {
        platform::Fatal("StateTree property reference source is an object");
    }

    void* const value = ResolveValueSteps(
        templ_.CopySteps().Slice(reference.source.stepsBegin, reference.source.stepsCount), root);
    return value != nullptr ? Resolved::Success(value) : Resolved::Failure(ErrorCode::NotFound);
}

Result<void> StateTreeExecutionCore::ReadReference(StateTreeIndex16 index,
                                                   const StateTreePropertyRefType& type,
                                                   const StateTreeCopyEnd& end,
                                                   void* value) noexcept {
    auto source = ResolveReference(index, type);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    const StateTreePropertyReference& reference = ReferenceAt(index);
    StateTreePropertyCopy copy;
    copy.kind = reference.kind;
    return StateTreeCopyValues::Copy(copy, reference.source, source.Value(), end, value,
                                     data_.allocator_);
}

Result<void> StateTreeExecutionCore::WriteReference(StateTreeIndex16 index,
                                                    const StateTreePropertyRefType& type,
                                                    const StateTreeCopyEnd& end,
                                                    const void* value) noexcept {
    auto target = ResolveReference(index, type);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    const StateTreePropertyReference& reference = ReferenceAt(index);
    if (IsEventReference(reference)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    StateTreePropertyCopy copy;
    copy.kind = reference.kind;
    // 복사 방향의 소스는 읽기만 한다(원소 주소 함수가 쓰기 가능한 주소를 받는다).
    return StateTreeCopyValues::Copy(copy, end, const_cast<void*>(value), reference.source,
                                     target.Value(), data_.allocator_);
}

void* StateTreeExecutionCore::ReferenceAddress(StateTreeIndex16 index,
                                               const StateTreePropertyRefType& type) noexcept {
    const StateTreePropertyReference& reference = ReferenceAt(index);
    if (IsEventReference(reference) || reference.source.slotAccess != nullptr ||
        reference.source.readBit != nullptr || reference.kind == StateTreeCopyKind::PromoteArray) {
        return nullptr;
    }

    auto value = ResolveReference(index, type);
    return value ? value.Value() : nullptr;
}

const StateTreePropertyReference&
StateTreeExecutionCore::ReferenceAt(StateTreeIndex16 index) const noexcept {
    const Span<const StateTreePropertyReference> references = templ_.PropertyReferences();
    if (index.value >= references.Size()) {
        platform::Fatal("StateTree property reference is out of range");
    }

    return references[index.value];
}

} // namespace rocks
