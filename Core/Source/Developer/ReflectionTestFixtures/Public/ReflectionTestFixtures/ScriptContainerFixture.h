#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Math/Vector3.h>
#include <Core/Guid.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefMap.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>
#include <ReflectionTestFixtures/ScriptStructFixture.h>

// 엔진 컨테이너 필드 fixture다(Docs/Design/ScriptRuntime/README.ko.md 12절 EI2f6a — Sparks host의
// `A<…>`· `M<…,…>`·`S<…>` 대응). 모든 필드는 비어 시작한다.
namespace rocks::reflection_fixture {

ROCKS_CLASS()
class ContainerTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ContainerTarget(Allocator& allocator) noexcept
        : numbers(allocator), names(allocator), points(allocator), inners(allocator),
          friends(allocator), scores(allocator), tags(allocator), limited(allocator),
          guidKeyed(allocator), owned(allocator), named(allocator), links(allocator) {
    }

    ROCKS_PROPERTY(Notify) Array<int32> numbers;
    ROCKS_PROPERTY(Notify) Array<String> names;
    ROCKS_PROPERTY(Notify) Array<Vec3> points;
    ROCKS_PROPERTY(Notify) Array<ScriptInner> inners;
    ROCKS_PROPERTY(Notify) Array<WeakObjectRef<StructTarget>> friends;
    ROCKS_PROPERTY(Notify) OrderedMap<String, int32> scores;
    ROCKS_PROPERTY(Notify) OrderedSet<int32> tags;
    ROCKS_PROPERTY(MaxElements = 3) Array<int32> limited;
    // 엔진 Map 키이지만 Sparks Map 키가 될 수 없는 Guid 키다(묶기 거부 시험).
    ROCKS_PROPERTY() OrderedMap<Guid, int32> guidKeyed;
    // Registry 컨테이너 필드다(12절 EI2f6b — 강한 참조·참조 struct 원소).
    ROCKS_PROPERTY(Notify) ObjectRefArray<StructTarget> owned;
    ROCKS_PROPERTY(Notify) ObjectRefMap<String, StructTarget> named;
    ROCKS_PROPERTY(Notify) StructRefArray<ScriptLink> links;
};

} // namespace rocks::reflection_fixture
