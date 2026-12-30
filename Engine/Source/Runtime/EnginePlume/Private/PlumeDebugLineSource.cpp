#include "PlumeDebugLineSource.h"

#include <Core/Containers/Span.h>
#include <World/Debug/LineBatchSubsystem.h>

// World 하나의 Plume 디버그 선 공급자다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.8절 — PUD336).
namespace rocks {

PlumeDebugLineSource::PlumeDebugLineSource(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> PlumeDebugLineSource::Register(LineBatchSubsystem& lineBatch,
                                            const Array<BatchedLine>& lines) noexcept {
    for (const Array<BatchedLine>* entry : entries_) {
        if (entry == &lines) {
            return Result<void>::Success();
        }
    }

    // 자리를 먼저 잡는다: 붙인 뒤 넣기가 실패하면 떼야 하므로, 실패할 수 있는 일을 붙이기 앞에
    // 둔다.
    if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
        return reserved;
    }

    if (attached_ == nullptr) {
        if (auto added = lineBatch.AddSource(*this); !added) {
            return added;
        }

        attached_ = &lineBatch;
    }

    // 용량을 잡았으므로 실패하지 않는다.
    (void)entries_.TryPushBack(&lines);
    return Result<void>::Success();
}

void PlumeDebugLineSource::Unregister(const Array<BatchedLine>& lines) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index] == &lines) {
            (void)entries_.TryRemoveAt(index); // index는 범위 안이다
            return;
        }
    }
}

void PlumeDebugLineSource::Detach(LineBatchSubsystem* lineBatch) noexcept {
    if (attached_ != nullptr && lineBatch == attached_) {
        (void)attached_->RemoveSource(*this); // 붙인 공급자이고 정리는 packet 밖이다
    }

    attached_ = nullptr;
}

void PlumeDebugLineSource::DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept {
    (void)view;
    for (const Array<BatchedLine>* entry : entries_) {
        out.DrawLines(entry->View());
    }
}

} // namespace rocks
