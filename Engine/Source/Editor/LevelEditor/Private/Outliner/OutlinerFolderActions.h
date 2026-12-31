#pragma once

#include "../Selection/LevelDuplication.h"
#include "OutlinerActions.h"
#include "OutlinerFolderCandidate.h"
#include "OutlinerFolderDropCheck.h"

#include <EditorBackend/WorldEditing/ActorFolders.h>

namespace rocks::editor {

// Outliner의 폴더 동작 흐름이다(Docs/Design/RocksStrata 46.5절 — UE SSceneOutliner·FActorMode).
// 폴더를 고치는 일은 ActorFolders가 하고, 여기는 선택·Actor 명령과 묶는 일과 판정을 한다. 창이
// 없어 EditorTests가 시험한다. 오류·revision 규칙은 OutlinerActions와 같다. 게임 스레드 전용이다.
//
// 사용 예(Outliner Create Folder):
//   Guid created;
//   auto made = OutlinerFolderActions::Create(target, document.Revision(), actors, folders,
//   created); if (made.IsSuccess()) { ... created 행의 이름 편집을 연다 ... }
class OutlinerFolderActions final {
public:
    // 폴더와 함께 지우는 범위 제목이다(Actor만 지우는 범위와 같다).
    static constexpr StringView DeleteTitle = "Delete";
    // 폴더 안의 것까지 복제하는 범위 제목이다(UE "Duplicate Folders Hierarchy").
    static constexpr StringView DuplicateHierarchyTitle = "Duplicate Folders Hierarchy";

    // actors와 folders의 공통 폴더 안에 새 폴더를 만들고 그것들을 넣는다(ActorFolders::Create).
    // 새 폴더를 고를 수 있게 문서 선택을 같은 기록에서 비운다(폴더는 문서 선택에 없다).
    static CommandResult Create(const OutlinerEditTarget& target, uint64 revision,
                                Span<const ObjectHandle> actors, Span<const Guid> folders,
                                Guid& created) noexcept;
    // parent 안에 빈 폴더를 만든다(Create Subfolder — 선택은 Create와 같다).
    static CommandResult CreateInside(const OutlinerEditTarget& target, uint64 revision,
                                      const Guid& parent, Guid& created) noexcept;

    // folder의 이름을 바꾼다.
    static CommandResult Rename(const OutlinerEditTarget& target, uint64 revision,
                                const Guid& folder, StringView text) noexcept;

    // 문서에서 고른 것(LevelSelection::Delete)과 folders를 기록 하나로 지운다. 폴더 안의 고르지
    // 않은 것은 남는다(STD290). 고른 것이 없으면 폴더만 지운다.
    static CommandResult Delete(const OutlinerEditTarget& target, uint64 revision,
                                Span<const Guid> folders) noexcept;

    // actors를 offset(cm)만큼 옮겨 복제하고 folders를 같은 부모 아래에 복제해, folders에 든 사본을
    // 새 폴더로 옮긴다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.6절). 기록 하나이고
    // 이름은 title이다. 사본을 고르고, 사본이 없으면 문서 선택을 비운다. 복제할 수 없는 Actor는
    // 빼고 out.refused에 담는다(남은 Actor가 없어도 폴더는 복제한다). created는 folders와 같은
    // 차례의 새 폴더 id다. 실패면 아무것도 바꾸지 않고 out.copies와 created가 비어 있다.
    // folders가 비면 Rejected·NoTargets다(LevelDuplication::Run을 쓴다).
    static CommandResult Duplicate(const OutlinerEditTarget& target, uint64 revision,
                                   Span<const Guid> folders, Span<const ObjectHandle> actors,
                                   const Vec3d& offset, StringView title,
                                   LevelDuplicationOutcome& out, Array<Guid>& created) noexcept;

    // folder(영이면 없앤다)를 새 Actor가 들어갈 현재 폴더로 한다(ActorFolders::SetCurrent
    // — 46.6절).
    static CommandResult SetCurrent(const OutlinerEditTarget& target, uint64 revision,
                                    const Guid& folder) noexcept;

    // actors와 folders를 parent(영이면 맨 위) 안으로 옮긴다. 부모와 함께 고른 자식은 부모를 따른다
    // (ActorFolderSources). 폴더에 든 것이 하나도 없고 맨 위로 옮기면 떼기만 하는 것이므로
    // OutlinerActions::Detach다(제목이 "Detach actors"로 남는다).
    static CommandResult MoveTo(const OutlinerEditTarget& target, uint64 revision,
                                const Guid& parent, Span<const ObjectHandle> actors,
                                Span<const Guid> folders) noexcept;

    // MoveTo 전 판정이다(끌어 놓기·Move To — UE FActorMode::ValidateDrop). MoveTo가 옮길 것(부모와
    // 함께 고른 자손은 뺀다)만 본다. 하나라도 옮길 수 없는 폴더(자기 안·같은 이름)가 있으면 그것,
    // 모두 이미 그 자리면 첫 항목의 AlreadyThere다. 일부만 이미 그 자리면 나머지를 옮긴다.
    // subject는 받은 목록의 차례다. 할당 실패면 Warning 뒤 UnknownFolder다(놓지 못한다).
    static OutlinerFolderDropCheck CheckDrop(Allocator& allocator, World& world,
                                             const ActorFolderTree& tree, const Guid& parent,
                                             Span<const ObjectHandle> actors,
                                             Span<const Guid> folders) noexcept;

    // Move To 선택기의 폴더를 out에 쓴다: 경로에 filter가 들어 있고(ASCII 대소문자 무시, 빈
    // filter는 전부) moved와 그 하위 폴더가 아닌 것이며 경로 순(대소문자 무시, 숫자는 값)이다.
    // 오류: 할당 실패(out은 비어 있다).
    static Result<void> MoveCandidates(Allocator& allocator, const ActorFolderTree& tree,
                                       Span<const Guid> moved, StringView filter,
                                       Array<OutlinerFolderCandidate>& out) noexcept;
};

} // namespace rocks::editor
