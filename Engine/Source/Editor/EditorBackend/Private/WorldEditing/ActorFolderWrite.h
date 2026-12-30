#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Object/EditChange.h>
#include <World/World.h>

namespace rocks::editor {
class TransactionHistory;
} // namespace rocks::editor

namespace rocks::editor::detail {

// Actor::folderId·Level::folders의 필드 id다(등록 표에 고정). 필드 이름이 바뀌어 없으면 Error를
// 남기고 영 id다(편집 명령이 InvalidValue로 거부한다).
Guid ActorFolderFieldId() noexcept;
Guid LevelFoldersFieldId() noexcept;

// actor와 그 부착 자손 Actor를 out 끝에 더한다(부모 먼저 — UE TraverseActorTree_ParentFirst).
// 오류: 객체를 빌리지 못함, 할당 실패(out은 일부만 찰 수 있다).
Result<void> CollectActorTree(World& world, ObjectHandle actor, Array<ObjectHandle>& out) noexcept;

// actor에서 부착 부모를 끝까지 따라간 Actor다(붙어 있지 않으면 자기).
ObjectHandle TopmostAttachParent(World& world, ObjectHandle actor) noexcept;

// childComponent가 어느 Actor의 루트면 그 Actor와 자손의 폴더를 parentActor의 맨 위 부모와 같게
// 쓴다(46.4절 STD291 — UE SetFolderPath_Recursively). 이미 같으면 쓰지 않는다. 열린 Transaction
// 안에서 부른다(기록부가 필드 값을 잡는다). 오류: 자손을 모으지 못함, 편집 진입 거부, 첫 대상별
// 실패.
Result<void> SyncAttachedActorFolder(Allocator& allocator, TransactionHistory& history,
                                     World& world, ObjectHandle childComponent,
                                     ObjectHandle parentActor, EditOrigin origin) noexcept;

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
