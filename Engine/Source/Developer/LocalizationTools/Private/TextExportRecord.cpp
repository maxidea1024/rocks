#include "TextExportRecord.h"

#include "TextWaivers.h"

namespace rocks {

namespace {

// id에서 해시가 시작하는 자리다(날짜 뒤 구분자 하나).
constexpr usize ExportRecordIdHashAt = TextExportIdDateChars + 1;

} // namespace

bool IsTextExportId(StringView id) noexcept {
    if (id.ByteCount() != ExportRecordIdHashAt + TextAcceptanceHashChars ||
        id.Data()[TextExportIdDateChars] != TextExportIdSeparator) {
        return false;
    }

    for (usize index = 0; index < TextExportIdDateChars; ++index) {
        const char c = id.Data()[index];
        if (c < '0' || c > '9') {
            return false;
        }
    }

    TextAcceptance hash;
    return ParseTextAcceptance(id.SliceBytes(ExportRecordIdHashAt, TextAcceptanceHashChars), hash);
}

} // namespace rocks
