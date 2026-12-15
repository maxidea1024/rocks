#include "TextSourceStates.h"

#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks {

namespace {

constexpr StringView SourceStateNames[] = {
    "translated", "reviewed", "needs-review", "stale", "unaccepted", "new", "rejected",
};

static_assert(sizeof(SourceStateNames) / sizeof(SourceStateNames[0]) == TextSourceStateCount,
              "every text source state has a name");

// 키의 segment 구분자다(TextKeyArea).
constexpr char SourceAreaSeparator = '.';

// 원문마다 그 키의 언어 항목에서 모은 표지(비트)다.
constexpr uint8 SourceMarkRejected = 1u << 0;
constexpr uint8 SourceMarkHasText = 1u << 1;
constexpr uint8 SourceMarkUnaccepted = 1u << 2;
constexpr uint8 SourceMarkStale = 1u << 3;
constexpr uint8 SourceMarkReviewed = 1u << 4;
constexpr uint8 SourceMarkNeedsReview = 1u << 5;

// 언어 항목 하나가 원문에 주는 표지다(원문이 있는 항목만 부른다).
uint8 SourceEntryMarks(const TextEntryInspection& entry) noexcept {
    if (entry.findingErrors != 0) {
        return SourceMarkRejected;
    }

    switch (entry.status) {
    case TextEntryStatus::Rejected:
    case TextEntryStatus::Duplicate:
        return SourceMarkRejected;
    case TextEntryStatus::UnknownKey:
    case TextEntryStatus::SourceRejected:
        platform::Fatal("A translation entry with a source has status UnknownKey or "
                        "SourceRejected");
    case TextEntryStatus::NoText:
        return 0;
    case TextEntryStatus::Unaccepted:
        return static_cast<uint8>(SourceMarkHasText | SourceMarkUnaccepted);
    case TextEntryStatus::Stale:
        return static_cast<uint8>(SourceMarkHasText | SourceMarkStale);
    case TextEntryStatus::Current:
        if (entry.state == TextCatalogStateReviewed) {
            return static_cast<uint8>(SourceMarkHasText | SourceMarkReviewed);
        }

        if (entry.state == TextCatalogStateNeedsReview) {
            return static_cast<uint8>(SourceMarkHasText | SourceMarkNeedsReview);
        }

        return SourceMarkHasText;
    }

    platform::Fatal("A translation entry has a status outside TextEntryStatus");
}

TextSourceState SourceClassify(uint8 marks) noexcept {
    if ((marks & SourceMarkRejected) != 0) {
        return TextSourceState::Rejected;
    }

    if ((marks & SourceMarkHasText) == 0) {
        return TextSourceState::New;
    }

    if ((marks & SourceMarkUnaccepted) != 0) {
        return TextSourceState::Unaccepted;
    }

    if ((marks & SourceMarkStale) != 0) {
        return TextSourceState::Stale;
    }

    if ((marks & SourceMarkReviewed) != 0) {
        return TextSourceState::Reviewed;
    }

    return (marks & SourceMarkNeedsReview) != 0 ? TextSourceState::NeedsReview
                                                : TextSourceState::Translated;
}

} // namespace

StringView TextSourceStateName(TextSourceState state) noexcept {
    const usize index = static_cast<usize>(state);
    if (index >= TextSourceStateCount) {
        platform::Fatal("A text source state is outside TextSourceState");
    }

    return SourceStateNames[index];
}

bool TryParseTextSourceState(StringView name, TextSourceState& out) noexcept {
    for (usize index = 0; index < TextSourceStateCount; ++index) {
        if (SourceStateNames[index] == name) {
            out = static_cast<TextSourceState>(index);
            return true;
        }
    }

    return false;
}

StringView TextKeyArea(StringView key) noexcept {
    for (usize index = 0; index < key.ByteCount(); ++index) {
        if (key.Data()[index] == SourceAreaSeparator) {
            return key.SliceBytes(0, index);
        }
    }

    return key;
}

Result<void> ClassifyTextSources(const TextCatalogInspection& inspection,
                                 Array<TextSourceState>& states,
                                 Array<usize>& textEntries) noexcept {
    const usize count = inspection.sources.Size();
    Array<uint8> marks(states.GetAllocator());
    if (auto resized = marks.TryResize(count); !resized) {
        return resized;
    }

    states.Clear();
    textEntries.Clear();
    if (auto reserved = states.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto resized = textEntries.TryResize(count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        marks[index] = 0;
        textEntries[index] = IndexNone;
    }

    for (usize index = 0; index < inspection.entries.Size(); ++index) {
        const TextEntryInspection& entry = inspection.entries[index];
        if (entry.source == IndexNone) {
            continue;
        }

        marks[entry.source] = static_cast<uint8>(marks[entry.source] | SourceEntryMarks(entry));
        if (entry.hasText && textEntries[entry.source] == IndexNone) {
            textEntries[entry.source] = index;
        }
    }

    for (usize index = 0; index < count; ++index) {
        (void)states.TryPushBack(SourceClassify(marks[index]));
    }

    return Result<void>::Success();
}

} // namespace rocks
