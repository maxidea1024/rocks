#pragma once

#include <UiCore/DragOperation.h>

namespace rocks::ui {

// OS가 파일을 끌고 있는 동안 후보 판정에 사용하는 데이터 종류다.
// 실제 경로는 OS가 드롭을 확정한 뒤 플랫폼 이벤트로 전달한다.
class OsFileDragOperation final : public DragOperation {
    ROCKS_UI_DRAG_OPERATION(OsFileDragOperation, DragOperation)

public:
    OsFileDragOperation() noexcept = default;
};

} // namespace rocks::ui
