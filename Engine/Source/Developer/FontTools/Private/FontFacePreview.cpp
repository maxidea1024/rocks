#include "FontFileCheck.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Font/FontFaceImportOptions.h>
#include <FontTools/FontFaceImporter.h>
#include <Localization/Loc.h>

// 글꼴 임포터의 임포트 창 내용이다(Docs/Design/Font 14.6절 1).
namespace rocks {

namespace {

constexpr TextLiteral FontImportTitle = Loc("FontImport.Title", "Font Face Import Options");
constexpr TextLiteral FontImportHeading = Loc("FontImport.Heading", "Import font file");
constexpr TextLiteral FontImportApplyToAll =
    Loc("FontImport.ApplyToAll", "Apply to All Font Files");
constexpr TextLiteral FontImportGroup = Loc("FontImport.Group", "Font Asset");
constexpr TextLiteral CreateFontLabel = Loc("FontImport.CreateFont", "Create Font Asset");
constexpr TextLiteral CreateFontNote =
    Loc("FontImport.CreateFontNote",
        "Only new font faces get a Font asset. Overwriting keeps existing Font assets.");
constexpr TextLiteral EntryPerFaceLabel =
    Loc("FontImport.EntryPerFace", "One Typeface Entry per Face");
constexpr TextLiteral ChoiceYes = Loc("FontImport.Yes", "Yes");
constexpr TextLiteral ChoiceNo = Loc("FontImport.No", "No");
constexpr TextLiteral ChoiceIfMissing = Loc("FontImport.IfMissing", "Only If Missing");
constexpr TextLiteral FaceTableTitle = Loc("FontImport.Faces", "Faces in the File");
constexpr TextLiteral FaceIndexColumn = Loc("FontImport.FaceIndex", "Index");
constexpr TextLiteral FaceFamilyColumn = Loc("FontImport.FaceFamily", "Family");
constexpr TextLiteral FaceStyleColumn = Loc("FontImport.FaceStyle", "Style");
constexpr TextLiteral NamelessFace = Invariant("-");

constexpr usize FaceNumberBytes = 16;

// 후보 하나다. value는 옵션 대입의 값이다.
struct FontImportChoice {
    StringView value;
    TextLiteral label;
};

struct CreateFontChoice {
    FontCreateMode mode;
    FontImportChoice shown;
};

constexpr CreateFontChoice CreateFontChoices[] = {
    {FontCreateMode::Yes, {"Yes", ChoiceYes}},
    {FontCreateMode::No, {"No", ChoiceNo}},
    {FontCreateMode::IfMissing, {"IfMissing", ChoiceIfMissing}}};
// 번호가 옵션의 값(거짓·참)이다.
constexpr FontImportChoice EntryPerFaceChoices[] = {{"false", ChoiceNo}, {"true", ChoiceYes}};

Result<void> AddFontChoice(AssetImportChoiceList& list, const FontImportChoice& shown) noexcept {
    AssetImportChoice choice(list.choices.GetAllocator());
    if (auto assigned = choice.value.TryAssign(shown.value); !assigned) {
        return assigned;
    }

    choice.label = shown.label;
    return list.choices.TryPushBack(Move(choice));
}

// "Create Font Asset" 칸과 그 후보다.
Result<void> AddCreateFontRow(FontCreateMode initial, AssetImportOptionPreview& out) noexcept {
    AssetImportChoiceList list(out.rows.GetAllocator());
    usize chosen = 0;
    for (const CreateFontChoice& choice : CreateFontChoices) {
        if (choice.mode == initial) {
            chosen = list.choices.Size();
        }

        if (auto added = AddFontChoice(list, choice.shown); !added) {
            return added;
        }
    }

    const usize listIndex = out.choiceLists.Size();
    if (auto added = out.choiceLists.TryPushBack(Move(list)); !added) {
        return added;
    }

    if (auto added = out.AddRow("createFont", CreateFontLabel, listIndex, chosen, false); !added) {
        return added;
    }

    // 이름이 겹치는지는 창 뒤에 묻는다. Overwrite는 재임포트라 Font를 만들지 않는다.
    out.rows[out.rows.Size() - 1].note = CreateFontNote;
    return Result<void>::Success();
}

Result<void> AddEntryPerFaceRow(bool initial, AssetImportOptionPreview& out) noexcept {
    AssetImportChoiceList list(out.rows.GetAllocator());
    for (const FontImportChoice& choice : EntryPerFaceChoices) {
        if (auto added = AddFontChoice(list, choice); !added) {
            return added;
        }
    }

    const usize listIndex = out.choiceLists.Size();
    if (auto added = out.choiceLists.TryPushBack(Move(list)); !added) {
        return added;
    }

    return out.AddRow("entryPerSubFace", EntryPerFaceLabel, listIndex, initial ? 1 : 0, false);
}

Result<void> AddFaceTable(Span<const text::FontFaceInfo> faces,
                          AssetImportSourceTable& table) noexcept {
    table.title = FaceTableTitle;
    for (const TextLiteral& column : {FaceIndexColumn, FaceFamilyColumn, FaceStyleColumn}) {
        if (auto added = table.columns.TryPushBack(Text(column)); !added) {
            return added;
        }
    }

    if (auto reserved = table.cells.TryReserve(faces.Size() * table.columns.Size()); !reserved) {
        return reserved;
    }

    const Text nameless = NamelessFace;
    for (usize index = 0; index < faces.Size(); ++index) {
        StringBuilder<FaceNumberBytes> number(table.cells.GetAllocator());
        if (auto built = number.TryAppendFormat("{}.", index); !built) {
            return built;
        }

        (void)table.cells.TryPushBack(Text::FromValue(number.View()));
        (void)table.cells.TryPushBack(ImportSourceText(faces[index].family.View(), nameless));
        (void)table.cells.TryPushBack(ImportSourceText(faces[index].style.View(), nameless));
    }

    return Result<void>::Success();
}

} // namespace

Text FontFaceImporter::OptionsHeading() const noexcept {
    return FontImportHeading;
}

Result<void> FontFaceImporter::PreviewOptions(const AssetImportSource& source,
                                              AssetImportOptionPreview& out) noexcept {
    Array<text::FontFaceInfo> faces(out.rows.GetAllocator());
    text::FontFileKind kind{};
    font_import::FontFileProblem problem;
    if (auto read = font_import::ReadFontFaces(source, inspector_, faces, kind, problem); !read) {
        return read;
    }

    // 처음 값은 옵션 없이 가져올 때와 같다.
    const FontFaceImportOptions initial;
    out.title = FontImportTitle;
    out.applyToAllLabel = FontImportApplyToAll;
    if (auto added = AddCreateFontRow(initial.createFont, out); !added) {
        return added;
    }

    // 하위 face가 하나면 고를 것이 없다.
    if (faces.Size() > 1) {
        if (auto added = AddEntryPerFaceRow(initial.entryPerSubFace, out); !added) {
            return added;
        }
    }

    AssetImportOptionGroup group;
    group.title = FontImportGroup;
    group.rowCount = out.rows.Size();
    if (auto added = out.groups.TryPushBack(Move(group)); !added) {
        return added;
    }

    return AddFaceTable(faces.View(), out.table);
}

} // namespace rocks
