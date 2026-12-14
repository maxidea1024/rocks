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

ROCKS_CLASS(ScriptType)
class ContainerTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ContainerTarget(Allocator& allocator) noexcept
        : numbers(allocator), names(allocator), points(allocator), inners(allocator),
          friends(allocator), scores(allocator), tags(allocator), limited(allocator),
          guidKeyed(allocator), owned(allocator), named(allocator), links(allocator) {
    }

    ROCKS_PROPERTY(Notify, ScriptWritable) Array<int32> numbers;
    ROCKS_PROPERTY(Notify, ScriptWritable) Array<String> names;
    ROCKS_PROPERTY(Notify, ScriptWritable) Array<Vec3> points;
    ROCKS_PROPERTY(Notify, ScriptWritable) Array<ScriptInner> inners;
    ROCKS_PROPERTY(Notify, ScriptWritable) Array<WeakObjectRef<StructTarget>> friends;
    ROCKS_PROPERTY(Notify, ScriptWritable) OrderedMap<String, int32> scores;
    ROCKS_PROPERTY(Notify, ScriptWritable) OrderedSet<int32> tags;
    ROCKS_PROPERTY(MaxElements = 3, ScriptWritable) Array<int32> limited;
    // 엔진 Map 키이지만 Sparks Map 키가 될 수 없는 Guid 키다(묶기 거부 시험).
    ROCKS_PROPERTY() OrderedMap<Guid, int32> guidKeyed;
    // Registry 컨테이너 필드다(12절 EI2f6b — 강한 참조·참조 struct 원소).
    ROCKS_PROPERTY(Notify, ScriptWritable) ObjectRefArray<StructTarget> owned;
    ROCKS_PROPERTY(Notify, ScriptWritable) ObjectRefMap<String, StructTarget> named;
    ROCKS_PROPERTY(Notify, ScriptWritable) StructRefArray<ScriptLink> links;

    // Array 반환 함수다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.4절 i3-D5): 같은 이름 필드의
    // 복사본을 돌려준다. 시험 fixture라 복사 할당 실패는 짧은 배열로 남긴다(실패 주입은 하지
    // 않는다).
    ROCKS_FUNCTION(ScriptCallable) Array<int32> CopyNumbers() noexcept {
        Array<int32> copy(numbers.GetAllocator());
        static_cast<void>(copy.TryAppend(numbers));
        return copy;
    }

    ROCKS_FUNCTION(ScriptCallable) Array<String> CopyNames() noexcept {
        Array<String> copy(names.GetAllocator());
        for (const String& name : names) {
            String item(names.GetAllocator());
            if (!item.TryAssign(name.View()) || !copy.TryPushBack(Move(item))) {
                break;
            }
        }

        return copy;
    }

    ROCKS_FUNCTION(ScriptCallable) Array<Vec3> CopyPoints() noexcept {
        Array<Vec3> copy(points.GetAllocator());
        static_cast<void>(copy.TryAppend(points));
        return copy;
    }

    ROCKS_FUNCTION(ScriptCallable) Array<ScriptInner> CopyInners() noexcept {
        Array<ScriptInner> copy(inners.GetAllocator());
        for (const ScriptInner& inner : inners) {
            ScriptInner item(inners.GetAllocator());
            item.depth = inner.depth;
            if (!item.tag.TryAssign(inner.tag.View()) || !copy.TryPushBack(Move(item))) {
                break;
            }
        }

        return copy;
    }

    ROCKS_FUNCTION(ScriptCallable) Array<WeakObjectRef<StructTarget>> CopyFriends() noexcept {
        Array<WeakObjectRef<StructTarget>> copy(friends.GetAllocator());
        static_cast<void>(copy.TryAppend(friends));
        return copy;
    }
};

} // namespace rocks::reflection_fixture
