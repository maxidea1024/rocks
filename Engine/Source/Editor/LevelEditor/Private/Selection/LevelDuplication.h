#pragma once

#include "../Outliner/OutlinerActions.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/ActorDuplicatePlan.h>

namespace rocks::editor {

// 복제 한 번의 결과다. sources와 copies는 같은 차례다. 복제하지 못했으면 copies가 비어 있다.
struct LevelDuplicationOutcome {
    explicit LevelDuplicationOutcome(Allocator& allocator) noexcept
        : sources(allocator), copies(allocator), refused(allocator) {
    }

    Array<ObjectHandle> sources;
    Array<ObjectHandle> copies;
    // 복제할 수 없어 뺀 것이다.
    Array<ActorDuplicateRefused> refused;
};

// 레벨에서 고른 것을 복제한다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.4절,
// 62-ComponentDuplicate.ko.md 62.6절). Actor를 골랐으면 복제할 수 없는 Actor는 빼고 나머지를
// 복제한다. 컴포넌트를 골랐으면 고른 컴포넌트를 그 Actor 안에 복제한다. 결과는 NotifyDuplication이
// 알린다. 게임 스레드 전용이다.
//
// 사용 예:
//   LevelDuplicationOutcome outcome(allocator);
//   if (LevelDuplication::CanRun(target)) {
//       auto made = LevelDuplication::RunSelected(target, offset, outcome);
//   }
class LevelDuplication final {
public:
    // 고른 것을 복제할 수 있는 상태인지다. 구조를 바꿀 수 있고, 컴포넌트를 골랐으면 모두 복제할 수
    // 있어야 한다(ComponentActions::CanDuplicate). 아니면 레벨 스크립트를 고르지 않았고 Actor를
    // 하나 이상 골라야 한다. 복제할 수 없는 Actor만 골라도 참이다(눌렀을 때 까닭을 말한다). 선택을
    // 읽지 못하면 거짓이다.
    static bool CanRun(const OutlinerEditTarget& target) noexcept;

    // 컴포넌트를 골랐는지다. 그때 고른 Actor는 그 주인이므로 복제할 Actor로 읽지 않는다. 선택을
    // 읽지 못하면 참이다(주인을 잘못 복제하지 않는다).
    static bool HasComponents(const OutlinerEditTarget& target) noexcept;

    // 문서에서 고른 Actor를 고른 차례로 out에 쓴다. 오류: 대상이 유효하지 않으면 InvalidArgument,
    // 할당 실패.
    static Result<void> SelectedActors(const OutlinerEditTarget& target,
                                       Array<ObjectHandle>& out) noexcept;

    // actors 가운데 복제할 수 있는 것을 offset(cm)만큼 옮겨 복제하고 사본을 고른다. 기록
    // 하나이고 이름은 "Duplicate Actors"다. 남은 것이 없으면 Rejected·NoTargets이고 out.refused에
    // 까닭이 있다. 대상이 유효하지 않으면 Rejected·UnknownDocument, 나누지 못하면 Failed다.
    static CommandResult Run(const OutlinerEditTarget& target, Span<const ObjectHandle> actors,
                             const Vec3d& offset, LevelDuplicationOutcome& out) noexcept;

    // 고른 것을 복제하고 사본을 고른다. 컴포넌트를 골랐으면 고른 컴포넌트를 제자리에
    // 복제한다(offset은 쓰지 않는다 — STD448, 기록 이름은 "Duplicate Component"나 "Duplicate
    // Components"). 아니면 고른 Actor를 Run으로 복제한다. 오류는 Run과 같다.
    static CommandResult RunSelected(const OutlinerEditTarget& target, const Vec3d& offset,
                                     LevelDuplicationOutcome& out) noexcept;

    // 폴더를 함께 골랐을 때 켜지는지다. 폴더와 Actor만 함께 복제한다. 컴포넌트나 레벨 스크립트가
    // 있으면 거짓이다(그것만 말없이 빠지지 않게 — STD444).
    static bool CanRunWithFolders(const OutlinerEditTarget& target) noexcept;

    // 고른 컴포넌트 components를 끄는 중에 제자리에 복제하면 사본이 그 자리에 남는지다. 사본이
    // 끌리는 것 아래에 붙으면 거짓이다: 루트의 사본은 루트에 붙고, 부모를 고르지 않았는데 더 위
    // 조상을 골랐으면 부모와 함께 끌린다. 부모도 골랐으면 사본이 부모의 사본에 붙는다. 읽지 못하면
    // 거짓이다.
    static bool CopiesStayPut(World& world, Span<const ObjectHandle> components) noexcept;
};

} // namespace rocks::editor
