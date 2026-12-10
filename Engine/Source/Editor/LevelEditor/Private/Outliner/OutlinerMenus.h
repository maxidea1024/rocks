#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>

namespace rocks::editor {

// Outliner 문맥 메뉴 묶음 이름이다(Docs/Design/RocksStrata 25장 STD82·25.5절 7 — 다른 모듈의 자리
// 대상).
inline constexpr StringView OutlinerActorEditSection = "ActorEdit";
inline constexpr StringView OutlinerHistorySection = "History";
// ActorEdit 묶음의 명령 항목 이름이다(셸 Generic Rename·Delete — 26장 STD89).
inline constexpr StringView OutlinerRenameEntry = "Rename";
inline constexpr StringView OutlinerDeleteEntry = "Delete";

// Outliner 문맥 메뉴 동적 묶음이다(OutlinerView::FillMenuSection이 채운다).
enum class OutlinerMenuSection : uint8 {
    // Undo·Redo(기록 제목 — 동작은 레벨 기록부, 단축키는 Generic 바인딩).
    History
};

// LevelEditor 소유자로 `LevelEditor.Outliner.ContextMenu`를 등록한다: ActorEdit는 Generic
// Rename·Delete 명령 항목(채우기 문맥의 범위 목록에서 글·단축키·켜짐 — 26장 STD89), History는
// 동적 묶음(문맥 객체 OutlinerView를 찾아 FillMenuSection — 없으면 NotFound로 그 묶음만 빠진다).
// lease는 소유자가 남은 동안 이 모듈 코드를 보존한다. 오류는 등록부의 것이다.
Result<MenuOwnerToken> RegisterOutlinerMenus(MenuRegistry& registry, ModuleLease lease) noexcept;

} // namespace rocks::editor
