#include "CharacterBlockChoices.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

CharacterBlockChoices::CharacterBlockChoices(Allocator& allocator) noexcept
    : blocks_(allocator), names_(allocator) {
}

Result<void> CharacterBlockChoices::Build() noexcept {
    blocks_.Clear();
    names_.Clear();
    const Span<const UnicodeBlock> all = UnicodeBlocks();
    Result<void> reserved = blocks_.TryReserve(all.Size());
    if (reserved) {
        reserved = names_.TryReserve(all.Size());
    }

    if (!reserved) {
        return reserved;
    }

    // 자리는 위에서 잡았다.
    for (const UnicodeBlock& block : all) {
        (void)blocks_.TryPushBack(&block);
    }

    blocks_.Sort([](const UnicodeBlock* left, const UnicodeBlock* right) noexcept {
        return StringView::CompareBytes(left->name, right->name) < 0;
    });
    for (const UnicodeBlock* block : blocks_) {
        (void)names_.TryPushBack(block->name);
    }

    return Result<void>::Success();
}

FontCodePointRange CharacterBlockChoices::RangeAt(usize index) const noexcept {
    const UnicodeBlock& block = *blocks_[index];
    return {static_cast<uint32>(block.first), static_cast<uint32>(block.last)};
}

int32 CharacterBlockChoices::IndexOf(const FontCodePointRange& range) const noexcept {
    for (usize index = 0; index < blocks_.Size(); ++index) {
        if (RangeAt(index) == range) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

Result<void> WriteCharacterRangeToolTip(StringView block, const FontCodePointRange& range,
                                        String& out) noexcept {
    StringBuilder<96> text(out.GetAllocator());
    const auto written =
        block.IsEmpty()
            ? text.TryAppendFormat("0x{:04x} - 0x{:04x}", range.first, range.last)
            : text.TryAppendFormat("{} (0x{:04x} - 0x{:04x})", block, range.first, range.last);
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    return out.TryAssign(text.View());
}

} // namespace rocks::editor
