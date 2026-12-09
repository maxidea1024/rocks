#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 펼친 노드 참조 행 시험의 weak struct 멤버다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절).
ROCKS_STRUCT()
struct ExpandedReferenceLink {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() WeakObjectRef<Object> target;
};

// 펼친 노드 참조 행 fixture다(14.8절 — WorldExpandedReferenceTests·LevelExpandedReferenceTests):
// weak 자리마다 행 만들기·되살리기를 본다. 행으로 담을 수 있는 자리는 single(최상위
// 필드)·locked(ReadOnly 자리 — 되살리기는 로드 복원 쓰기)·list(배열 원소)·link.target(struct
// 멤버)·editorWeak(EditorOnly 필드 — editorOnly 행)이고, keyed(Map 값)는 경로로 다시 가리킬 수 없어
// 담지 못한다.
ROCKS_CLASS()
class ExpandedReferenceProbe final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit ExpandedReferenceProbe(Allocator& allocator) noexcept
        : Component(allocator), list(allocator), keyed(allocator) {
    }

    ROCKS_PROPERTY() WeakObjectRef<Object> single;
    ROCKS_PROPERTY(ReadOnly) WeakObjectRef<Object> locked;
    ROCKS_PROPERTY() Array<WeakObjectRef<Object>> list;
    ROCKS_PROPERTY() ExpandedReferenceLink link;
    ROCKS_PROPERTY() OrderedMap<int32, WeakObjectRef<Object>> keyed;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) WeakObjectRef<Object> editorWeak;
#endif
};

} // namespace rocks::world_fixture
