#include "UnicodeBlockTable.generated.h"

#include <Core/Text/UnicodeBlocks.h>

namespace rocks {

Span<const UnicodeBlock> UnicodeBlocks() noexcept {
    return detail::unicode::BlockTable;
}

const UnicodeBlock* FindUnicodeBlock(char32_t first, char32_t last) noexcept {
    const Span<const UnicodeBlock> blocks = UnicodeBlocks();
    usize low = 0;
    usize high = blocks.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (blocks[middle].first < first) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low == blocks.Size() || blocks[low].first != first || blocks[low].last != last) {
        return nullptr;
    }

    return &blocks[low];
}

} // namespace rocks
