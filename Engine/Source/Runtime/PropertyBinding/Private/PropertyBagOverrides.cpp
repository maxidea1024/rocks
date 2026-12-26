#include <Core/Move.h>
#include <Object/PropertyBagLayout.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBagOverrides.h>

// 바꾼 매개변수를 기본값에 얹는다(Docs/Design/StateTree 10.9절).
namespace rocks {

namespace {

// 값을 옮겨 볼 수 있는 짝인지다. struct는 형식이 같아야 하고, enum은 형식이 남아 있어야 한다. 그
// 밖의 형식은 Merge가 판정한다.
bool CanCarryType(TypeRegistry& types, PropertyBagPropertyType kind, TypeId from,
                  TypeId to) noexcept {
    if (from == to) {
        return true;
    }

    if (kind == PropertyBagPropertyType::Enum) {
        return types.AcquireValueType(from, TypeKind::Enum).IsOk();
    }

    return kind != PropertyBagPropertyType::Struct;
}

bool CanCarry(TypeRegistry& types, const PropertyBagPropertyDesc& from,
              const PropertyBagPropertyDesc& to) noexcept {
    return from.container == to.container &&
           CanCarryType(types, from.valueType, from.valueTypeId, to.valueTypeId) &&
           CanCarryType(types, from.keyType, from.keyTypeId, to.keyTypeId);
}

} // namespace

Result<void> PropertyBagOverrides::Keep(TypeRegistry& types, PropertyBag& values,
                                        Span<const Guid> ids, const PropertyBag& defaults,
                                        Array<Guid>& skipped, Allocator& allocator) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    for (usize index = 0; index < ids.Size(); ++index) {
        bool repeated = false;
        for (usize before = 0; before < index && !repeated; ++before) {
            repeated = ids[before] == ids[index];
        }

        if (repeated) {
            continue;
        }

        const PropertyBagPropertyDesc* const desc = values.FindDescById(ids[index]);
        const PropertyBagPropertyDesc* const target = defaults.FindDescById(ids[index]);
        if (desc == nullptr || target == nullptr || !CanCarry(types, *desc, *target)) {
            if (auto pushed = skipped.TryPushBack(ids[index]); !pushed) {
                return pushed;
            }

            continue;
        }

        PropertyBagPropertyDesc copy(allocator);
        if (auto copied = copy.TryCopyFrom(*desc); !copied) {
            return copied;
        }

        if (auto pushed = descs.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return values.IsEmpty() ? Result<void>::Success()
                            : values.MigrateTo(types, allocator, descs.View());
}

Result<PropertyBag> PropertyBagOverrides::Merge(const PropertyBag& values,
                                                const PropertyBag& defaults, Array<Guid>& skipped,
                                                Allocator& allocator) noexcept {
    using Merged = Result<PropertyBag>;
    auto parameters = defaults.TryClone(allocator);
    if (!parameters || values.IsEmpty()) {
        return parameters;
    }

    // CopyMatchingValuesById는 대상에 없는 id를 세지 않는다.
    for (const PropertyBagPropertyDesc& desc : values.Descs()) {
        if (parameters.Value().FindDescById(desc.id) != nullptr) {
            continue;
        }

        if (auto pushed = skipped.TryPushBack(desc.id); !pushed) {
            return Merged::Failure(pushed.Error());
        }
    }

    if (auto moved = parameters.Value().CopyMatchingValuesById(values, &skipped); !moved) {
        return Merged::Failure(moved.Error());
    }

    return parameters;
}

} // namespace rocks
