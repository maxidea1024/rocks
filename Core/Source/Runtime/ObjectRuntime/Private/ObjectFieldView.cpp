#include <Object/ObjectFieldView.h>

#include "PropertyPathInternal.h"
#include <Core/Move.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectFieldShape.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>

// 객체 필드의 읽기 전용 값 자리다(Docs/Design/StateTree 12.10절).
namespace rocks {

void ObjectFieldView::Close() noexcept {
    value_ = nullptr;
    pin_.Reset();
    borrow_ = Borrow<Object>{};
    box_.Reset();
}

Result<void> ObjectFieldView::Open(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle object, TypeId classType, const Guid& field,
                                   const ObjectFieldShape* expected) noexcept {
    Close();
    // getter·host와 빌린 주소는 실행 문맥을 본다.
    ObjectAccessScope scope(access);
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsA(classType)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const usize index = type.Value().FieldIndex(field);
    if (index == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (expected != nullptr && !ObjectFieldShape::Of(type.Value(), index).Matches(*expected)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const RuntimeFieldOps* const ops = type.Value().FieldOps(index);
    if (ops != nullptr && (ops->getter != nullptr || ops->external != nullptr)) {
        const PathStep step{field};
        if (auto detached = PathDetach(registry, access, PathTarget(object),
                                       PropertyPath{Span<const PathStep>(&step, 1)}, box_);
            !detached) {
            return detached;
        }

        value_ = box_.Value();
        return Result<void>::Success();
    }

    auto borrowed = registry.Resolve<Object>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto address = borrowed.Value().Get();
    if (!address) {
        return Result<void>::Failure(address.Error());
    }

    auto located =
        detail::PathRunner::Locate(registry, access, type.Value(), index, address.Value());
    if (!located) {
        return Result<void>::Failure(located.Error());
    }

    // 값을 복사하는 쪽의 할당이 이 객체를 바꾸지 못하게 한다.
    auto pin = registry.PinForEncode(access, object);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    borrow_ = Move(borrowed.Value());
    pin_ = Move(pin.Value());
    value_ = located.Value().address;
    return Result<void>::Success();
}

} // namespace rocks
