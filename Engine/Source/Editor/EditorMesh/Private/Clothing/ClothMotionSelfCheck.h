#pragma once

namespace rocks::editor {

class MeshEditorWindow;
class TransactionHistory;
struct PanelSelfCheckContext;

// 저장하지 않은 천이 미리보기에서 움직이는지 보는 셸 self-test다(Docs/Design/MeshEditor 15.5절 4).
// 임포트한 스킨 메시 LOD 0의 마지막 섹션으로 천을 만들어 묶고 Max Distance를 칠한 뒤, 저장하지 않고
// 그 천이 처질 때까지 셸 프레임을 돌려 캡처한다(SkeletalMeshClothMoves.ppm). 끝나면 실행 취소하고
// 천이 없는 메시가 다시 보일 때까지 기다린다. Clothing 탭은 열었다가 닫는다. 실패는 항목마다 Error
// 로그와 거짓이다. context의 drawFrames나 capture가 비었으면 보지 않고 참이다.
bool CheckClothMotion(MeshEditorWindow& window, TransactionHistory& history,
                      const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
