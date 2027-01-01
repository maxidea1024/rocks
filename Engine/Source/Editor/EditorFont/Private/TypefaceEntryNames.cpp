#include "TypefaceEntryNames.h"

#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace typeface_entry_names_file {

constexpr StringView NoneName = "None";

} // namespace typeface_entry_names_file

} // namespace

using namespace typeface_entry_names_file;

Result<TypefaceNameProblem> CheckTypefaceEntryName(NamePool& names, const FontFamilyView& family,
                                                   usize entry, StringView text) noexcept {
    using Checked = Result<TypefaceNameProblem>;
    if (text.TrimAscii().IsEmpty() || EqualsIgnoringAsciiCase(text, NoneName)) {
        return Checked::Success(TypefaceNameProblem::Empty);
    }

    const auto name = names.TryIntern(text);
    if (!name) {
        return Checked::Failure(name.Error());
    }

    return Checked::Success(family.IndexOfName(name.Value(), entry) != family.entries.Size()
                                ? TypefaceNameProblem::Repeated
                                : TypefaceNameProblem::None);
}

Text TypefaceNameProblemText(TypefaceNameProblem problem) noexcept {
    switch (problem) {
    case TypefaceNameProblem::None:
        return Text();
    case TypefaceNameProblem::Empty:
        return Text(
            Loc("FontEditor.EntryName.Empty", "The font name cannot be empty or \"None\"."));
    case TypefaceNameProblem::Repeated:
        return Text(Loc("FontEditor.EntryName.Repeated",
                        "Another font of this font family already uses this name."));
    }

    return Text();
}

} // namespace rocks::editor
