#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>

namespace rocks::editor {

// Outliner 문맥 메뉴 묶음 이름이다(Docs/Design/RocksStrata 25장 STD82·25.5절 7 — 다른 모듈의 자리
// 대상).
inline constexpr StringView OutlinerActorEditSection = "ActorEdit";
inline constexpr StringView OutlinerHistorySection = "History";

// Outliner 문맥 메뉴 묶음이다(OutlinerView::FillMenuSection이 채운다).
enum class OutlinerMenuSection : uint8 {
    // Rename(F2)·Delete.
    ActorEdit,
    // Undo·Redo(기록 제목).
    History
};

// LevelEditor 소유자로 `LevelEditor.Outliner.ContextMenu`와 묶음마다 동적 묶음을 등록한다(문맥
// 객체 OutlinerView를 찾아 FillMenuSection — 없으면 NotFound로 그 묶음만 빠진다). lease는 소유자가
// 남은 동안 이 모듈 코드를 보존한다. 오류는 등록부의 것이다.
Result<MenuOwnerToken> RegisterOutlinerMenus(MenuRegistry& registry, ModuleLease lease) noexcept;

} // namespace rocks::editor
