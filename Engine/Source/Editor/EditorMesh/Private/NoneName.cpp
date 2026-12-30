#include "NoneName.h"

#include <Core/Text/Name.h>
#include <Localization/Loc.h>
#include <Object/NameField.h>

namespace rocks::editor {

namespace none_name_file {

namespace {

constexpr TextLiteral CannotBeUsedText =
    Loc("MeshEditor.NoneName", "\"{Name}\" cannot be used as a name.");
constexpr TextLiteral UnstorableText = Loc(
    "MeshEditor.UnstorableName", "The name is too long or has characters that cannot be saved.");

} // namespace

} // namespace none_name_file

using namespace none_name_file;

bool IsNoneName(StringView text) noexcept {
    return EqualsIgnoringAsciiCase(text, "None") || SplitNameText(text).base.IsEmpty();
}

Text NoneNameText(StringView text) noexcept {
    return CannotBeUsedText.Format({{"Name", Text::FromValue(text)}});
}

bool IsStorableName(Allocator& allocator, StringView text) noexcept {
    return ValidateNameFieldText(text, allocator).IsOk();
}

Text UnstorableNameText() noexcept {
    return Text(UnstorableText);
}

} // namespace rocks::editor
