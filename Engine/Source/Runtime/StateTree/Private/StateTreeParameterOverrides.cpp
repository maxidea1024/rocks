#include "StateTreeParameterOverrides.h"
#include "StateTreeBindingCompiler.h"

#include <Core/Move.h>
#include <Object/TypeLease.h>
#include <StateTree/StateTreeParameterRef.generated.h>
#include <StateTree/StateTreeParameterRef.h>

namespace rocks {

namespace {

bool IsParameterReferenceType(const ValueType& type) noexcept {
    return type.kind == ValueKind::Struct &&
           type.type == GeneratedType<StateTreeParameterRef>::Id();
}

bool IsParameterReferenceDesc(const PropertyBagPropertyDesc& desc) noexcept {
    return desc.valueType == PropertyBagPropertyType::Struct &&
           desc.valueTypeId == GeneratedType<StateTreeParameterRef>::Id();
}

// 묶음 멤버의 struct 형식이 매개변수 ref를 담는지다(멤버 자신이 ref인 것은 뺀다).
Result<bool> HoldsParameterReference(TypeRegistry& types, Allocator& allocator,
                                     const PropertyBagPropertyDesc& desc) noexcept {
    using Held = Result<bool>;
    if (desc.valueType != PropertyBagPropertyType::Struct) {
        return Held::Success(false);
    }

    auto lease = types.AcquireValueType(desc.valueTypeId, TypeKind::Struct);
    return lease ? StateTreeBindingCompiler::HoldsType(types, allocator, lease.Value().Schema(),
                                                       IsParameterReferenceType)
                 : Held::Failure(lease.Error());
}

} // namespace

StateTreeParameterOverrides::StateTreeParameterOverrides(TypeRegistry& types,
                                                         Allocator& allocator) noexcept
    : types_(types), allocator_(allocator), skipped_(allocator), references_(allocator),
      holding_(allocator) {
}

Result<void> StateTreeParameterOverrides::Keep(PropertyBag& values, Span<const Guid> ids,
                                               const PropertyBag* target) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator_);
    for (usize index = 0; index < ids.Size(); ++index) {
        const Guid& id = ids[index];
        bool repeated = false;
        for (usize before = 0; before < index && !repeated; ++before) {
            repeated = ids[before] == id;
        }

        if (repeated) {
            continue;
        }

        const PropertyBagPropertyDesc* const own = values.FindDescById(id);
        // ref의 형식은 받는 쪽이 정한다(8.7절).
        const PropertyBagPropertyDesc* const desc =
            target != nullptr ? target->FindDescById(id) : own;
        if (desc != nullptr && IsParameterReferenceDesc(*desc)) {
            if (auto pushed = references_.TryPushBack(id); !pushed) {
                return pushed;
            }

            continue;
        }

        if (own == nullptr || desc == nullptr) {
            if (auto pushed = skipped_.TryPushBack(id); !pushed) {
                return pushed;
            }

            continue;
        }

        auto held = HoldsParameterReference(types_, allocator_, *desc);
        if (!held) {
            return Result<void>::Failure(held.Error());
        }

        if (held.Value()) {
            if (auto pushed = holding_.TryPushBack(id); !pushed) {
                return pushed;
            }

            continue;
        }

        PropertyBagPropertyDesc copy(allocator_);
        if (auto copied = copy.TryCopyFrom(*own); !copied) {
            return copied;
        }

        if (auto pushed = descs.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return values.IsEmpty() ? Result<void>::Success()
                            : values.MigrateTo(types_, allocator_, descs.View());
}

Result<void> StateTreeParameterOverrides::Apply(const PropertyBag& values,
                                                PropertyBag& parameters) noexcept {
    return values.IsEmpty() ? Result<void>::Success()
                            : parameters.CopyMatchingValuesById(values, &skipped_);
}

Result<PropertyBag> StateTreeParameterOverrides::Merge(const PropertyBag& values,
                                                       const PropertyBag& defaults,
                                                       Array<Guid>& skipped,
                                                       Allocator& allocator) noexcept {
    using Merged = Result<PropertyBag>;
    auto parameters = defaults.TryClone(allocator);
    if (!parameters || values.IsEmpty()) {
        return parameters;
    }

    // CopyMatchingValuesById는 대상에 없는 id를 세지 않는다.
    for (const PropertyBagPropertyDesc& desc : values.Layout()->Descs()) {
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
