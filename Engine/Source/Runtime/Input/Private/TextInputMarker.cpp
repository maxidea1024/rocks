#include <Input/TextInputMarker.h>

namespace rocks::input {

bool IsTextInputRecordAtOrBefore(uint32 a, uint32 b) noexcept {
    return static_cast<int32>(a - b) <= 0;
}

Optional<uint32> NewestTextInputRecord(Span<const InputEvent> events) noexcept {
    Optional<uint32> newest;
    for (const InputEvent& event : events) {
        if (event.type == InputEventType::TextInputMethod &&
            (!newest || IsTextInputRecordAtOrBefore(*newest, event.textInputRecord))) {
            newest = event.textInputRecord;
        }
    }

    return newest;
}

} // namespace rocks::input
