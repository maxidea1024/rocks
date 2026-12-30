#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>

namespace rocks::reflection_fixture {

// 리플렉션 B9n PropertyBag PROPERTY fixture다(Docs/Design/ReflectionExtensions.ko.md 28절).
// PropertyBagHost는 PropertyBag 멤버를 담은 struct(위치 깊이 1 — 묶음에 담을 수 없다),
// PropertyBagHolder는 필드·원소 배열·정적 배열·Map 값·struct 멤버 자리의 PropertyBag을 담고 그래프
// 왕복으로 시험한다(PropertyBagGraphTests). PropertyBagWeakPoint는 weak 멤버를 담은 묶음 struct
// 멤버다(PropertyBagIdentical의 Record 비교 한계 시험).
ROCKS_STRUCT()
struct PropertyBagWeakPoint {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() WeakObjectRef<Object> target;
    ROCKS_PROPERTY() int32 value = 0;
};

ROCKS_STRUCT()
struct PropertyBagHost {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() PropertyBag bag;
    ROCKS_PROPERTY() uint32 count = 0;
};

ROCKS_CLASS()
struct PropertyBagHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit PropertyBagHolder(Allocator& allocator) noexcept : list(allocator), table(allocator) {
    }

    ROCKS_PROPERTY() PropertyBag value;
    ROCKS_PROPERTY() PropertyBag spare;
    ROCKS_PROPERTY() Array<PropertyBag> list;
    ROCKS_PROPERTY() PropertyBag fixed[2];
    ROCKS_PROPERTY() OrderedMap<uint32, PropertyBag> table;
    ROCKS_PROPERTY() PropertyBagHost host;
    // ReadOnly 자리다(경로 서술 바꾸기 거부 — PropertyBagPathTests).
    ROCKS_PROPERTY(ReadOnly) PropertyBag locked;
};

} // namespace rocks::reflection_fixture
