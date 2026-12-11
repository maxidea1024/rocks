#include <Object/EditorDisplayText.h>

namespace rocks {

namespace {

constexpr bool IsNameLower(char character) noexcept {
    return character >= 'a' && character <= 'z';
}

constexpr bool IsNameUpper(char character) noexcept {
    return character >= 'A' && character <= 'Z';
}

constexpr bool IsNameDigit(char character) noexcept {
    return character >= '0' && character <= '9';
}

constexpr char ToNameUpper(char character) noexcept {
    return IsNameLower(character) ? static_cast<char>(character - 'a' + 'A') : character;
}

constexpr char ToNameLower(char character) noexcept {
    return IsNameUpper(character) ? static_cast<char>(character - 'A' + 'a') : character;
}

// 낱말 첫 글자를 소문자로 두는 관사·전치사다(UE UnrealNames.cpp:2830-2847과 같은 순서).
constexpr StringView DisplayArticles[] = {"In", "As",  "To",  "Or",  "At",   "On",   "If",  "Be",
                                          "By", "The", "For", "And", "With", "When", "From"};

// text의 index 위치에서 관사가 시작하는지다(관사 뒤 글자가 있고 소문자가 아니어야 한다 —
// "Instance"의 "In"은 아니다).
bool StartsDisplayArticle(StringView text, usize index) noexcept {
    for (const StringView article : DisplayArticles) {
        const usize length = article.ByteCount();
        if (text.ByteCount() - index > length && !IsNameLower(text.Data()[index + length]) &&
            text.Data()[index + length] != '\0' &&
            StringView(text.Data() + index, length) == article) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> DefaultDisplayName(StringView toolName, String& out) noexcept {
    out.Clear();
    // UE 상태 변수와 같은 뜻이다(UnrealNames.cpp:2738-2742).
    bool inRun = false;
    bool wasSpace = false;
    bool wasOpenParen = false;
    bool wasNumber = false;
    bool wasMinusSign = false;
    const char* chars = toolName.Data();
    const usize count = toolName.ByteCount();
    for (usize index = 0; index < count; ++index) {
        char character = chars[index];
        const bool lower = IsNameLower(character);
        const bool upper = IsNameUpper(character);
        const bool digit = IsNameDigit(character);
        const bool underscore = character == '_';
        // 대문자·숫자이고 앞이 그렇지 않으면 낱말 경계다(음수·소수 표기는 나누지 않는다).
        if ((upper || (digit && !wasMinusSign)) && !inRun && !wasOpenParen && !wasNumber) {
            if (!wasSpace && out.ByteCount() > 0) {
                if (auto added = out.TryAppend(" "); !added) {
                    out.Clear();
                    return added;
                }

                wasSpace = true;
            }

            inRun = true;
        }

        if (lower) {
            inRun = false;
        }

        if (underscore) {
            character = ' ';
            inRun = true;
        }

        if (out.ByteCount() == 0) {
            character = ToNameUpper(character);
        } else if (!digit && (wasSpace || wasOpenParen)) {
            character = StartsDisplayArticle(toolName, index) ? ToNameLower(character)
                                                              : ToNameUpper(character);
        }

        wasSpace = character == ' ';
        wasOpenParen = character == '(';
        wasMinusSign = character == '-';
        const bool numericalPart = wasMinusSign || character == '.';
        wasNumber = digit || (wasNumber && numericalPart);
        if (auto added = out.TryAppend(StringView(&character, 1)); !added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> FieldDisplayName(const FieldSchema& field, String& out) noexcept {
    if (field.displayName.Size() != 0) {
        out.Clear();
        return out.TryAppend(StringView(field.displayName.Data(), field.displayName.Size()));
    }

    const Span<const char> name = EffectiveToolName(field);
    return DefaultDisplayName(StringView(name.Data(), name.Size()), out);
}

Result<void> TypeDisplayName(const TypeSchema& schema, String& out) noexcept {
    if (schema.editor != nullptr && schema.editor->displayName.Size() != 0) {
        return out.TryAssign(
            StringView(schema.editor->displayName.Data(), schema.editor->displayName.Size()));
    }

    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return DefaultDisplayName(StringView(name.Data(), name.Size()), out);
}

StringView TypeHelpText(const TypeSchema& schema) noexcept {
    return schema.editor != nullptr
               ? StringView(schema.editor->help.Data(), schema.editor->help.Size())
               : StringView();
}

StringView FieldHelpText(const FieldSchema& field) noexcept {
    return field.editor != nullptr
               ? StringView(field.editor->help.Data(), field.editor->help.Size())
               : StringView();
}

StringView FieldCategoryText(const FieldSchema& field) noexcept {
    const Span<const char> category = FieldCategory(field);
    return StringView(category.Data(), category.Size());
}

} // namespace rocks
