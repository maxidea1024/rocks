#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class MeshEditorWindow;
class TransactionHistory;
struct PanelSelfCheckContext;

// 정적 메시 viewport의 셸 self-test가 쓰는 창과 메시다.
struct StaticMeshViewSelfCheckArgs {
    MeshEditorWindow& window;
    TransactionHistory& history;
    EditorPackageSet& packages;
    ObjectHandle mesh{};
};

// 정적 메시 viewport의 셸 self-test다(Docs/Design/MeshEditor 16.6절): 소켓과 구를 메시에 잠시 더해
// 소켓·단순 충돌·법선을 켠 화면을 캡처하고, 소켓과 변을 진짜 클릭으로 고르고, Show 메뉴와 변을 고른
// UV 화면을 캡처한 뒤 메시와 보기를 되돌린다. 실패는 항목마다 Error 로그와 거짓이다. context의
// drawFrames나 capture가 비었으면 아무것도 하지 않고 참이다.
bool CheckStaticMeshView(const StaticMeshViewSelfCheckArgs& args,
                         const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
