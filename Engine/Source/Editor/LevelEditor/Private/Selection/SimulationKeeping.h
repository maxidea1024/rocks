#pragma once

#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks {
class Allocator;
} // namespace rocks

namespace rocks::ui {
class CommandList;
} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class EditorWorldSource;
struct SimulationChanges;

// 지금 도는 게임의 World를 보이고 고른 것이 있는지다(Docs/Design/RocksStrata 54.7절 — UE 문맥
// 메뉴의 Preview 묶음이 나오는 조건). edited는 옮겨 받을 편집 레벨이고, 열려 있어야 한다.
bool OffersSimulationChanges(const EditorWorldSource& shown,
                             const EditorWorldSource& edited) noexcept;

// 옮긴 결과를 알리는 글이다(54.7절 5). actor는 값을 옮긴 첫 Actor의 이름이다(하나만 옮겼을 때
// 쓴다).
Text SimulationChangesText(const SimulationChanges& changes, const Text& actor) noexcept;

// "LevelEditor" 셋의 Keep Simulation Changes(K)를 list에 매핑한다. shown이 보이는 게임 World에서
// 고른 Actor의 값을 edited의 같은 Actor로 옮기고 결과를 알림으로 보인다. 옮길 값이 있을 때만
// 켜진다. notifications가 null이면 결과를 Info로 남긴다. 모두 list보다 오래 산다. 오류:
// ui::CommandList::Map의 것.
//
// 사용 예(Outliner):
//   MapKeepSimulationCommand(*list, allocator, worldSource, levelSession, notifications);
Result<void> MapKeepSimulationCommand(ui::CommandList& list, Allocator& allocator,
                                      EditorWorldSource& shown, EditorWorldSource& edited,
                                      EditorNotifications* notifications) noexcept;

} // namespace rocks::editor
