#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <PlantGraph/Parameters/PlantParameterType.h>
#include <PropertyBinding/PropertyBindingSegment.h>

namespace rocks::plant {

// 노드의 설정에서 밖으로 낼 수 있는 필드 하나다(Docs/Design/Foliage 21.9절).
struct PlantParameterField {
    explicit PlantParameterField(Allocator& allocator) noexcept
        : path(allocator), name(allocator), segments(allocator) {
    }

    // 설정 struct에서 필드까지의 도구 이름을 점으로 이은 글이다("grower.isSenescent").
    String path;
    // 영어 표시 이름이다.
    String name;
    Array<PropertyBindingSegment> segments;
    PlantParameterType type = PlantParameterType::Number;
    // 메타데이터가 정한 범위다. 정하지 않은 쪽은 has가 거짓이다.
    bool hasMinimum = false;
    bool hasMaximum = false;
    double minimum = 0.0;
    double maximum = 1.0;
};

} // namespace rocks::plant
