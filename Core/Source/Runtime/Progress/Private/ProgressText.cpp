#include "ProgressText.h"

#include "ProgressInternal.h"

#include <Core/Guid.h>
#include <Core/Move.h>

namespace rocks::detail {

namespace {

// 쉼표를 넣는 자리 간격이다.
constexpr uint32 ProgressDigitGroup = 3;
// uint64 10진 최대 자릿수다.
constexpr uint32 ProgressMaxDecimalDigits = 20;

} // namespace

bool ProgressSourceInto(const Text& text, String& out) noexcept {
    out.Clear();
    if (!text.IsValid()) {
        return true;
    }

    auto resolved = ProgressSourceText(text);
    if (!resolved) {
        return false;
    }

    // out의 allocator를 유지한다(해석 결과는 문구 allocator의 String이다).
    return out.TryAssign(resolved.Value().value.View()).IsOk();
}

void ProgressPersistentId(const Text& text, StringBuilderBase& id, uint64& revision) noexcept {
    revision = 0;
    if (!text.IsValid()) {
        return;
    }

    TextPersistentView view;
    // 번역 자리(TextId)가 있는 형태다: 에셋 문구(Localized)와 코드 문구(CodeLiteral — 키에서 파생한
    // id).
    if (!text.TryGetPersistentForm(view) || (view.form != TextPersistentForm::Localized &&
                                             view.form != TextPersistentForm::CodeLiteral)) {
        return;
    }

    if (id.TryAppendFormat("{}", view.id)) {
        revision = view.sourceRevision;
    }
}

bool IsProgressExtensionName(StringView name) noexcept {
    if (name.IsEmpty() || name.ByteCount() > MaxProgressExtensionNameBytes) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char c = name.Data()[index];
        const bool isLetter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool isDigit = c >= '0' && c <= '9';
        if (!isLetter && !isDigit && c != '.' && c != '_' && c != '-') {
            return false;
        }
    }

    return true;
}

void ProgressAppendGrouped(StringBuilderBase& out, uint64 value) noexcept {
    char digits[ProgressMaxDecimalDigits];
    uint32 count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);

    for (uint32 index = count; index != 0; --index) {
        const char digit[] = {digits[index - 1]};
        (void)out.TryAppend(StringView(digit, 1));
        if (index != 1 && (index - 1) % ProgressDigitGroup == 0) {
            (void)out.TryAppend(",");
        }
    }
}

} // namespace rocks::detail
