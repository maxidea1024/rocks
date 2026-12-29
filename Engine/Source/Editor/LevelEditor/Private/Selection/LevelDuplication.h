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

// 레벨에서 고른 Actor를 복제한다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.4절). 복제할
// 수 없는 Actor는 빼고 나머지를 복제한다. 결과는 NotifyDuplication이 알린다. 게임 스레드 전용이다.
//
// 사용 예:
//   Array<ObjectHandle> actors(allocator);
//   LevelDuplicationOutcome outcome(allocator);
//   if (LevelDuplication::CanRun(target) && LevelDuplication::SelectedActors(target, actors)) {
//       auto made = LevelDuplication::Run(target, actors.View(), offset, outcome);
//   }
class LevelDuplication final {
public:
    // 고른 Actor를 복제할 수 있는 상태인지다: 구조를 바꿀 수 있고, 컴포넌트와 레벨 스크립트를
    // 고르지 않았고, Actor를 하나 이상 골랐다. 복제할 수 없는 Actor만 골라도 참이다(눌렀을 때
    // 까닭을 말한다). 선택을 읽지 못하면 거짓이다.
    static bool CanRun(const OutlinerEditTarget& target) noexcept;

    // 문서에서 고른 Actor를 고른 차례로 out에 쓴다. 오류: 대상이 유효하지 않으면 InvalidArgument,
    // 할당 실패.
    static Result<void> SelectedActors(const OutlinerEditTarget& target,
                                       Array<ObjectHandle>& out) noexcept;

    // actors 가운데 복제할 수 있는 것을 offset(cm)만큼 옮겨 복제하고 사본을 고른다. 기록
    // 하나이고 이름은 "Duplicate Actors"다. 남은 것이 없으면 Rejected·NoTargets이고 out.refused에
    // 까닭이 있다. 대상이 유효하지 않으면 Rejected·UnknownDocument, 나누지 못하면 Failed다.
    static CommandResult Run(const OutlinerEditTarget& target, Span<const ObjectHandle> actors,
                             const Vec3d& offset, LevelDuplicationOutcome& out) noexcept;
};

} // namespace rocks::editor
