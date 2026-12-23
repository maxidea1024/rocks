#include "ObjectArrayField.h"

#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>

// 범용 객체 배열 필드 읽기다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.4절
// 6항 a).
namespace rocks::ui {

bool IsObjectArrayField(const TypeLease& type, Guid field, TypeId* elementType) noexcept {
    const usize index = type.FieldIndex(field);
    if (index == TypeLease::NoField) {
        return false;
    }

    const FieldSchema& schema = type.Schema().fields[index];
    if (schema.value.kind != ValueKind::Array ||
        schema.element.kind != ValueKind::ObjectReference) {
        return false;
    }

    if (elementType != nullptr) {
        *elementType = schema.element.type;
    }

    return true;
}

Result<void> ReadObjectArrayField(ObjectRegistry& objects, ObjectHandle object, Guid field,
                                  Array<ObjectHandle>& out) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    {
        auto type = objects.AcquireType(access, object);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (type.Value().FieldIndex(field) == TypeLease::NoField) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!IsObjectArrayField(type.Value(), field)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    const PathStep whole{field};
    return PathReadReferences(objects, access, PathTarget(object), PropertyPath{{&whole, 1}}, out);
}

} // namespace rocks::ui
