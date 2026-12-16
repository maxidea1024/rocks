#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// PropertyBag 행 fixture다(Docs/Design/ReflectionExtensions.ko.md 28.6절 B9n4b): 필드 하나, 배열
// 원소, Map 값, DisplayOnly 필드. 묶음 행은 모두 읽기 전용 요약이고 배열·Map 머리 행은 컨테이너
// 편집(넣기는 빈 묶음, 복제는 복사)이 된다.
ROCKS_CLASS()
class CommandBagProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit CommandBagProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), bags(allocator), bagRows(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Bags") PropertyBag bag;
    ROCKS_PROPERTY(Edit, Category = "Bags") Array<PropertyBag> bags;
    ROCKS_PROPERTY(Edit, Category = "Bags") OrderedMap<int32, PropertyBag> bagRows;
    ROCKS_PROPERTY(DisplayOnly, Category = "Bags") PropertyBag shownBag;
};

} // namespace rocks::world_fixture
