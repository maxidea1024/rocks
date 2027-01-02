#pragma once

namespace rocks::editor {

class SkeletalMeshModeling;
struct PanelSelfCheckContext;

// Toolbox의 셸 self-test다(Docs/Design/MeshModeling 4.4절): 도구를 고르기 전, Smooth를 켠 동안,
// 도구만 끝낸 뒤, 되돌린 뒤의 창을 캡처한다. 에셋에 적용하고 되돌리는 것도 본다. 메시, 고른 묶음,
// 도구를 켜 둔 상태는 되돌린다. 실패는 항목마다 Error 로그와 거짓이다. context가 프레임·캡처 함수를
// 주지 않으면 아무것도 하지 않고 참이다.
bool CheckSkeletalMeshModeling(SkeletalMeshModeling& modeling,
                               const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
