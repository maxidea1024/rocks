#include "StateTreeExecutionCore.h"
#include "../StateTreeCopyValues.h"
#include "../StateTreeLog.h"

#include <Object/ValueLocation.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeParameterRef.h>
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

// value가 묶음의 형식 지움 배열이면 원소마다 옮긴다(소스 자리가 C++ 배열이어도).
StateTreeCopyKind KindFor(const StateTreePropertyReference& reference,
                          const StateTreeCopyEnd& value) noexcept {
    return value.erasedCopy != nullptr ? StateTreeCopyKind::PromoteArray : reference.kind;
}

bool CanMove(StateTreeCopyKind kind, const StateTreeCopyEnd& from,
             const StateTreeCopyEnd& to) noexcept {
    return kind != StateTreeCopyKind::PromoteArray ||
           (from.elementAddress != nullptr && to.elementAddress != nullptr &&
            to.arrayResize != nullptr &&
            (from.elementSlotAccess != nullptr || to.elementSlotAccess != nullptr ||
             (to.elementOps != nullptr && to.elementOps->copy != nullptr)));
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

    void* const value = ReferenceValue(reference);
    return value != nullptr ? Resolved::Success(value) : Resolved::Failure(ErrorCode::NotFound);
}

Result<StateTreeExecutionCore::FollowedReference>
StateTreeExecutionCore::FollowReference(StateTreeIndex16 index) noexcept {
    using Followed = Result<FollowedReference>;
    // ref를 담은 struct를 통째로 복사하면 번호도 따라가므로 ref가 돌아서 자기를 가리킬 수 있다.
    // 참조 표의 줄마다 자리가 하나라 모든 표의 줄 수보다 많이 이어 가면 순환이다.
    usize limit = 0;
    for (const UniquePtr<StateTreeInstanceTree>& tree : data_.trees_) {
        limit += tree->templ->PropertyReferences().Size();
    }

    FollowedReference followed{tree_->id, index};
    for (usize count = 0;; ++count) {
        const TreeScope scope(*this, followed.tree);
        const StateTreePropertyReference& reference = ReferenceAt(followed.index);
        if (!reference.indirect) {
            return Followed::Success(followed);
        }

        if (count == limit) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) property reference {Index} refers back to itself",
                       templ_->AssetName(), followed.index.value);
            return Followed::Failure(ErrorCode::NotReady);
        }

        const void* const value = ReferenceValue(reference);
        if (value == nullptr) {
            return Followed::Failure(ErrorCode::NotFound);
        }

        followed.index = static_cast<const StateTreeParameterRef*>(value)->index;
        if (reference.sourceHandle.source == StateTreeDataSourceType::GlobalParameterData) {
            // 첫 tree의 전역 매개변수에는 ref를 채울 상태가 없다.
            followed.tree = tree_->callerTreeId;
        }

        if (!followed.index.IsValid() || followed.tree == 0) {
            return Followed::Failure(ErrorCode::NotReady);
        }
    }
}

void* StateTreeExecutionCore::ReferenceValue(const StateTreePropertyReference& reference) noexcept {
    void* root = nullptr;
    ObjectHandle object;
    if (!FindSourceRoot(reference.sourceHandle, reference.sourceType, root, object)) {
        return nullptr;
    }

    // 컴파일은 매개변수·노드 instance·event만 가리키게 한다(객체 소스는 없다).
    if (root == nullptr) {
        platform::Fatal("StateTree property reference source is an object");
    }

    return ResolveValueSteps(
        templ_->CopySteps().Slice(reference.source.stepsBegin, reference.source.stepsCount), root);
}

Result<void> StateTreeExecutionCore::ReadReference(StateTreeIndex16 index,
                                                   const StateTreePropertyRefType& type,
                                                   const StateTreeCopyEnd& end,
                                                   void* value) noexcept {
    auto followed = FollowReference(index);
    if (!followed) {
        return Result<void>::Failure(followed.Error());
    }

    const TreeScope scope(*this, followed.Value().tree);
    index = followed.Value().index;
    auto source = ResolveReference(index, type);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    const StateTreePropertyReference& reference = ReferenceAt(index);
    StateTreePropertyCopy copy;
    copy.kind = KindFor(reference, end);
    if (!CanMove(copy.kind, reference.source, end)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return StateTreeCopyValues::Copy(copy, reference.source, source.Value(), end, value,
                                     data_.allocator_);
}

Result<void> StateTreeExecutionCore::WriteReference(StateTreeIndex16 index,
                                                    const StateTreePropertyRefType& type,
                                                    const StateTreeCopyEnd& end,
                                                    const void* value) noexcept {
    auto followed = FollowReference(index);
    if (!followed) {
        return Result<void>::Failure(followed.Error());
    }

    const TreeScope scope(*this, followed.Value().tree);
    index = followed.Value().index;
    auto target = ResolveReference(index, type);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    const StateTreePropertyReference& reference = ReferenceAt(index);
    if (IsEventReference(reference)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    StateTreePropertyCopy copy;
    copy.kind = KindFor(reference, end);
    if (!CanMove(copy.kind, end, reference.source)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 복사 방향의 소스는 읽기만 한다(원소 주소 함수가 쓰기 가능한 주소를 받는다).
    return StateTreeCopyValues::Copy(copy, end, const_cast<void*>(value), reference.source,
                                     target.Value(), data_.allocator_);
}

bool StateTreeExecutionCore::HasReferenceValue(StateTreeIndex16 index,
                                               const StateTreePropertyRefType& type) noexcept {
    auto followed = FollowReference(index);
    if (!followed) {
        return false;
    }

    const TreeScope scope(*this, followed.Value().tree);
    return ResolveReference(followed.Value().index, type).IsOk();
}

void* StateTreeExecutionCore::ReferenceAddress(StateTreeIndex16 index,
                                               const StateTreePropertyRefType& type) noexcept {
    auto followed = FollowReference(index);
    if (!followed) {
        return nullptr;
    }

    const TreeScope scope(*this, followed.Value().tree);
    index = followed.Value().index;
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
    const Span<const StateTreePropertyReference> references = templ_->PropertyReferences();
    if (index.value >= references.Size()) {
        platform::Fatal("StateTree property reference is out of range");
    }

    return references[index.value];
}

} // namespace rocks
