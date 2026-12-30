#pragma once

#include "../Outliner/OutlinerActions.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::editor {

class WorldDocument;

// 레벨 선택 명령 종류다(Docs/Design/RocksStrata 36.3절 18 — UE
// FLevelEditorCommands Select 계열).
enum class LevelSelectionKind : uint8 {
    // 지금 선택 + 보이는 대상 레벨 Actor 전부(UE edactSelectAll — 숨긴 것은 새로 고르지 않는다).
    All,
    // 비운다(UE SelectNone "Unselect All").
    None,
    // 고르지 않은 것만(UE edactSelectInvert — 숨긴 것의 고름은 그대로다).
    Invert,
    // 지금 선택 + 붙은 자식(UE edactSelectAllChildren(false)).
    ImmediateChildren,
    // 지금 선택 + 자손 전부(UE edactSelectAllChildren(true)).
    AllDescendants,
    // 지금 선택 + 고른 Actor와 정확히 같은 타입(UE edactSelectOfClass — 하위 타입·숨긴 것 제외).
    SameClass
};

// 레벨 선택 계산이다(36.3절 18). 대상 레벨(OutlinerEditTarget::level — 비면 영구 Level)의 Actor만
// 본다(Outliner 행과 같은 거름 — 파괴 대기 제외, Actor::GetLevel이 그 레벨). 창이 없어
// EditorTests가 시험한다. 게임 스레드 전용이다.
//
// 사용 예(주 메뉴 Select All):
//   auto applied = LevelSelection::Apply(target, LevelSelectionKind::All);
class LevelSelection final {
public:
    // kind가 고른 Actor를 요구하는지다(Children·Descendants·SameClass — UE
    // CanSelectAllActorsOfClass).
    static bool NeedsSelection(LevelSelectionKind kind) noexcept;
    // kind 명령이 켜지는지다(36.3절 18 — 주 메뉴와 Outliner 명령이 같이 쓴다). document가 없으면
    // 거짓이고, NeedsSelection이면 레벨 스크립트 말고 고른 것이 있어야 한다. Tryout 중에도 같다.
    static bool CanApply(const WorldDocument* document, LevelSelectionKind kind) noexcept;

    // world의 level Actor로 kind의 새 선택을 out에 쓴다(먼저 비운다). 지금 선택(selected)을 남기는
    // 종류는 그 순서를 먼저 두고, 새로 더한 것은 레벨 훑기 순서다(중복 없음). selected 가운데 대상
    // 레벨 Actor가 아닌 것은 남기지도 않는다(다른 레벨·파괴 대기).
    //
    // 오류: Actor·타입을 읽지 못하면 그 오류, 할당 실패는 OutOfMemory다(out은 비어 있다).
    static Result<void> Collect(World& world, ObjectHandle level, LevelSelectionKind kind,
                                Span<const ObjectHandle> selected,
                                Array<ObjectHandle>& out) noexcept;

    // target 문서의 지금 선택으로 Collect한 뒤 문서 선택을 바꾼다(OutlinerActions::Select —
    // Replace 한 번, 기록 하나, 같으면 기록 없음). 대상이 유효하지 않으면 Rejected·
    // UnknownDocument, NeedsSelection인데 고른 것이 없거나 남은 것이 없으면(지금 선택이 모두 다른
    // 레벨·파괴 대기) Rejected·NoTargets(선택·기록 그대로), Collect 실패는 Failed와 그 오류다.
    static CommandResult Apply(const OutlinerEditTarget& target, LevelSelectionKind kind) noexcept;

    // 고른 것을 지울 수 있는지다(47.6.1절 9 — Outliner와 viewport의 Delete가 같이 쓴다): 컴포넌트를
    // 골랐으면 그 가운데 지울 수 있는 것이 있어야 하고, 아니면 Actor를 골랐으면 된다(레벨
    // 스크립트가 섞이면 거짓 — HasLevelScript). 대상이 유효하지 않거나 선택을 읽지 못하면 거짓이다.
    static bool CanDelete(const OutlinerEditTarget& target) noexcept;
    // Actor로 지울 선택에 레벨 스크립트가 있는지다. 있으면 Delete가 전체를 거부한다. 컴포넌트를
    // 골랐으면 컴포넌트를 지우므로 거짓이다. 대상이 유효하지 않거나 선택을 읽지 못해도 거짓이다.
    static bool HasLevelScript(const OutlinerEditTarget& target) noexcept;
    // 고른 컴포넌트를(ComponentActions::Delete), 컴포넌트를 고르지 않았으면 고른 Actor를
    // 지운다(UE — 정규화한 대상). 지울 수 없는 컴포넌트뿐이면 Rejected·NoTargets이고 Actor는
    // 그대로다. 대상이 유효하지 않으면 Rejected·UnknownDocument, 선택을 읽지 못하면 Failed다.
    static CommandResult Delete(const OutlinerEditTarget& target) noexcept;
};

} // namespace rocks::editor
