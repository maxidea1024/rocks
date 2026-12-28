#include <Object/EditorDisplayText.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/MetadataTextId.h>
#include <Meta/EditorMetadata.h>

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

// 범주 경로의 조각 구분자다(EditorMetadata 1.2절 — "A|B").
constexpr char CategorySeparator = '|';

// C++ 한정 이름의 구분자다(enum 이름 "rocks::AdditiveType").
constexpr StringView QualifiedNameSeparator = "::";

StringView DisplayTextView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 한정 이름의 끝 조각이다("rocks::AdditiveType" → "AdditiveType", 한정이 없으면 그대로).
StringView UnqualifiedEnumName(StringView name) noexcept {
    const usize separator = QualifiedNameSeparator.ByteCount();
    for (usize end = name.ByteCount(); end >= separator; --end) {
        if (name.SliceBytes(end - separator, separator) == QualifiedNameSeparator) {
            return name.SliceBytes(end, name.ByteCount() - end);
        }
    }

    return name;
}

// declaring의 필드 표에 field가 있는지다(id로 찾는다 — 표는 id 순이 아닐 수 있어 선형).
bool DeclaresField(const TypeSchema& declaring, const FieldSchema& field) noexcept {
    for (const FieldSchema& candidate : declaring.fields) {
        if (candidate.id == field.id) {
            return true;
        }
    }

    return false;
}

bool DeclaresEditorButton(const TypeSchema& declaring, const EditorButtonMeta& button) noexcept {
    if (declaring.editor == nullptr) {
        return false;
    }

    for (const EditorButtonMeta& candidate : declaring.editor->buttons) {
        if (candidate.function == button.function) {
            return true;
        }
    }

    return false;
}

// 원문이 비면 빈 Text, 아니면 메타데이터 Text다(도움말이 없는 항목).
Result<Text> MetadataOrEmpty(TextId id, StringView source) noexcept {
    if (source.IsEmpty()) {
        return Result<Text>::Success(Text());
    }

    return Text::Metadata(id, source);
}

// 표시 이름 원문을 짓는 인라인 버퍼 크기다(DisplayName 한도 MaxDisplayNameBytes의 두 배 — 기본
// 표시 이름도 대부분 할당 없이 들어간다).
constexpr usize DisplayTextInlineBytes = 256;

