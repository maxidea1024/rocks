#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>

// 값 자리 풀기 시험 fixture다(Object/ValueLocation.h —
// Docs/Design/StateTree/07-PropertyBinding.ko.md 7.2·7.10절): 단일 값·bit 멤버·중첩 struct·정적
// 배열·Array<E>·InstancedStruct(Base 파생 — base offset이 0이 아닌 파생 포함·다른 형식)·
// 복사할 수 없는 struct(강한 참조)·내려갈 수
// 없는 값(Optional·Map·weak 참조)·원소 자리가 없는 Registry 컨테이너와 binding 용도 플래그.
namespace rocks::reflection_fixture {

// 비리플렉션 빈 base(표지)와 그것을 담은 비리플렉션 빈 base다. 뒤의 것을 리플렉션 base 앞에 두면
// 같은 타입의 두 LocationMarker 하위 객체가 주소를 나눠 갖게 하므로 모든 ABI에서 리플렉션 base의
// offset이 0이 아니다(StructInheritanceFixture.h의 InheritOffset과 같다).
struct LocationMarker {};

struct LocationMarked : LocationMarker {};

ROCKS_STRUCT()
struct LocationLeaf : LocationMarker {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 amount = 0;
    ROCKS_PROPERTY() float speed = 0.0f;
    ROCKS_PROPERTY() uint8 ready : 1 = 0;
};

ROCKS_STRUCT()
struct LocationBoostedLeaf : LocationLeaf {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 boost = 0;
};

ROCKS_STRUCT()
struct LocationShiftedLeaf : LocationMarked, LocationLeaf {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 shift = 0;
};

ROCKS_STRUCT()
struct LocationOther {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 other = 0;
};

ROCKS_STRUCT()
struct LocationLinked {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<Object> target;
    ROCKS_PROPERTY() int32 count = 0;
};

ROCKS_STRUCT()
struct LocationRoot {
    ROCKS_GENERATED_BODY()

    explicit LocationRoot(Allocator& allocator) noexcept
        : leaves(allocator), counts(allocator), payloads(allocator), table(allocator),
          marks(allocator), links(allocator) {
    }

    ROCKS_PROPERTY(BindInput) int32 input = 0;
    ROCKS_PROPERTY(BindInput, BindOptional) int32 optionalInput = 0;
    ROCKS_PROPERTY(BindOutput) float output = 0.0f;
    ROCKS_PROPERTY(BindContext) LocationLeaf context;
    ROCKS_PROPERTY(ReadOnly) LocationLeaf nested;
    ROCKS_PROPERTY() LocationLeaf fixed[3];
    ROCKS_PROPERTY() Array<LocationLeaf> leaves;
    ROCKS_PROPERTY() Array<int32> counts;
    ROCKS_PROPERTY() InstancedStruct<LocationLeaf> payload;
    ROCKS_PROPERTY() Array<InstancedStruct<>> payloads;
    ROCKS_PROPERTY() Optional<LocationLeaf> maybe;
    ROCKS_PROPERTY() OrderedMap<int32, int32> table;
    ROCKS_PROPERTY() OrderedSet<int32> marks;
    ROCKS_PROPERTY() LocationLinked linked;
    ROCKS_PROPERTY() WeakObjectRef<Object> watcher;
    ROCKS_PROPERTY() ObjectRefArray<Object> links;
    ROCKS_PROPERTY() uint8 flag : 1 = 0;
};

} // namespace rocks::reflection_fixture
