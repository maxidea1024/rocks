#include "FontFileCheck.h"
#include "FontToolsLog.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks::font_import {

Result<void> ReadFontFaces(const AssetImportSource& source, text::FontFileInspector inspector,
                           Array<text::FontFaceInfo>& faces, text::FontFileKind& kind,
                           FontFileProblem& problem) noexcept {
    problem = {};
    if (inspector == nullptr) {
        Log::Error(LogFontTools,
                   "Font files cannot be imported because this program did not set the function "
                   "that opens font faces (FontFaceImporter::SetInspector)");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto file = text::ReadFontFileInfo(source.bytes);
    if (!file) {
        const bool unsupported = file.Error() == ErrorCode::Unsupported;
        Log::Error(LogFontTools, "'{Path}' cannot be imported: {Reason}", source.path,
                   unsupported ? "it is not a TrueType or OpenType font file"
                               : "the font file is truncated or corrupt");
        problem.code = unsupported ? AssetDiagnosticCode::UnsupportedSourceFormat
                                   : AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(file.Error());
    }

    if (auto inspected = inspector(faces.GetAllocator(), source.bytes, faces); !inspected) {
        if (inspected.Error() == ErrorCode::CorruptData) {
            Log::Error(LogFontTools, "'{Path}' cannot be imported: sub-face {Index} cannot be used",
                       source.path, faces.Size());
            problem = {AssetDiagnosticCode::InvalidSource, faces.Size()};
        }

        return inspected;
    }

    if (faces.Size() != file.Value().faceCount) {
        Log::Error(LogFontTools,
                   "'{Path}' cannot be imported: it declares {Declared} sub-faces but {Opened} "
                   "can be opened",
                   source.path, file.Value().faceCount, faces.Size());
        problem = {AssetDiagnosticCode::InvalidSource, faces.Size()};
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    kind = file.Value().kind;
    return Result<void>::Success();
}

} // namespace rocks::font_import
