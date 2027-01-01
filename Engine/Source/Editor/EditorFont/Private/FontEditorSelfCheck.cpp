#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontEditorSelfCheck.h"

#include "CompositeFontEdits.h"
#include "CompositeFontView.h"
#include "EditorFontLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

// Docs/Design/Font 17.14절 10.
namespace rocks::editor {

namespace {

namespace font_editor_self_check_file {

constexpr StringView DistanceFieldField = "distanceField.enabled";

} // namespace font_editor_self_check_file

} // namespace

using namespace font_editor_self_check_file;

Result<AssetId> MakeFontEditorSample(Allocator& allocator, const ShellExtensions& extensions,
                                     StringView source,
                                     const AssetEditorSampleArgs& args) noexcept {
    EditorAssetSession* const session = extensions.AssetSession();
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorFont, "The font editor sample '{Path}' needs an open asset session",
                   args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    AssetOperationReport report(allocator);
    if (auto made = session->CreateAssetFrom(source, args.path, {}, report); !made) {
        Log::Error(LogEditorFont,
                   "The font editor sample '{Path}' could not be copied from '{Source}' ({Error}, "
                   "{Diagnostic})",
                   args.path, source, ErrorCodeName(made.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        return Result<AssetId>::Failure(made.Error());
    }

    return Result<AssetId>::Success(report.id);
}

Result<void> AddSelfCheckEntry(Allocator& allocator, const CompositeFontEditArgs& args) noexcept {
    CompositeFontView view(allocator);
    if (auto read = ReadCompositeFont(args.document->History(), args.font, view); !read) {
        return read;
    }

    const FontFamilyRef family{};
    const FontFamilyView* const before = view.Find(family);
    if (before == nullptr || before->entries.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const ObjectHandle face = before->entries[0].face;
    CompositeFontEdits edits(allocator, args);
    const auto added = edits.AddEntry(family);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    // 더한 entry의 이름은 편집이 정한다.
    if (auto read = ReadCompositeFont(args.document->History(), args.font, view); !read) {
        return read;
    }

    const FontFamilyView* const after = view.Find(family);
    if (after == nullptr || added.Value() >= after->entries.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return edits.SetEntryFace(
        {.family = family, .index = added.Value(), .seen = after->entries[added.Value()]}, face);
}

Result<void> EnableSelfCheckDistanceField(Allocator& allocator, const EditDocument& document,
                                          EditCommands& commands, ObjectHandle face) noexcept {
    const TransactionHistory& history = document.History();
    PropertyPathBuffer path;
    if (auto parsed =
            ParsePropertyPath(history.Registry(), history.Access(), face, DistanceFieldField, path);
        !parsed) {
        return parsed;
    }

    FieldValue enabled(allocator);
    enabled.kind = ValueKind::Bool;
    enabled.boolean = true;
    const ObjectHandle targets[] = {face};
    const CommandResult edited =
        commands.SetProperty({.document = document.Id(), .expectedRevision = document.Revision()},
                             targets, path.View(), enabled);
    if (edited.IsSuccess()) {
        return Result<void>::Success();
    }

    // 까닭만 있고 오류가 없는 거부도 있다.
    return Result<void>::Failure(edited.error != ErrorCode::None ? edited.error : ErrorCode::Busy);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
