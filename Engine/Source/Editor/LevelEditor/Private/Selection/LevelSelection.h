#pragma once

#include "../Outliner/OutlinerActions.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::editor {

class WorldDocument;

// 레벨 선택 명령 종류다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 18 — UE
// FLevelEditorCommands Select 계열).
enum class LevelSelectionKind : uint8 {
    // 대상 레벨 Actor 전부(UE edactSelectAll).
    All,
    // 비운다(UE SelectNone "Unselect All").
    None,
    // 고르지 않은 것만(UE edactSelectInvert).
    Invert,
    // 지금 선택 + 붙은 자식(UE edactSelectAllChildren(false)).
    ImmediateChildren,
    // 지금 선택 + 자손 전부(UE edactSelectAllChildren(true)).
    AllDescendants,
    // 지금 선택 + 고른 Actor와 정확히 같은 타입(UE edactSelectOfClass — 하위 타입 제외).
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
    // 거짓이고, NeedsSelection이면 고른 것이 있어야 한다. Tryout 중에도 같다.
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
};

} // namespace rocks::editor
