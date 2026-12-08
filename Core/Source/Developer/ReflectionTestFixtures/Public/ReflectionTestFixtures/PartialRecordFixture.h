#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <ReflectionTestFixtures/ClassDefaultsFixture.h>

// 부분 Record 적용 시험 fixture다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.4절 PF4a2 —
// ApplyPartialRecord). 단일 값·struct·컨테이너는 DefaultsHolder를 쓰고, 여기에는 그것에 없는 참조를
// 담은 Atomic struct, Registry 컨테이너(ObjectRefArray), EditorOnly 참조만 둔다.
namespace rocks::reflection_fixture {

// 참조를 담은 Atomic struct다(통째 단위 — 대상 형식은 DefaultsCounter).
ROCKS_STRUCT(Atomic)
struct PartialLink {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<DefaultsCounter> target;
    ROCKS_PROPERTY() int32 weight = 1;
};

// 참조 Atomic struct와 Registry 컨테이너를 가진 클래스다.
ROCKS_CLASS()
struct PartialHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit PartialHolder(Allocator& allocator) noexcept : items(allocator) {
    }

    ROCKS_PROPERTY() PartialLink link;
    ROCKS_PROPERTY() ObjectRefArray<Object> items;
    ROCKS_PROPERTY() int32 plain = 0;
    // Cooked 적용이 건너뛰는 참조다(건너뛴 값의 참조는 콜백을 부르지 않는다).
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) ObjectRef<Object> editorLink;
#endif
};

} // namespace rocks::reflection_fixture
