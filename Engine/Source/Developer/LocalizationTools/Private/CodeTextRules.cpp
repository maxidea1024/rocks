#include "CodeTextRules.h"

#include <Localization/Loc.h>
#include <Localization/TextKey.h>
#include <Localization/TextPattern.h>

namespace rocks {

namespace {

bool CodeTextContainsNul(StringView value) noexcept {
    for (usize index = 0; index < value.ByteCount(); ++index) {
        if (value.Data()[index] == '\0') {
            return true;
        }
    }

    return false;
}

// 메시지를 쓰고 거짓(위반)을 돌려준다.
template <typename... Args>
Result<bool> CodeTextViolation(StringBuilderBase& message, StringView format,
                               const Args&... args) noexcept {
    if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
        return Result<bool>::Failure(formatted.Error());
    }

    return Result<bool>::Success(false);
}

} // namespace

Result<bool> CheckCodeTextSource(StringView source, StringBuilderBase& message) noexcept {
    message.Clear();
    if (source.IsEmpty()) {
        return CodeTextViolation(message, "the source text is empty");
    }

    if (CodeTextContainsNul(source)) {
        return CodeTextViolation(message, "the source text contains NUL");
    }

    if (source.ByteCount() > MaxTextLiteralBytes) {
        return CodeTextViolation(message, "the source text is longer than {} bytes",
                                 MaxTextLiteralBytes);
    }

    return Result<bool>::Success(true);
}

Result<bool> CheckCodeTextValues(const CodeTextValues& values, const CodeTextPartNames& names,
                                 CodeTextPart& part, StringBuilderBase& message) noexcept {
    message.Clear();
    part = CodeTextPart::Key;
    if (!IsValidTextKey(values.key)) {
        return CodeTextViolation(message,
                                 "the key is not a valid text key (segments of A-Z, a-z, 0-9 and _ "
                                 "joined by '.', at most {} bytes)",
                                 MaxTextKeyBytes);
    }

    part = CodeTextPart::Note;
    if (CodeTextContainsNul(values.note)) {
        return CodeTextViolation(message, "the {} contains NUL", names.note);
    }

    if (values.note.ByteCount() > MaxTextNoteBytes) {
        return CodeTextViolation(message, "the {} is longer than {} bytes", names.note,
                                 MaxTextNoteBytes);
    }

    part = CodeTextPart::Source;
    if (auto checked = CheckCodeTextSource(values.source, message); !checked || !checked.Value()) {
        return checked;
    }

    usize literalChars = 0;
    const TextPatternFailure failure = ValidateTextPattern(values.source, &literalChars);
    if (failure.Failed()) {
        return CodeTextViolation(message, "the source text has a format error: {} at byte {}",
                                 TextPatternErrorName(failure.error), failure.offset);
    }

    if (values.maxChars != 0 && literalChars > values.maxChars) {
        part = CodeTextPart::MaxChars;
        return CodeTextViolation(message, "the source text has {} characters, more than {} {}",
                                 literalChars, names.maxChars, values.maxChars);
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
