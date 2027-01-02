#include "AssetStructRow.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectFieldView.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>

namespace rocks::editor::detail {

namespace {

// `settings.goals[12].goal`이 넉넉히 들어가는 크기다.
constexpr usize RowPathBytes = 128;

// 줄의 이름이 key인 번호다.
Result<usize> FindRowIndex(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const AssetStructPlace& place, PropertyPathBuffer& path) noexcept {
    if (auto parsed = ParsePropertyPath(registry, access, place.object, place.list, path);
        !parsed) {
        return Result<usize>::Failure(parsed.Error());
    }

    const auto count = PathCount(registry, access, place.object, path.View());
    if (!count) {
        return Result<usize>::Failure(count.Error());
    }

    for (usize index = 0; index < count.Value(); ++index) {
        StringBuilder<RowPathBytes> text(registry.ObjectAllocator());
        auto read = text.TryAppendFormat("{}[{}].{}", place.list, index, place.keyField);
        if (read) {
            read = ParsePropertyPath(registry, access, place.object, text.View(), path);
        }

        FieldValue value(registry.ObjectAllocator());
        if (read) {
            read = PathRead(registry, access, place.object, path.View(), value);
        }

        if (!read) {
            return Result<usize>::Failure(read.Error());
        }

        if (value.kind != ValueKind::Name) {
            return Result<usize>::Failure(ErrorCode::TypeMismatch);
        }

        if (value.name == place.key) {
            return Result<usize>::Success(index);
        }
    }

    return Result<usize>::Failure(ErrorCode::NotFound);
}

} // namespace

Result<void> AssetStructRow::Find(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const AssetStructPlace& place) noexcept {
    const auto index = FindRowIndex(registry, access, place, path_);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    StringBuilder<RowPathBytes> text(registry.ObjectAllocator());
    auto found = text.TryAppendFormat("{}[{}]", place.list, index.Value());
    if (found) {
        found = ParsePropertyPath(registry, access, place.object, text.View(), path_);
    }

    if (!found) {
        return found;
    }

    auto type = registry.AcquireType(access, place.object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (auto resolved =
            ResolveObjectValueLocation(registry, access, type.Value(), path_.View(), {}, location_);
        !resolved) {
        return resolved;
    }

    if (location_.Kind() != ValueKind::Struct) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    object_ = place.object;
    objectType_ = type.Value().Id();
    return Result<void>::Success();
}

Result<void> AssetStructRow::Save(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  Allocator& allocator, Array<uint8>& out) const noexcept {
    auto type = registry.Types().AcquireValueType(Type(), TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    ObjectFieldView view(registry.ObjectAllocator());
    if (auto opened = view.Open(registry, access, object_, objectType_, Field()); !opened) {
        return opened;
    }

    // 주소만 얻고 고치지 않는다.
    const void* const value = At(const_cast<void*>(view.Value()));
    if (value == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto saved = SaveStructRecord(allocator, registry, access, type.Value(), value);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    out = Move(saved.Value());
    return Result<void>::Success();
}

} // namespace rocks::editor::detail
