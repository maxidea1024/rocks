#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <UiCore/DragOperation.h>

namespace rocks::ui {

// OS가 파일을 끄는 외부 끌기의 데이터 종류다(Docs/Design/UiToolkit 36.10절 DT3 — UE
// FExternalDragOperation). 경로는 플랫폼이 Enter부터 주면 그때부터, 아니면 드롭 때 창 호스트가
// 넣는다(끄는 동안 비어 있을 수 있다 — 후보·Over 판정은 형식을 먼저 본다, 36.5절). 수명: 창
// 호스트는 창마다 연산 하나를 여러 세션에 다시 쓰고 세션이 끝나면 경로를 비운다 — Paths()는 그
// 세션의 콜백(OnDragOver·OnDrop) 안에서만 유효하니 나중에 쓸 경로(비동기 임포트)는 복사한다.
//
// 사용 예(요소):
//   bool OnDrop(const DragEvent& event) noexcept override {
//       const auto* files = DragOperationCast<OsFileDragOperation>(event.operation.Get());
//       return files && Import(files->Paths());
//   }
class ROCKS_UICORE_API OsFileDragOperation final : public DragOperation {
    ROCKS_UI_DRAG_OPERATION(OsFileDragOperation, DragOperation)

public:
    explicit OsFileDragOperation(Allocator& allocator) noexcept;

    // 드롭한 파일 경로를 복사해 둔다(빈 목록이면 지운다). 할당 실패는 OutOfMemory이고 앞 목록은
    // 지워진다.
    Result<void> SetPaths(Span<const String> paths) noexcept;
    Span<const String> Paths() const noexcept;

private:
    Allocator& allocator_;
    Array<String> paths_;
};

} // namespace rocks::ui
