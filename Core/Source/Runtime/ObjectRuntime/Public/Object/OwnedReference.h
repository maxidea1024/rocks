#pragma once

#include <Object/ObjectRegistry.h>

namespace rocks {

// 형식을 모르는 호출자가 살아 있는 객체의 강한 참조를 쓸 때 함께 넘기는 소유 객체다(Docs/Design/
// GameNetworking 6.17절 — 복제 직렬화기가 쓴다). 호출자는 object의 Borrow를 쥐고 있어야 한다.
//
// 사용 예:
//   RuntimeReferenceOwner owner{.registry = &registry, .access = &access, .object = mesh};
//   ops.assignReference(owner, &meshPointer->material, material);
struct RuntimeReferenceOwner {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    ObjectHandle object{};
    // StructRefArray 원소 안을 쓰는 동안 그 원소의 자리다. RuntimeContainerOps::replaceOwned가
    // 정한다.
    const detail::StructElementLocation* element = nullptr;
};

namespace detail {

// 살아 있는 소유 객체의 참조 멤버를 쓴다. StructRefArray 원소 안이면 그 원소의 자리로, 아니면 소유
// 객체 저장소 안의 주소로 쓴다. 오류: ObjectRegistry::SetReference·SetElementReference의 오류, 쓰는
// 도중에 나간 통지를 받은 코드가 원소가 든 컨테이너를 바꿨으면 Busy(값은 썼지만 field가 이미 없을
// 수 있으므로 그 원소를 더 쓰지 않는다).
template <class T>
Result<void> SetOwnedReference(const RuntimeReferenceOwner& owner, ObjectRef<T>& field,
                               ObjectHandle target) noexcept {
    if (owner.element == nullptr) {
        return owner.registry->SetReference(*owner.access, owner.object, field, target);
    }

    // 통지 묶음 안이어도 모을 메모리가 없으면 통지가 바로 나간다.
    const StructRefArrayStorage& storage = *owner.element->storage;
    const uint32 revision = storage.revision;
    auto set = owner.registry->SetElementReference(*owner.access, owner.object, *owner.element,
                                                   field, target);
    if (set && storage.revision != revision) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return set;
}

template <class T>
struct ReferenceAssign {
    static constexpr RuntimeReferenceAssignFunction Function = nullptr;
};

template <class T>
struct ReferenceAssign<ObjectRef<T>> {
    static Result<void> Assign(const RuntimeReferenceOwner& owner, void* field,
                               ObjectHandle target) noexcept {
        auto& reference = *static_cast<ObjectRef<T>*>(field);
        return reference.Handle() == target ? Result<void>::Success()
                                            : SetOwnedReference(owner, reference, target);
    }

    static constexpr RuntimeReferenceAssignFunction Function = &Assign;
};

// T가 ObjectRef면 그 값을 쓰는 함수이고 아니면 null이다(RuntimeFieldOps::assignReference).
template <class T>
constexpr RuntimeReferenceAssignFunction ReferenceAssignOf() noexcept {
    return ReferenceAssign<T>::Function;
}

} // namespace detail
} // namespace rocks
