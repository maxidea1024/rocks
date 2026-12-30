#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks::reflection_fixture {

// 리플렉션 B9d1 WeakObjectRef PROPERTY fixture다(Docs/Design/ReflectionExtensions.ko.md 5.1절).
// weak 클래스 필드(기대 타입 WeakTarget·Object)·struct 멤버(WeakLink)·Array<WeakObjectRef>
// 원소·weak 멤버 struct의 원소 배열(WeakLinkGroup — 형질 ContainsWeakReference의 원소 struct
// 전파)을 MetaCompiler 생성 코드로 그래프 왕복·저장 정책별 처리(Reject·Admit·Include 지연
// 덮어쓰기)·쓰기 검증·경로 쓰기·GC로
// 시험한다(WeakObjectRefGraphTests·WeakObjectRefGraphLoadTests·WeakObjectRefFieldTests).
// WeakHolder는 WeakTarget의 파생이라 holder끼리 weak로 가리킬 수 있고, strong·second는 Include
// 집합을 넓히는 강한 참조다. WeakOther는 기대 타입과 무관한 대조용 클래스다.
ROCKS_CLASS()
struct WeakTarget : Object {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 value = 0;
};

ROCKS_CLASS()
struct WeakOther final : Object {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 value = 0;
};

ROCKS_STRUCT()
struct WeakLink {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() WeakObjectRef<WeakTarget> target;
    ROCKS_PROPERTY() uint32 slot = 0;
};

ROCKS_STRUCT()
struct WeakLinkGroup {
    ROCKS_GENERATED_BODY()

    explicit WeakLinkGroup(Allocator& allocator) noexcept : links(allocator) {
    }

    ROCKS_PROPERTY() Array<WeakLink> links;
};

ROCKS_CLASS()
struct WeakHolder final : WeakTarget {
    ROCKS_GENERATED_BODY()

    explicit WeakHolder(Allocator& allocator) noexcept : targets(allocator), group(allocator) {
    }

    ROCKS_PROPERTY() WeakObjectRef<WeakTarget> target;
    ROCKS_PROPERTY() WeakObjectRef<> any;
    ROCKS_PROPERTY() ObjectRef<WeakTarget> strong;
    ROCKS_PROPERTY() ObjectRef<WeakTarget> second;
    ROCKS_PROPERTY() WeakLink link;
    ROCKS_PROPERTY() Array<WeakObjectRef<WeakTarget>> targets;
    ROCKS_PROPERTY() WeakLinkGroup group;
};

// 로드 복원 쓰기(PathRestoreWeakReference — Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절)
// fixture다: ReadOnly weak 필드(locked), setter·Apply가 있는 Notify weak 필드(watched — 생성
// setter·리플렉션 쓰기가 부르는 Apply가 applyCalls를 센다), weak 멤버 struct의 배열(links), weak가
// 아닌 필드(count)를 둔다(WeakObjectRefRestoreTests). 값 복원 쓰기(PathRestoreValue — 14.9절)용으로
// ReadOnly Guid(lockedId)·ReadOnly Guid 배열(lockedIds), setter·Apply가 있는 Notify
// Guid(watchedId)를 둔다.
ROCKS_CLASS()
struct WeakRestoreHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit WeakRestoreHolder(Allocator& allocator) noexcept
        : links(allocator), lockedIds(allocator) {
    }

    ROCKS_PROPERTY(ReadOnly) WeakObjectRef<WeakTarget> locked;
    ROCKS_PROPERTY(Notify, Apply = "CountApply") WeakObjectRef<WeakTarget> watched;
    ROCKS_PROPERTY() Array<WeakLink> links;
    ROCKS_PROPERTY() uint32 count = 0;
    ROCKS_PROPERTY(ReadOnly) Guid lockedId;
    ROCKS_PROPERTY(ReadOnly) Array<Guid> lockedIds;
    ROCKS_PROPERTY(Notify, Apply = "CountApply") Guid watchedId;

    ROCKS_NATIVE() uint32 applyCalls = 0;

    ROCKS_SETTER(SetWatched, watched)
    ROCKS_SETTER(SetWatchedId, watchedId)

    // watched의 Apply다(생성 setter·리플렉션 쓰기가 값을 바꾼 뒤 부른다 — 호출 수).
    void CountApply() noexcept {
        ++applyCalls;
    }
};

// 참조 번호 다시 쓰기(RewriteRecordReferences — Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6절)
// fixture다: 강한 참조를 담을 수 없는 자리(Optional 내부·Map 값 struct·InstancedStruct 내용·그
// 배열·struct 정적 배열)에 weak 멤버 struct(WeakLink)를 둔다(ObjectRecordReferenceTests).
ROCKS_CLASS()
struct WeakNestHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit WeakNestHolder(Allocator& allocator) noexcept : byKey(allocator), boxes(allocator) {
    }

    ROCKS_PROPERTY() Optional<WeakLink> maybe;
    ROCKS_PROPERTY() OrderedMap<String, WeakLink> byKey;
    ROCKS_PROPERTY() InstancedStruct<> boxed;
    ROCKS_PROPERTY() Array<InstancedStruct<>> boxes;
    ROCKS_PROPERTY() WeakLink pair[2];
};

// 참조 교체(ReplaceReferences — Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.36절 c2c-D4)
// fixture다: 강한 참조(keep)와 weak(watch)를 함께 담은 struct다(값 상자로 분리할 수 없다 —
// CaptureUndoValue Unsupported).
ROCKS_STRUCT()
struct WeakMixedLink {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<WeakTarget> keep;
    ROCKS_PROPERTY() WeakObjectRef<WeakTarget> watch;
};

// WeakMixedLink 필드 하나를 가진 클래스다(WeakReplaceReferenceTests).
ROCKS_CLASS()
struct WeakMixedHolder final : Object {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() WeakMixedLink mixed;
};

} // namespace rocks::reflection_fixture
