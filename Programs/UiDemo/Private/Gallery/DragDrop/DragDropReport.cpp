#include "DragDropReport.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::ui::gallery {

GalleryDragOperation::EndedHandler MakeEndedReporter(SharedPtr<DragDropStatus> status) noexcept {
    return GalleryDragOperation::EndedHandler::CreateLambda(
        [status = Move(status)](DragEndReason reason, StringView name) noexcept {
            if (!status || reason == DragEndReason::Dropped) {
                return;
            }

            StringBuilder<> text(status->Memory());
            const StringView lead =
                reason == DragEndReason::Cancelled ? StringView("Cancelled ") : "Not handled: ";
            if (text.TryAppend(lead) && text.TryAppend(name)) {
                status->Report(text.View());
            }
        });
}

void ReportDrop(DragDropStatus& status, StringView name, StringView target, bool copy) noexcept {
    StringBuilder<> text(status.Memory());
    if (text.TryAppend("Dropped ") && text.TryAppend(name) && text.TryAppend(" on ") &&
        text.TryAppend(target) && text.TryAppend(copy ? " (copy)" : " (move)")) {
        status.Report(text.View());
    }
}

} // namespace rocks::ui::gallery
