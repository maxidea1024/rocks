#include "NoneName.h"

#include <Core/Text/Name.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace none_name_file {

namespace {

constexpr TextLiteral CannotBeUsedText =
    Loc("MeshEditor.NoneName", "\"{Name}\" cannot be used as a name.");

} // namespace

} // namespace none_name_file

using namespace none_name_file;

bool IsNoneName(StringView text) noexcept {
    return EqualsIgnoringAsciiCase(text, "None") || SplitNameText(text).base.IsEmpty();
}

Text NoneNameText(StringView text) noexcept {
    return CannotBeUsedText.Format({{"Name", Text::FromValue(text)}});
}

} // namespace rocks::editor
