#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PreviewFace.h"

#include "EditedFontFile.h"
#include "EntryFontFile.h"
#include "FontFaceIssueText.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Font/FontConversions.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Font/FontValidation.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

namespace preview_face_file {

constexpr TextLiteral NoFileText = Loc(
    "FontFaceEditor.Preview.NoFile", "This font face has no font file. Choose one with Reimport.");
constexpr TextLiteral UnreadableFileText =
    Loc("FontFaceEditor.Preview.UnreadableFile", "The font file could not be read ({Error}).");
constexpr TextLiteral UnreadableFaceText =
    Loc("FontFaceEditor.Preview.UnreadableFace", "The font face could not be read ({Error}).");

} // namespace preview_face_file

} // namespace

using namespace preview_face_file;

bool ReadPreviewFace(Allocator& allocator, EditorPackageSet& packages, EditedFontFiles& files,
                     ObjectHandle face, bool useLineOverrides, PreviewFace& out,
                     Text& problem) noexcept {
    const auto fail = [&problem](const TextLiteral& pattern, ErrorCode error) noexcept {
        problem = Text::Format(pattern, {{"Error", Text::FromValue(ErrorCodeName(error))}});
        return false;
    };
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    Array<FontFaceIssue> issues(allocator);
    if (auto checked = ValidateFontFace(registry, access, face, issues); !checked) {
        return fail(UnreadableFaceText, checked.Error());
    }

    if (!issues.IsEmpty()) {
        problem = Text(FontFaceIssueText(issues[0]));
        return false;
    }

    bool hasFile = false;
    {
        auto borrowed = registry.Resolve<FontFace>(access, face);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<FontFace*>::Failure(borrowed.Error());
        if (!value) {
            return fail(UnreadableFaceText, value.Error());
        }

        hasFile = !value.Value()->sourceData.IsEmpty();
        out.desc = MakeFontFaceDesc(*value.Value(), {}, 0, useLineOverrides);
    }

    if (!hasFile) {
        problem = Text(NoFileText);
        return false;
    }

    auto file = OpenFontFaceFile(packages, files, face);
    if (!file) {
        return fail(UnreadableFileText, file.Error());
    }

    out.file = Move(file.Value());
    out.desc.data = out.file->data;
    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
