#include <EditorFramework/Import/ImportReport.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral LockedReasonText =
    Loc("Import.Failure.Locked", "another process has locked the project");
constexpr TextLiteral FailedReasonText = Loc("Import.Failure.Failed", "{Error}");
constexpr TextLiteral FailedDiagnosticReasonText =
    Loc("Import.Failure.FailedDiagnostic", "{Error}: {Diagnostic}");
constexpr TextLiteral EditOpenReasonText =
    Loc("Import.Failure.EditOpen", "another edit is still in progress");
constexpr TextLiteral FontNotPrebakedReasonText =
    Loc("Import.Failure.FontNotPrebaked",
        "this font is On Demand; change its Font Type to Prebaked to bake it again");
constexpr TextLiteral WarningsText =
    Loc("Import.Succeeded.Warnings",
        "{Count, plural, one {# warning. See the log.} other {# warnings. See the log.}}");

} // namespace

Text ImportLockedReasonText() noexcept {
    return LockedReasonText;
}

Text ImportFailureReasonText(ErrorCode error, AssetDiagnosticCode diagnostic) noexcept {
    if (diagnostic == AssetDiagnosticCode::None) {
        return Text::Format(FailedReasonText, {{"Error", Text::FromValue(ErrorCodeName(error))}});
    }

    // 사용자가 스스로 풀 수 있는 까닭은 할 일을 알린다.
    if (diagnostic == AssetDiagnosticCode::FontNotPrebaked) {
        return FontNotPrebakedReasonText;
    }

    return Text::Format(FailedDiagnosticReasonText,
                        {{"Error", Text::FromValue(ErrorCodeName(error))},
                         {"Diagnostic", Text::FromValue(AssetDiagnosticName(diagnostic))}});
}

Text ImportEditOpenReasonText() noexcept {
    return EditOpenReasonText;
}

Text ImportWarningsText(usize warnings) noexcept {
    return Text::Format(WarningsText, {{"Count", static_cast<uint64>(warnings)}});
}

usize LogImportWarnings(StringView source, Span<const EditorWarning> warnings) noexcept {
    usize count = 0;
    for (const EditorWarning& warning : warnings) {
        // 원본 루트 밖 원본은 탐색기에서 넣는 보통 경우다(RocksStrata 23장 STD56).
        if (warning.diagnostic.code == AssetDiagnosticCode::AbsoluteSourcePath) {
            Log::Info(LogEditorFramework,
                      "'{Source}' is outside the project source folders; its import record keeps "
                      "the absolute path",
                      source);
            continue;
        }

        ++count;
        Log::Warning(LogEditorFramework, "The import of '{Source}' reported {Code} ('{Text}')",
                     source, StringView(AssetDiagnosticName(warning.diagnostic.code)),
                     warning.Text());
    }

    return count;
}

} // namespace rocks::editor
