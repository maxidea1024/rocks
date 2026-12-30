#pragma once

#include <Core/Containers/Span.h>
#include <Object/PropertyPath.h>
#include <Object/ValueLocation.h>
#include <PropertyBinding/PropertyBindingSegment.h>

namespace rocks {

class TypeLease;
class TypeRegistry;

// 저장한 binding 경로를 푸는 동안의 값이다: 경로 단계와, 단계마다 InstancedStruct·PropertyBag에
// 담긴 형식(ResolveValueLocation의 instancedTypes).
//
// 사용 예(지금 값을 볼 수 있는 struct):
//   PropertyBindingPath path;
//   if (path.Assign(binding.path.View()) != PropertyPathError::None) { ... }
//   if (!path.ReadInstancedTypes(types, structType, value)) { ... }
//   ValueLocation location;
//   auto resolved = ResolveValueLocation(types, structType, path.Path(), path.InstancedTypes(),
//                                        location);
struct ROCKS_PROPERTYBINDING_API PropertyBindingPath {
    // 앞 count단계를 푼다(ReadInstancedTypesWith의 인자).
    using ResolvePrefix = Result<void> (*)(const PropertyBindingPath& path, usize count,
                                           ValueLocation& out, void* user) noexcept;

    // 저장한 경로로 바꾼다. 담긴 형식도 저장한 것이다. 잘못이면 failedStep(있으면)에 단계 번호를
    // 쓰고 값은 정해지지 않는다: TooDeep(단계가 MaxPropertyPathSteps보다 많다),
    // IndexOutOfRange(원소 번호가 음수다).
    PropertyPathError Assign(Span<const PropertyBindingSegment> segments,
                             usize* failedStep = nullptr) noexcept;

    // root struct의 값 value를 따라가 담긴 형식을 지금 것으로 채운다. 저장한 형식은 버린다. 따라갈
    // 수 없는 단계의 형식은 비므로 풀 때 까닭을 안다. 묶음의 배치가 등록된 것과 다르면 거짓이다.
    bool ReadInstancedTypes(TypeRegistry& types, const TypeLease& root, const void* value) noexcept;

    // 위와 같고, 앞 단계를 resolve(user)로 푼다. value는 첫 skippedSteps개의 값 자리 단계를 지난
    // 값이다. 객체 필드처럼 root struct가 없을 때 쓴다.
    bool ReadInstancedTypesWith(TypeRegistry& types, ResolvePrefix resolve, void* user,
                                const void* value, usize skippedSteps) noexcept;

    PropertyPath Path() const noexcept {
        return Prefix(stepCount);
    }

    PropertyPath Prefix(usize count) const noexcept {
        return PropertyPath{Span<const PathStep>(steps, count)};
    }

    Span<const TypeId> InstancedTypes() const noexcept {
        return InstancedTypes(stepCount);
    }

    Span<const TypeId> InstancedTypes(usize count) const noexcept {
        return Span<const TypeId>(instanced, count);
    }

    PathStep steps[MaxPropertyPathSteps];
    TypeId instanced[MaxPropertyPathSteps];
    usize stepCount = 0;
};

} // namespace rocks
