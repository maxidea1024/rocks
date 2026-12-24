#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class MeshEditorWindow;
class TransactionHistory;
struct PanelSelfCheckContext;

// CheckClothPaintDrawing의 재료다. 참조는 호출 동안 산다.
struct ClothPaintSelfCheckArgs {
    MeshEditorWindow& window;
    TransactionHistory& history;
    EditorPackageSet& packages;
    ObjectHandle mesh{};
};

// 천 칠하기 그림의 셸 self-test다(Docs/Design/MeshEditor 14.7절 10): 미리보기에 보이는 메시 둘레에
// 치마 모양 천을 더하고, 칠하기를 켜고, 포인터를 천 위에 둔 화면을 캡처하고, 한 획을 칠한 뒤 모두
// 되돌린다. 메시는 저장하지 않고 처음 내용으로 돌아간다. 실패는 항목마다 Error 로그와 거짓이다.
// context의 drawFrames나 capture가 비었으면 아무것도 하지 않고 참이다.
bool CheckClothPaintDrawing(const ClothPaintSelfCheckArgs& args,
                            const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
