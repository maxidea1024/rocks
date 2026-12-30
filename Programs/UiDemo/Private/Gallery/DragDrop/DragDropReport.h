#pragma once

#include "DragDropStatus.h"
#include "GalleryDragOperation.h"

// 끌기 끝을 상태 글자로 알리는 콜백을 만든다(Docs/Design/UiToolkit 29.6절): 받지 않음("Not
// handled: 이름" — 놓을 곳 밖·창 밖), 취소("Cancelled 이름"). 놓음은 놓을 곳이 알린다.
namespace rocks::ui::gallery {

GalleryDragOperation::EndedHandler MakeEndedReporter(SharedPtr<DragDropStatus> status) noexcept;

// "Dropped 이름 on 곳 (move|copy)"를 알린다.
void ReportDrop(DragDropStatus& status, StringView name, StringView target, bool copy) noexcept;

} // namespace rocks::ui::gallery
