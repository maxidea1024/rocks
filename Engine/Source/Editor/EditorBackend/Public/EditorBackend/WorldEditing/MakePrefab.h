#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <Object/ObjectHandle.h>

// 선택한 Actor로 prefab을 만드는 편집의 거부 까닭이다(Docs/Design/Prefab/
// 42-Pf10gMakePrefab.ko.md).
namespace rocks::editor {

// 선택한 Actor로 prefab을 만들 수 없는 까닭이다. 화면은 이것으로 알림 글을 고른다.
enum class MakePrefabRefusal : uint8 {
    // 거부가 아니다. 호출이 실패했으면 까닭은 ErrorCode다(할당 실패 등).
    None,
    // 고른 Actor가 없다.
    Empty,
    // 서로 다른 Level의 Actor를 골랐다.
    SeveralLevels,
    // WorldSettings, 레벨 스크립트, 저장하지 않는 Actor(자식 Actor 포함)다.
    Unsaveable,
    // 지형의 높이나 칠한 식생처럼 prefab에 담지 못하는 데이터가 있다.
    NativeData,
    // 고른 것이나 그것을 가리키는 객체가 읽기 전용 Level에 있다.
    ReadOnlyLevel,
    // 고른 것이 밖의 객체를 가리킨다.
    OutsideReference,
    // 밖에서 가리키는데 새 prefab으로 옮길 수 없는 참조다(이벤트 연결 등).
    FixedReference,
    // 밖의 부모가 만든 기울임이라 위치·회전·크기로 나타낼 수 없다.
    Shear,
    // prefab 인스턴스나 자식 Actor와 얽힌 부착이라 저장할 수 없다.
    NestedAttachment,
    // 중첩으로 넣을 수 없는 인스턴스다. 자세한 까닭은 MakePrefabFailure::placed다.
    Instance,
    // 지형의 구역처럼 다른 Actor의 일부라 혼자 옮길 수 없다.
    PartOfAnother
};

// 만들지 못한 까닭과 그 객체다.
struct MakePrefabFailure {
    MakePrefabRefusal refusal = MakePrefabRefusal::None;
    // refusal이 Instance일 때의 까닭이다.
    PlacedPrefabRefusal placed = PlacedPrefabRefusal::None;
    // 까닭이 된 Actor나 객체다. 알 수 없으면 null이다.
    ObjectHandle object{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
