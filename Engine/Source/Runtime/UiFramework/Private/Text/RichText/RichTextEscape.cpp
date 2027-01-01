#include <UiFramework/Text/RichText/RichTextEscape.h>

namespace rocks::ui {

Result<void> AppendRichTextEscaped(StringBuilderBase& out, StringView text) noexcept {
    usize copied = 0;
    for (usize i = 0; i < text.ByteCount(); ++i) {
        StringView replacement;
        switch (text.Data()[i]) {
        case '&':
            replacement = "&amp;";
            break;
        case '<':
            replacement = "&lt;";
            break;
        case '>':
            replacement = "&gt;";
            break;
        case '"':
            replacement = "&quot;";
            break;
        default:
            continue;
        }

        auto appended = out.TryAppend(text.SliceBytes(copied, i - copied));
        if (appended) {
            appended = out.TryAppend(replacement);
        }

        if (!appended) {
            return appended;
        }

        copied = i + 1;
    }

    return out.TryAppend(text.SliceBytes(copied, text.ByteCount() - copied));
}

} // namespace rocks::ui
