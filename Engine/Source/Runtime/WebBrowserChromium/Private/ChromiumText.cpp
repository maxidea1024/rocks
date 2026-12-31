#include "ChromiumText.h"

namespace rocks::web {

Result<void> ReadChromiumText(const ChromiumFunctions& functions, const cef_string_t* text,
                              String& out) noexcept {
    if (text == nullptr || text->str == nullptr || text->length == 0) {
        return out.TryAssign({});
    }

    cef_string_utf8_t converted{};
    (void)functions.utf16ToUtf8(text->str, text->length, &converted);
    auto copied = converted.str != nullptr
                      ? out.TryAssign(StringView(converted.str, converted.length))
                      : Result<void>::Failure(ErrorCode::OutOfMemory);
    functions.utf8Clear(&converted);
    return copied;
}

void FreeChromiumText(const ChromiumFunctions& functions, cef_string_userfree_t text) noexcept {
    if (text != nullptr) {
        functions.userFree(text);
    }
}

} // namespace rocks::web
