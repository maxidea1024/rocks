#include <Abilities/AttributeRef.h>
#include <Abilities/AttributeSet.generated.h>
#include <Core/Text/NamePool.h>
#include <Object/TypeRegistry.h>

namespace rocks {

Result<AttributeKey> AttributeRef::Resolve(TypeRegistry& types, NamePool& names) const noexcept {
    auto type = set.Resolve(types);
    if (!type) {
        return Result<AttributeKey>::Failure(type.Error());
    }

    auto name = names.Acquire(attribute);
    if (!name) {
        return Result<AttributeKey>::Failure(name.Error());
    }

    const AttributeKey key = AttributeKey::Find(type.Value().Schema(), name.Value().View());
    return key.IsValid() ? Result<AttributeKey>::Success(key)
                         : Result<AttributeKey>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