// 인라인 버퍼를 넘는 원문이 잠깐 쓰는 allocator다. 정적 저장소에 만들고 소멸자를 부르지 않는다(정적
// 소멸 순서와 무관하게 쓸 수 있게 — 호출마다 다 돌려준다).
struct DisplayTextAllocatorStorage {
    DisplayTextAllocatorStorage() noexcept : allocator(InitializeAt<SystemAllocator>(bytes)) {
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator;
};

Allocator& DisplayTextOverflowAllocator() noexcept {
    static DisplayTextAllocatorStorage storage;
    return *storage.allocator;
}

// out(String 또는 StringBuilder)을 text로 바꾼다. 실패하면 out은 비어 있다.
template <typename Out>
Result<void> AssignDisplayText(StringView text, Out& out) noexcept {
    out.Clear();
    if (auto added = out.TryAppend(text); !added) {
        out.Clear();
        return added;
    }

    return Result<void>::Success();
}

// 이 값부터는 여러 byte UTF-8 글자의 조각이다.
constexpr uint8 NameAsciiLimit = 0x80;

// DefaultDisplayName의 본문이다(out은 String 또는 StringBuilder).
template <typename Out>
Result<void> BuildDefaultDisplayName(StringView toolName, Out& out) noexcept {
    out.Clear();
    // 끝 밑줄(Rocks private 멤버 접미 `id_`)은 낱말이 아니다(EditorMetadata 1.4절 개정 23 — UE
    // 이름에는 없어 UE는 다루지 않는다). 떼지 않으면 표시 이름이 공백으로 끝난다.
    while (!toolName.IsEmpty() && toolName.Data()[toolName.ByteCount() - 1] == '_') {
        toolName = toolName.SliceBytes(0, toolName.ByteCount() - 1);
    }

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
        // ASCII 밖의 글자는 대소문자·숫자가 아니라 그대로다. 이어진 byte를 통째로 붙인다(하나씩
        // 붙이면 잘못된 UTF-8로 거절된다).
        usize plain = index;
        while (plain < count && static_cast<uint8>(chars[plain]) >= NameAsciiLimit) {
            ++plain;
        }

        if (plain != index) {
            if (auto added = out.TryAppend(StringView(chars + index, plain - index)); !added) {
                out.Clear();
                return added;
            }

            wasSpace = false;
            wasOpenParen = false;
            wasNumber = false;
            wasMinusSign = false;
            index = plain - 1;
            continue;
        }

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

template <typename Out>
Result<void> BuildFieldDisplayName(const FieldSchema& field, Out& out) noexcept {
    if (field.displayName.Size() != 0) {
        return AssignDisplayText(DisplayTextView(field.displayName), out);
    }

    return BuildDefaultDisplayName(DisplayTextView(EffectiveToolName(field)), out);
}

template <typename Out>
Result<void> BuildTypeDisplayName(const TypeSchema& schema, Out& out) noexcept {
    if (schema.editor != nullptr && schema.editor->displayName.Size() != 0) {
        return AssignDisplayText(DisplayTextView(schema.editor->displayName), out);
    }

    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return BuildDefaultDisplayName(DisplayTextView(name), out);
}

template <typename Out>
Result<void> BuildEditorButtonDisplayName(const EditorButtonMeta& button, Out& out) noexcept {
    if (button.displayName.Size() != 0) {
        return AssignDisplayText(DisplayTextView(button.displayName), out);
    }

    return BuildDefaultDisplayName(DisplayTextView(button.name), out);
}

template <typename Out>
Result<void> BuildEnumDisplayName(const EnumSchema& schema, Out& out) noexcept {
    if (schema.editor != nullptr && schema.editor->displayName.Size() != 0) {
        return AssignDisplayText(DisplayTextView(schema.editor->displayName), out);
    }

    return BuildDefaultDisplayName(UnqualifiedEnumName(DisplayTextView(schema.name)), out);
}

template <typename Out>
Result<void> BuildEnumeratorDisplayName(const EnumSchema& schema, usize index, Out& out) noexcept {
    if (index >= schema.values.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const EnumeratorSchema& value = schema.values[index];
    if (value.displayName.Size() != 0) {
        return AssignDisplayText(DisplayTextView(value.displayName), out);
    }

    return BuildDefaultDisplayName(DisplayTextView(EffectiveToolName(value)), out);
}

// fill이 지은 원문으로 메타데이터 Text를 만든다. 원문은 인라인 버퍼에 짓는다(넘치면
// DisplayTextOverflowAllocator — Text::Metadata가 문구 allocator로 복사한 뒤 돌려준다).
template <typename Fill>
Result<Text> MetadataFromSource(TextId id, Fill&& fill) noexcept {
    StringBuilder<DisplayTextInlineBytes> source(DisplayTextOverflowAllocator());
    if (auto filled = fill(source); !filled) {
        return Result<Text>::Failure(filled.Error());
    }

    return Text::Metadata(id, source.View());
}

} // namespace

Result<void> DefaultDisplayName(StringView toolName, String& out) noexcept {
    return BuildDefaultDisplayName(toolName, out);
}

Result<void> FieldDisplayNameSource(const FieldSchema& field, String& out) noexcept {
    return BuildFieldDisplayName(field, out);
}

Result<void> TypeDisplayNameSource(const TypeSchema& schema, String& out) noexcept {
    return BuildTypeDisplayName(schema, out);
}

Result<void> EditorButtonDisplayNameSource(const EditorButtonMeta& button, String& out) noexcept {
    return BuildEditorButtonDisplayName(button, out);
}

Result<void> EnumDisplayNameSource(const EnumSchema& schema, String& out) noexcept {
    return BuildEnumDisplayName(schema, out);
}

Result<void> EnumeratorDisplayNameSource(const EnumSchema& schema, usize index,
                                         String& out) noexcept {
    return BuildEnumeratorDisplayName(schema, index, out);
}

StringView TypeHelpSource(const TypeSchema& schema) noexcept {
    return schema.editor != nullptr ? DisplayTextView(schema.editor->help) : StringView();
}

StringView FieldHelpSource(const FieldSchema& field) noexcept {
    return field.editor != nullptr ? DisplayTextView(field.editor->help) : StringView();
}

StringView EnumHelpSource(const EnumSchema& schema) noexcept {
    return schema.editor != nullptr ? DisplayTextView(schema.editor->help) : StringView();
}

StringView EnumeratorHelpSource(const EnumSchema& schema, usize index) noexcept {
    if (schema.editor == nullptr || index >= schema.editor->enumeratorHelp.Size()) {
        return StringView();
    }

    return DisplayTextView(schema.editor->enumeratorHelp[index]);
}

StringView FieldCategorySource(const FieldSchema& field) noexcept {
    return DisplayTextView(FieldCategory(field));
}

Result<Text> FieldDisplayName(const TypeSchema& declaring, const FieldSchema& field) noexcept {
    if (!DeclaresField(declaring, field)) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    return MetadataFromSource(
        MetadataTextId(declaring.id, field.id, MetadataTextKind::FieldDisplayName),
        [&field](auto& source) { return BuildFieldDisplayName(field, source); });
}

Result<Text> FieldHelp(const TypeSchema& declaring, const FieldSchema& field) noexcept {
    if (!DeclaresField(declaring, field)) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    return MetadataOrEmpty(MetadataTextId(declaring.id, field.id, MetadataTextKind::FieldHelp),
                           FieldHelpSource(field));
}

Result<Text> TypeDisplayName(const TypeSchema& schema) noexcept {
    return MetadataFromSource(
        MetadataTextId(schema.id, Guid{}, MetadataTextKind::TypeDisplayName),
        [&schema](auto& source) { return BuildTypeDisplayName(schema, source); });
}

Result<Text> TypeHelp(const TypeSchema& schema) noexcept {
    return MetadataOrEmpty(MetadataTextId(schema.id, Guid{}, MetadataTextKind::TypeHelp),
                           TypeHelpSource(schema));
}

Result<Text> EditorButtonDisplayName(const TypeSchema& declaring,
                                     const EditorButtonMeta& button) noexcept {
    if (!DeclaresEditorButton(declaring, button)) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    return MetadataFromSource(
        MetadataTextId(declaring.id, button.function, MetadataTextKind::FunctionDisplayName),
        [&button](auto& source) { return BuildEditorButtonDisplayName(button, source); });
}

Result<Text> EditorButtonHelp(const TypeSchema& declaring,
                              const EditorButtonMeta& button) noexcept {
    if (!DeclaresEditorButton(declaring, button)) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    return MetadataOrEmpty(
        MetadataTextId(declaring.id, button.function, MetadataTextKind::FunctionHelp),
        DisplayTextView(button.help));
}

Result<Text> EnumDisplayName(const EnumSchema& schema) noexcept {
    return MetadataFromSource(
        MetadataTextId(schema.id, Guid{}, MetadataTextKind::EnumDisplayName),
        [&schema](auto& source) { return BuildEnumDisplayName(schema, source); });
}

Result<Text> EnumHelp(const EnumSchema& schema) noexcept {
    return MetadataOrEmpty(MetadataTextId(schema.id, Guid{}, MetadataTextKind::EnumHelp),
                           EnumHelpSource(schema));
}

Result<Text> EnumeratorDisplayName(const EnumSchema& schema, usize index) noexcept {
    if (index >= schema.values.Size()) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    const Guid item = MetadataEnumeratorItem(schema.values[index].value);
    return MetadataFromSource(
        MetadataTextId(schema.id, item, MetadataTextKind::EnumeratorDisplayName),
        [&schema, index](auto& source) {
            return BuildEnumeratorDisplayName(schema, index, source);
        });
}

Result<Text> EnumeratorHelp(const EnumSchema& schema, usize index) noexcept {
    if (index >= schema.values.Size()) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    const Guid item = MetadataEnumeratorItem(schema.values[index].value);
    return MetadataOrEmpty(MetadataTextId(schema.id, item, MetadataTextKind::EnumeratorHelp),
                           EnumeratorHelpSource(schema, index));
}

Result<Text> CategoryText(StringView path) noexcept {
    // 경로는 비어 있지 않고 모든 조각이 비어 있지 않다. 원문은 끝 조각이다.
    if (path.IsEmpty()) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = path.ValidateUtf8(); !valid) {
        return Result<Text>::Failure(valid.Error());
    }

    usize segmentStart = 0;
    for (usize index = 0; index <= path.ByteCount(); ++index) {
        if (index != path.ByteCount() && path.Data()[index] != CategorySeparator) {
            continue;
        }

        if (index == segmentStart) {
            return Result<Text>::Failure(ErrorCode::InvalidArgument);
        }

        if (index != path.ByteCount()) {
            segmentStart = index + 1;
        }
    }

    return Text::Metadata(CategoryTextId(path),
                          path.SliceBytes(segmentStart, path.ByteCount() - segmentStart));
}

} // namespace rocks
