#include "WorkerPreviewLink.h"

#include <IgnisCore/Preview/BakePriority.h>
#include <Progress/CommandProgress.h>

namespace rocks::ignis {

void WorkerPreviewLink::HandleCommand(void* context, StringView name, StringView data) noexcept {
    auto& self = *static_cast<WorkerPreviewLink*>(context);
    Array<uint32> allocations(self.allocator_);
    if (name != BakePriorityCommandName || !ParseBakePriority(data, allocations)) {
        return;
    }

    platform::LockGuard lock(self.gate_);
    self.priority_ = static_cast<Array<uint32>&&>(allocations);
    self.hasPriority_ = true;
}

void WorkerPreviewLink::Notify(const BakePreviewEvent& event) noexcept {
    // 알리지 못한 파일은 부모가 읽지 못할 뿐이고 worker가 끝난 뒤 지워진다.
    if (auto text = FormatBakePreviewEvent(event, allocator_); text && progress_ != nullptr) {
        (void)progress_->SendExtension(BakePreviewEventName, text.Value().View());
    }
}

bool WorkerPreviewLink::TakePriority(Array<uint32>& allocations) noexcept {
    platform::LockGuard lock(gate_);
    if (!hasPriority_) {
        return false;
    }

    allocations.Clear();
    if (!allocations.TryAppend(priority_.View())) {
        return false;
    }

    hasPriority_ = false;
    return true;
}

} // namespace rocks::ignis
