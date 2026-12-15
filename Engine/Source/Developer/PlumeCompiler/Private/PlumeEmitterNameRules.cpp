#include "PlumeEmitterNameRules.h"

#include "PlumeTranslatorNames.h"

namespace rocks::plume_compiler_detail {

bool PlumeValidEmitterName(StringView name) noexcept {
    if (name.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char c = name.Data()[index];
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        const bool digit = c >= '0' && c <= '9';
        if (!letter && (index == 0 || !digit)) {
            return false;
        }
    }

    for (const StringView reserved : TranslatorReservedNamespaces) {
        if (EqualsIgnoringAsciiCase(name, reserved)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::plume_compiler_detail
