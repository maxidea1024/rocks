#include <Object/PropertyBagTypes.h>

// 매개변수 묶음 이름 규칙이다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.4절 — UE
// FInstancedPropertyBag::IsPropertyNameValid·SanitizePropertyName, PropertyBag.cpp:1379-1380·
// 3505-3538).
namespace rocks {

namespace {

// UE MinimalInvalidNameCharacters(이름 검사)다.
constexpr StringView BagMinimalInvalidCharacters("\"'/.:&!?~\\\n\r\t@#(){}[]<>=;^%$`");
// UE InvalidNameCharacters(이름 정리 — 위에 공백·`,`·`|`·`+`·`*`를 더했다)다.
constexpr StringView BagInvalidCharacters(" \"',/.:|&!?~\\\n\r\t@#(){}[]<>=;^%$`+*");
// 빈 이름을 정리한 결과다(UE SanitizePropertyName).
constexpr StringView BagDefaultPropertyName("Property");

bool BagContainsCharacter(StringView set, char value) noexcept {
    for (usize index = 0; index < set.ByteCount(); ++index) {
        if (set.Data()[index] == value) {
            return true;
        }
    }

    return false;
}

} // namespace

bool IsPropertyBagNameValid(StringView name, PropertyBagError* reason) noexcept {
    PropertyBagError found = PropertyBagError::None;
    if (name.IsEmpty()) {
        found = PropertyBagError::NameEmpty;
    } else {
        for (usize index = 0; index < name.ByteCount(); ++index) {
            if (BagContainsCharacter(BagMinimalInvalidCharacters, name.Data()[index])) {
                found = PropertyBagError::NameInvalidCharacters;
                break;
            }
        }
    }

    if (reason != nullptr) {
        *reason = found;
    }

    return found == PropertyBagError::None;
}

Result<void> SanitizePropertyBagName(StringView name, char replacement, String& out) noexcept {
    if (BagContainsCharacter(BagInvalidCharacters, replacement)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView source = name.IsEmpty() ? BagDefaultPropertyName : name;
    String clean(out.GetAllocator());
    if (auto reserved = clean.TryReserve(source.ByteCount()); !reserved) {
        return reserved;
    }

    // 금지 문자 사이의 구간을 한 번에 붙이고 금지 문자 자리에 replacement를 붙인다(예약했다).
    usize start = 0;
    for (usize index = 0; index <= source.ByteCount(); ++index) {
        const bool end = index == source.ByteCount();
        if (!end && !BagContainsCharacter(BagInvalidCharacters, source.Data()[index])) {
            continue;
        }

        static_cast<void>(clean.TryAppend(StringView(source.Data() + start, index - start)));
        if (!end) {
            static_cast<void>(clean.TryAppend(StringView(&replacement, 1)));
        }

        start = index + 1;
    }

    out.Swap(clean);
    return Result<void>::Success();
}

} // namespace rocks
