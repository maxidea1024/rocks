#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefMap.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>

namespace rocks::reflection_fixture {

// 리플렉션 B9i3c1 대입 묶음 fixture다(Docs/Design/ReflectionExtensions.ko.md 10.2절 —
// ReflectionText TextAssignmentTests). AssignHolder가 준비 단위·override 정규화의 모양(단일
// 값·목록·struct 원소 Array·struct 정적 배열·Set·Map·Optional·Atomic struct·중첩 struct)과 ReadOnly
// 필드·멤버, Deprecated 클래스를 가리킬 수 있는 ClassRef, Weak 참조, 값과 강한 참조를 섞은 인라인
// struct, 참조 단위(B9i3c2)의 자리 — ObjectRef 필드(ReadOnly 포함)·정적 배열 원소·StructRefArray
// 원소 멤버, 컨테이너 단위(B9i3c3)의 ObjectRefArray·ObjectRefMap과 그것을 담은 참조 struct를
// 담는다.
ROCKS_STRUCT(ScriptType)
struct AssignPoint {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptWritable) int32 x = 0;
    ROCKS_PROPERTY(ScriptWritable) int32 y = 0;
};

ROCKS_STRUCT(Atomic)
struct AssignAtom {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 a = 0;
    ROCKS_PROPERTY() int32 b = 0;
};

ROCKS_STRUCT(ScriptType)
struct AssignInner {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptWritable) int32 value = 0;
    ROCKS_PROPERTY(ReadOnly, ScriptReadOnly) int32 fixed = 0;
    ROCKS_PROPERTY(ScriptWritable) AssignPoint point;
};

ROCKS_CLASS()
struct AssignTarget final : Object {
    ROCKS_GENERATED_BODY()
};

ROCKS_STRUCT()
struct AssignMixed {
    ROCKS_GENERATED_BODY()

    explicit AssignMixed(Allocator& allocator) noexcept : note(allocator) {
    }

    ROCKS_PROPERTY() int32 weight = 0;
    ROCKS_PROPERTY() String note;
    ROCKS_PROPERTY() ObjectRef<AssignTarget> link;
};

// 값·ObjectRef·ObjectRefArray·StructRefArray를 함께 담는 참조 struct다(리플렉션 B9i3c3·c4 — `{}`가
// 멤버마다 값 단위·참조 단위·컨테이너 단위·원소 지우기 단위로 나뉜다). Registry 컨테이너를 담으므로
// StructRefArray 원소가 될 수 없다.
ROCKS_STRUCT()
struct AssignBundle {
    ROCKS_GENERATED_BODY()

    explicit AssignBundle(Allocator& allocator) noexcept : crew(allocator), parts(allocator) {
    }

    ROCKS_PROPERTY() int32 level = 0;
    ROCKS_PROPERTY() ObjectRef<AssignTarget> lead;
    ROCKS_PROPERTY() ObjectRefArray<AssignTarget> crew;
    ROCKS_PROPERTY() StructRefArray<AssignMixed> parts;
};

ROCKS_CLASS(Abstract)
struct AssignKindBase : Object {
    ROCKS_GENERATED_BODY()
};

ROCKS_CLASS()
struct AssignKindCurrent final : AssignKindBase {
    ROCKS_GENERATED_BODY()
};

ROCKS_CLASS(Deprecated)
struct AssignKindOld final : AssignKindBase {
    ROCKS_GENERATED_BODY()
};

ROCKS_CLASS()
struct AssignHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit AssignHolder(Allocator& allocator) noexcept
        : label(allocator), numbers(allocator), points(allocator), tags(allocator),
          scores(allocator), byKey(allocator), mixed(allocator), items(allocator), group(allocator),
          named(allocator), bundle(allocator) {
    }

    ROCKS_PROPERTY() int32 count = 0;
    ROCKS_PROPERTY() String label;
    ROCKS_PROPERTY() Array<int32> numbers;
    ROCKS_PROPERTY() Array<AssignPoint> points;
    ROCKS_PROPERTY() AssignPoint pair[2] = {};
    ROCKS_PROPERTY() OrderedSet<String> tags;
    ROCKS_PROPERTY() OrderedMap<String, int32> scores;
    ROCKS_PROPERTY() OrderedMap<String, AssignPoint> byKey;
    ROCKS_PROPERTY() Optional<int32> limit;
    ROCKS_PROPERTY() Optional<AssignPoint> anchor;
    ROCKS_PROPERTY() AssignAtom atom;
    ROCKS_PROPERTY() AssignInner inner;
    ROCKS_PROPERTY(ReadOnly) int32 locked = 0;
    ROCKS_PROPERTY(ReadOnly) AssignPoint sealed;
    ROCKS_PROPERTY() ClassRef<AssignKindBase> kind;
    ROCKS_PROPERTY() WeakObjectRef<AssignTarget> peer;
    ROCKS_PROPERTY() AssignMixed mixed;
    ROCKS_PROPERTY() ObjectRef<AssignTarget> next;
    ROCKS_PROPERTY(ReadOnly) ObjectRef<AssignTarget> anchorLink;
    ROCKS_PROPERTY() ObjectRef<AssignTarget> slots[2];
    ROCKS_PROPERTY() StructRefArray<AssignMixed> items;
    ROCKS_PROPERTY() ObjectRefArray<AssignTarget> group;
    ROCKS_PROPERTY() ObjectRefMap<String, AssignTarget> named;
    ROCKS_PROPERTY() AssignBundle bundle;
};

// 참조 struct 멤버(AssignMixed)를 담은 StructRefArray 원소다(추가된 원소 안 참조 중첩 struct `{}` —
// B9j–B9m 묶음 리뷰의 B9i5 우려).
ROCKS_STRUCT()
struct AssignNest {
    ROCKS_GENERATED_BODY()

