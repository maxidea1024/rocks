#include <Graphics/PresentTimeline.h>

namespace rocks::graphics {

void PresentTimeline::Presented(uint32 number, uint64 inputTime) noexcept {
    entries_[number % Capacity] = {number, inputTime};
}

uint64 PresentTimeline::Displayed(uint32 number, uint64 displayTime) noexcept {
    Entry& entry = entries_[number % Capacity];
    if (entry.number != number || entry.inputTime == 0) {
        return 0;
    }

    const uint64 inputTime = entry.inputTime;
    entry = {};
    return displayTime > inputTime ? displayTime - inputTime : 0;
}

void PresentTimeline::Reset() noexcept {
    for (Entry& entry : entries_) {
        entry = {};
    }
}

} // namespace rocks::graphics
