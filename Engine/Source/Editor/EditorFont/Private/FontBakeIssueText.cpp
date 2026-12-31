#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontBakeIssueText.h"

#include <Core/Move.h>
#include <Font/PrebakedFontImportOptions.generated.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>

namespace rocks::editor {

namespace {

namespace font_bake_issue_text_file {

constexpr TextLiteral OutOfRangeText =
    Loc("FontEditor.Bake.OutOfRange", "{Option} must be between {Minimum} and {Maximum}.");
constexpr TextLiteral UnknownValueText =
    Loc("FontEditor.Bake.UnknownValue", "{Option} has an unknown value.");
constexpr TextLiteral ScaleTooLargeText =
    Loc("FontEditor.Bake.ScaleTooLarge",
        "{Option} is too large for this font height. The largest scale is {Maximum}.");
constexpr TextLiteral InvalidCharactersText =
    Loc("FontEditor.Bake.InvalidCharacters", "{Option} is not valid text.");
constexpr TextLiteral InvalidRangeText =
    Loc("FontEditor.Bake.InvalidRange",
        "Item {Index} of {Option} ends before it starts or is outside Unicode.");

// 옵션의 표시 이름이다. "padding.x"처럼 안의 값이면 바깥 필드의 이름이다.
Text OptionName(StringView option) noexcept {
    usize length = 0;
    while (length < option.ByteCount() && option.Data()[length] != '.') {
        ++length;
    }

    const StringView field = option.SliceBytes(0, length);
    const TypeSchema& schema = GeneratedType<PrebakedFontImportOptions>::Schema();
    for (const FieldSchema& candidate : schema.fields) {
        const Span<const char> name = EffectiveToolName(candidate);
        if (StringView(name.Data(), name.Size()) == field) {
            auto shown = FieldDisplayName(schema, candidate);
            return shown ? Move(shown.Value()) : Text::FromValue(option);
        }
    }

    return Text::FromValue(option);
}

} // namespace font_bake_issue_text_file

} // namespace

using namespace font_bake_issue_text_file;

Text FontBakeIssueText(const PrebakedFontOptionIssue& issue) noexcept {
    using Kind = PrebakedFontOptionIssue::Kind;
    switch (issue.kind) {
    case Kind::None:
        return Text();
    case Kind::OutOfRange:
        return Text::Format(OutOfRangeText, {{"Option", OptionName(issue.option)},
                                             {"Minimum", issue.minimum},
                                             {"Maximum", issue.maximum}});
    case Kind::UnknownCharacterSet:
        return Text::Format(UnknownValueText, {{"Option", OptionName(issue.option)}});
    case Kind::ScaleTooLarge:
        return Text::Format(ScaleTooLargeText,
                            {{"Option", OptionName(issue.option)}, {"Maximum", issue.maximum}});
    case Kind::InvalidCharacters:
        return Text::Format(InvalidCharactersText, {{"Option", OptionName(issue.option)}});
    case Kind::InvalidRange:
        return Text::Format(InvalidRangeText,
                            {{"Option", OptionName(issue.option)}, {"Index", issue.item}});
    }

    return Text();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
