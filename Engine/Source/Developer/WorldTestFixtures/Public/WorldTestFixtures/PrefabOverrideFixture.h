#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Guid.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefMap.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>

// 프리팹 override spawn 시험 대상이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6절 PF4d):
// - PrefabOverridePoint: 비Atomic struct — 멤버가 단위다.
// - PrefabOverrideAtom: Atomic struct — 통째가 단위다(부분 Record로 쓴다).
// - PrefabOverrideTag: InstancedStruct에 담는 struct다.
// - PrefabOverrideActor: 단위 종류마다 하나씩 둔 Actor다(단일 값·struct 멤버·Atomic·배열·Optional·
//   InstancedStruct·참조·Set·단일 값 Map·값 struct Map·Registry Map·복제 제외 필드, key 항목이
//   겨누는 Transient·복제 제외 Set, 값 종류별 단일 값 Map, 문자열 key Set·Name key Map, 묶어
//   저장하는 struct 배열).
// - PrefabOverrideNote: Component가 아닌 Inner 객체다(Actor 아래 추가 노드 — 소유 목록에 붙지
// 않는다).
namespace rocks::world_fixture {

ROCKS_STRUCT()
struct PrefabOverridePoint {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 x = 0;
    ROCKS_PROPERTY() int32 y = 0;
};

ROCKS_STRUCT(Atomic)
struct PrefabOverrideAtom {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 a = 0;
    ROCKS_PROPERTY() int32 b = 0;
};

ROCKS_STRUCT()
struct PrefabOverrideTag {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 level = 0;
};

ROCKS_CLASS()
class PrefabOverrideActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabOverrideActor(Allocator& allocator) noexcept
        : Actor(allocator), numbers(allocator), markers(allocator), scores(allocator),
          byKey(allocator), named(allocator), transientMarkers(allocator),
          skippedMarkers(allocator), weights(allocator), ratios(allocator), ids(allocator),
          labels(allocator), words(allocator), nameScores(allocator), points(allocator) {
    }

    ROCKS_PROPERTY() int32 value = 0;
    ROCKS_PROPERTY() PrefabOverridePoint point;
    ROCKS_PROPERTY() PrefabOverrideAtom atom;
    ROCKS_PROPERTY() Array<int32> numbers;
    ROCKS_PROPERTY() Optional<int32> limit;
    ROCKS_PROPERTY() InstancedStruct<> payload;
    // 같은 프리팹 안 다른 Actor를 가리킨다(참조 번호 = 주소 번호).
    ROCKS_PROPERTY() ObjectRef<Actor> partner;
    ROCKS_PROPERTY() OrderedSet<uint32> markers;
    ROCKS_PROPERTY() OrderedMap<uint32, int32> scores;
    // 값이 struct인 Map이다(key 단위가 아니다 — 필드 통째).
    ROCKS_PROPERTY() OrderedMap<uint32, PrefabOverridePoint> byKey;
    // Registry Map이다(key 단위가 아니다 — 필드 통째, P4-D8).
    ROCKS_PROPERTY() ObjectRefMap<uint32, Actor> named;
    // 복제 제외 필드다(spawn이 정하는 단위 — override 거부).
    ROCKS_PROPERTY(DuplicateTransient) int32 cached = 0;
    // key 항목 단위 합법성 시험의 Set이다(Transient·복제 제외 — key 항목 거부).
    ROCKS_PROPERTY(Transient) OrderedSet<uint32> transientMarkers;
    ROCKS_PROPERTY(DuplicateTransient) OrderedSet<uint32> skippedMarkers;
    // key 단위 Map 값 종류마다 하나다(Float32·Float64·Guid·Utf8String).
    ROCKS_PROPERTY() OrderedMap<uint32, float> weights;
    ROCKS_PROPERTY() OrderedMap<uint32, double> ratios;
    ROCKS_PROPERTY() OrderedMap<uint32, Guid> ids;
    ROCKS_PROPERTY() OrderedMap<uint32, String> labels;
    // 문자열 key다(명시 key 정규형 byte = 저장 Record key byte — Name은 표시 문자열, PF4e2).
    ROCKS_PROPERTY() OrderedSet<String> words;
    ROCKS_PROPERTY() OrderedMap<Name, int32> nameScores;
    // 본문에 묶음으로 저장하는 배열이다(Docs/Design/PackedStructArray.ko.md 6.2절 — override 값은
    // 태그형이다).
    ROCKS_PROPERTY(Packed) Array<PrefabOverridePoint> points;
};

ROCKS_CLASS()
class PrefabOverrideNote final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabOverrideNote(Allocator&) noexcept {
    }

    ROCKS_PROPERTY() int32 note = 0;
};

ROCKS_STRUCT(Atomic)
struct PrefabOverrideEditorAtom {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 a = 0;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) int32 note = 0;
#endif
};

ROCKS_CLASS()
class PrefabOverrideEditorComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    // clang-format off
    explicit PrefabOverrideEditorComponent(Allocator& allocator) noexcept
        : Component(allocator)
#if ROCKS_WITH_EDITOR_DATA
        , editorMarkers(allocator)
#endif
    {
    }
    // clang-format on

    ROCKS_PROPERTY() int32 value = 0;
    ROCKS_PROPERTY() PrefabOverrideEditorAtom atom;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) int32 editorValue = 0;
    // EditorOnly key 단위 Set이다(key 항목 걷어 냄).
    ROCKS_PROPERTY(EditorOnly) OrderedSet<uint32> editorMarkers;
#endif
};

} // namespace rocks::world_fixture