    explicit AssignNest(Allocator& allocator) noexcept : mixed(allocator) {
    }

    ROCKS_PROPERTY() int32 n = 0;
    ROCKS_PROPERTY() AssignMixed mixed;
};

ROCKS_CLASS()
struct AssignNestHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit AssignNestHolder(Allocator& allocator) noexcept : nests(allocator) {
    }

    ROCKS_PROPERTY() StructRefArray<AssignNest> nests;
};

// struct Map을 담은 struct다(JSON import MergeByKey가 준비 상태를 보는지 — 리플렉션 B9i 리뷰 반영).
ROCKS_STRUCT()
struct AssignShelf {
    ROCKS_GENERATED_BODY()

    explicit AssignShelf(Allocator& allocator) noexcept : byKey(allocator) {
    }

    ROCKS_PROPERTY() OrderedMap<String, AssignPoint> byKey;
};

// 키별 병합 플래그 Map의 fixture다(TextMapMergeByKey — AssetSystem 10.3.1절): 플래그 단 Map(값은
// Map을 담은 struct — 안쪽 Map은 플래그가 없어 통째 교체), 플래그 없는 Map(통째 교체).
ROCKS_STRUCT()
struct AssignKeyedShelf {
    ROCKS_GENERATED_BODY()

    explicit AssignKeyedShelf(Allocator& allocator) noexcept : keyed(allocator), plain(allocator) {
    }

    ROCKS_PROPERTY(TextMapMergeByKey) OrderedMap<String, AssignShelf> keyed;
    ROCKS_PROPERTY() OrderedMap<String, int32> plain;
};

// 통째 값 대입의 fixture다(리플렉션 B9i 리뷰 반영): ReadOnly 통째 값(목록·항목 목록·정적
// 배열·Optional·struct 원소 배열·struct Map — export → 같은 객체 import 왕복이 무동작인지),
// Deprecated 클래스를 담을 수 있는 ClassRef 컨테이너, struct Map을 담은 struct의 배열·Optional.
ROCKS_CLASS()
struct AssignWholeHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit AssignWholeHolder(Allocator& allocator) noexcept
        : numbers(allocator), tags(allocator), scores(allocator), points(allocator),
          byKey(allocator), kinds(allocator), kindSet(allocator), kindMap(allocator),
          shelves(allocator) {
    }

    ROCKS_PROPERTY(ReadOnly) Array<int32> numbers;
    ROCKS_PROPERTY(ReadOnly) OrderedSet<String> tags;
    ROCKS_PROPERTY(ReadOnly) OrderedMap<String, int32> scores;
    ROCKS_PROPERTY(ReadOnly) int32 pair[2] = {};
    ROCKS_PROPERTY(ReadOnly) Optional<int32> limit;
    ROCKS_PROPERTY(ReadOnly) Optional<AssignPoint> anchor;
    ROCKS_PROPERTY(ReadOnly) Array<AssignPoint> points;
    ROCKS_PROPERTY(ReadOnly) OrderedMap<String, AssignPoint> byKey;
    ROCKS_PROPERTY() Array<ClassRef<AssignKindBase>> kinds;
    ROCKS_PROPERTY() OrderedSet<ClassRef<AssignKindBase>> kindSet;
    ROCKS_PROPERTY() OrderedMap<String, ClassRef<AssignKindBase>> kindMap;
    ROCKS_PROPERTY() Array<AssignShelf> shelves;
    ROCKS_PROPERTY() Optional<AssignShelf> spare;
};

// StructRefArray undo 기록의 원소 모양 fixture다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md
// 17.11절 ST4c3a2): 기대 타입이 다른 두 참조, 정적 배열 참조, bit 멤버, 참조를 담은 중첩 struct와
// 그 정적 배열, Required 참조.
ROCKS_STRUCT()
struct AssignLink {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 n = 0;
    ROCKS_PROPERTY() ObjectRef<AssignTarget> link;
};

ROCKS_STRUCT()
struct AssignPart {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint8 on : 1 = 0;
    ROCKS_PROPERTY() ObjectRef<AssignTarget> typed;
    ROCKS_PROPERTY() ObjectRef<Object> any;
    ROCKS_PROPERTY() ObjectRef<AssignTarget> pair[2];
    ROCKS_PROPERTY() AssignLink inner;
    ROCKS_PROPERTY() AssignLink twins[2];
    ROCKS_PROPERTY(Required) ObjectRef<AssignTarget> needed;
    // 기록하지 않는 상태다(struct 필드의 되돌리기가 살아 있는 값을 그대로 둔다 — ST4c3a3).
    ROCKS_NATIVE() int32 cached = 0;
};

// weak 참조를 담아 기록할 수 없는 원소다(reload remap이 기록 안 weak를 바꿀 수 없다).
ROCKS_STRUCT()
struct AssignWeakPart {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<AssignTarget> strong;
    ROCKS_PROPERTY() WeakObjectRef<AssignTarget> weak;
};

ROCKS_CLASS()
struct AssignPartHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit AssignPartHolder(Allocator& allocator) noexcept
        : parts(allocator), weakParts(allocator) {
    }

    ROCKS_PROPERTY() StructRefArray<AssignPart> parts;
    ROCKS_PROPERTY() StructRefArray<AssignWeakPart> weakParts;
    // 배열이 아닌 struct 필드의 undo 기록 시험이 쓴다(17.11절 ST4c3a3).
    ROCKS_PROPERTY() AssignPart solo;
    ROCKS_PROPERTY() AssignWeakPart weakSolo;
    ROCKS_PROPERTY(ReadOnly) AssignLink sealed;
};

} // namespace rocks::reflection_fixture
