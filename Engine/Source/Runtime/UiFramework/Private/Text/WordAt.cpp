#include <UiFramework/Text/WordAt.h>

namespace rocks::ui {

bool FindWordAt(StringView text, Span<const usize> breaks, usize offset, usize& begin,
                usize& end) noexcept {
    const usize length = text.ByteCount();
    if (breaks.IsEmpty() || offset > length) {
        return false;
    }

    // 끝(글자 오른쪽 빈 곳)이면 마지막 구간에서 거꾸로 찾는다(UE "끝이면 끝").
    usize index = 0;
    if (offset >= length) {
        index = breaks.Size() - 1;
    } else {
        while (index < breaks.Size() && breaks[index] <= offset) {
            ++index;
        }
    }

    if (index >= breaks.Size()) {
        index = breaks.Size() - 1;
    }

    for (;;) {
        const usize segmentEnd = breaks[index];
        const usize segmentBegin = index == 0 ? 0 : breaks[index - 1];
        bool letter = false;
        for (usize i = segmentBegin; i < segmentEnd && i < length; ++i) {
            const char c = text.Data()[i];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                letter = true;
                break;
            }
        }

        if (letter) {
            begin = segmentBegin;
            end = segmentEnd;
            return true;
        }

        if (index == 0) {
            return false;
        }

        --index;
    }
}

} // namespace rocks::ui
