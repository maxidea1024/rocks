#pragma once

namespace rocks::editor {

class MeshSkeletonTools;
struct PanelSelfCheckContext;

// 셸 self-test의 Skeleton Tree 검사다(Docs/Design/MeshEditor 17.4절): 본이 있는 메시의 트리가 본을
// 보이고, 하나를 고르면 그 행이 골라지는지 본 뒤 캡처한다. 고른 것은 되돌린다. context가
// 프레임·캡처 함수를 주지 않으면 아무것도 하지 않고 참이다. 실패는 항목마다 Error 로그와 거짓이다.
bool CheckSkeletonTree(MeshSkeletonTools& tools, const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
