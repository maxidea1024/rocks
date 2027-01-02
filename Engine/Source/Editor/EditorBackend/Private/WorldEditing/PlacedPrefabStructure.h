#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class World;

} // namespace rocks

// 놓은 prefab 인스턴스의 구조 편집을 받을지
// 정한다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절 "E3"). 인스턴스의 것이 아닌 객체는 늘
// None이다. 레벨이 기록으로 추적하지 않는 인스턴스는 저장하지 못하므로 모두 PlacedPrefab이다.
// 명령은 답을 거부로, 기록 함수는 RefusePlacedEdit로 바꾼다.
namespace rocks::editor::detail {

// 인스턴스의 객체 object를 고치거나 그 아래의 것을 더하고 뺄 수 있는지다.
CommandIssue PlacedEditIssue(World& world, ObjectHandle object) noexcept;

// actor에 type의 컴포넌트를 더할 수 있는지다. 루트가 없는 Actor에 더한 SceneComponent는 새 루트가
// 되는데, 배치가 바뀐 루트를 적지 못한다(PlacedPrefabRoot).
CommandIssue PlacedComponentIssue(World& world, ObjectHandle actor, TypeId type) noexcept;

// child를 parent에 붙이거나(parent가 null이면) 뗄 수 있는지다. 한 인스턴스 안의, Actor의 루트가
// 아닌 컴포넌트끼리만 된다(PlacedPrefabAttachment).
CommandIssue PlacedAttachIssue(World& world, ObjectHandle child, ObjectHandle parent) noexcept;

// issue가 None이 아니면 Warning을 남기고 Unsupported다. action은 로그에 넣을 영어 동사구다.
Result<void> RefusePlacedEdit(CommandIssue issue, ObjectHandle object, StringView action) noexcept;

// object나 그 아래의 객체가 가진 이벤트에 저장되는 바인딩이 있는지다. 오류: 객체를 읽는 오류, 할당
// 실패.
Result<bool> HasSavedEventBindings(Allocator& allocator, World& world,
                                   ObjectHandle object) noexcept;

} // namespace rocks::editor::detail
