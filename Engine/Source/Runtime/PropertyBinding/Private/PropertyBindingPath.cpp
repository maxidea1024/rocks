#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayout.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBindingPath.h>

// 저장한 binding 경로 풀기의 공통 부분이다(Docs/Design/StateTree 7.6절).
namespace rocks {

namespace {

// ReadInstancedTypes의 앞 단계 풀기에 쓰는 값이다.
struct StructRoot {
    TypeRegistry& types;
    const TypeLease& root;
};

Result<void> ResolveStructPrefix(const PropertyBindingPath& path, usize count, ValueLocation& out,
                                 void* user) noexcept {
    const StructRoot& from = *static_cast<const StructRoot*>(user);
    return ResolveValueLocation(from.types, from.root, path.Prefix(count),
                                path.InstancedTypes(count), out);
}

} // namespace

PropertyPathError PropertyBindingPath::Assign(Span<const PropertyBindingSegment> segments,
                                              usize* failedStep) noexcept {
    if (segments.Size() > MaxPropertyPathSteps) {
        if (failedStep != nullptr) {
            *failedStep = MaxPropertyPathSteps;
        }

        return PropertyPathError::TooDeep;
    }

    stepCount = segments.Size();
    for (usize index = 0; index < stepCount; ++index) {
        const PropertyBindingSegment& segment = segments[index];
        if (segment.arrayIndex == PropertyBindingNoIndex) {
            steps[index] = PathStep{segment.field};
        } else if (segment.arrayIndex >= 0) {
            steps[index] = PathStep{segment.field, static_cast<uint32>(segment.arrayIndex),
                                    PathSelector::Index};
        } else {
            if (failedStep != nullptr) {
                *failedStep = index;
            }

            return PropertyPathError::IndexOutOfRange;
        }

        instanced[index] = segment.instancedType;
    }

    return PropertyPathError::None;
}

bool PropertyBindingPath::ReadInstancedTypes(TypeRegistry& types, const TypeLease& root,
                                             const void* value) noexcept {
    StructRoot from{types, root};
    return ReadInstancedTypesWith(types, &ResolveStructPrefix, &from, value, 0);
}

bool PropertyBindingPath::ReadInstancedTypesWith(TypeRegistry& types, ResolvePrefix resolve,
                                                 void* user, const void* value,
                                                 usize skippedSteps) noexcept {
    for (usize index = 0; index < stepCount; ++index) {
        instanced[index] = TypeId{};
    }

    for (usize index = 0; index + 1 < stepCount; ++index) {
        ValueLocation prefix;
        if (!resolve(*this, index + 1, prefix, user)) {
            return true;
        }

        const Span<const ValueLocationStep> located = prefix.Steps();
        const bool bag = prefix.Kind() == ValueKind::PropertyBag;
        if (located.Size() < skippedSteps ||
            (!bag && (prefix.Kind() != ValueKind::InstancedStruct ||
                      prefix.InstancedContent() == nullptr))) {
            continue;
        }

        // 읽기만 한다(값 자리 단계는 쓰기 가능한 주소를 받는다).
        void* const at = ResolveValueSteps(located.Mid(skippedSteps, located.Size() - skippedSteps),
                                           const_cast<void*>(value));
        if (at == nullptr) {
            return true;
        }

        if (bag) {
            const PropertyBag& content = *static_cast<const PropertyBag*>(at);
            if (content.IsEmpty()) {
                continue;
            }

            instanced[index] = content.StructType().Id();
            // 경로는 id로 지금 배치를 연다. 멤버 형식이 바뀌기 전의 값이면 자리가 어긋난다.
            auto current = types.PropertyBags().AcquireById(instanced[index]);
            if (!current || PropertyBagLayoutOf(current.Value()) != content.Layout()) {
                return false;
            }

            continue;
        }

        const TypeLease* type = nullptr;
        if (prefix.InstancedContent()(at, type) != nullptr && type != nullptr) {
            instanced[index] = type->Id();
        }
    }

    return true;
}

} // namespace rocks
