#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PropertyBinding/PropertyBindingSegment.h>

namespace rocks::plant {

// 밖으로 낸 값을 넣을 곳 하나다(Docs/Design/Foliage 21.9절): 노드와 그 설정 안의 필드.
ROCKS_STRUCT()
struct PlantParameterTarget {
    ROCKS_GENERATED_BODY()

    explicit PlantParameterTarget(Allocator& allocator) noexcept : path(allocator) {
    }

    ROCKS_PROPERTY() Guid node;
    // 설정 struct에서 필드까지의 경로다. 배열의 원소는 가리킬 수 없다.
    ROCKS_PROPERTY() Array<PropertyBindingSegment> path;
    // 값의 범위를 atMinimum과 atMaximum 사이로 옮겨 넣는지다. Number와 Integer만 본다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Remap Range",
                   Help = "Moves the range of the parameter to the range below.")
    bool isRemapped = false;
    // 값이 범위의 가장 작은 수와 가장 큰 수일 때 넣는 수다. 작은 쪽이 더 커도 된다.
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "The value written when the parameter is at its minimum.")
    double atMinimum = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "The value written when the parameter is at its maximum.")
    double atMaximum = 1.0;
};

} // namespace rocks::plant
