#pragma once

#include "../Outliner/OutlinerActions.h"

namespace rocks::editor {

// 레벨 보이기 명령 종류다(Docs/Design/RocksStrata 44.4.2절 5 — UE FLevelEditorCommands의 Show·Hide
// 계열). Hierarchy는 고른 Actor와 그 부착 자손이다.
enum class LevelVisibilityKind : uint8 {
    ToggleSelected,
    HideSelected,
    ShowSelected,
    ToggleSelectedHierarchy,
    HideSelectedHierarchy,
    ShowSelectedHierarchy,
    // 고른 것만 보인다(나머지는 숨긴다).
    ShowOnlySelected,
    // 숨긴 것을 모두 보인다.
    ShowAll
};

// 레벨 보이기 계산이다(44.4.2절 5). 대상 레벨(OutlinerEditTarget::level — 비면 영구 Level)의
// Actor만 본다(컴포넌트를 골랐으면 그 소유 Actor). 창이 없어 EditorTests가 시험한다. 게임 스레드
// 전용이다.
//
// 사용 예(H 키):
//   if (LevelVisibility::CanApply(target, LevelVisibilityKind::ToggleSelectedHierarchy)) {
//       auto applied = LevelVisibility::Apply(target,
//                                             LevelVisibilityKind::ToggleSelectedHierarchy);
//   }
class LevelVisibility final {
public:
    // kind 명령이 켜지는지다: Hide는 대상에 보이는 것이, Show는 숨긴 것이 있어야 하고(UE
    // CanHideSelectedActors·CanShowSelectedActors — Hierarchy는 자손까지 본다), Toggle·ShowOnly는
    // 고른 Actor가 있어야 하며, ShowAll은 늘 켜진다. 대상이 유효하지 않거나 선택을 읽지 못하면
    // 거짓이다.
    static bool CanApply(const OutlinerEditTarget& target, LevelVisibilityKind kind) noexcept;

    // kind를 기록 하나로 적용한다. Toggle은 고른 것이 모두 숨었을 때만 보이고 아니면 숨긴다(UE
    // Internal_ToggleSelectedVisibility). Hide 둘은 선택도 비운다(UE ACTOR HIDE SELECTED 뒤
    // SelectNone — 같은 기록). 하나도 바뀌지 않으면 기록이 없다.
    //
    // 오류: 대상이 유효하지 않으면 Rejected·UnknownDocument, 고른 Actor가 필요한데 없으면
    // Rejected·NoTargets, 선택·자손을 모으지 못하면 Failed와 그 오류다. 중간 명령이 실패하면
    // 기록을 취소하고 그 결과다.
    static CommandResult Apply(const OutlinerEditTarget& target, LevelVisibilityKind kind) noexcept;
};

} // namespace rocks::editor
