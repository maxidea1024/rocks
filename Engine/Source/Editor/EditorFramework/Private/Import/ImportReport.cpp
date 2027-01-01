#include <EditorFramework/Import/ImportReport.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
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
constexpr TextLiteral DisabledPluginReasonText = Loc(
    "Import.Failure.DisabledPlugin", "it needs the {Plugin} plugin, which this project turns off");
constexpr TextLiteral NotInBuildReasonText =
    Loc("Import.Failure.PluginNotInBuild",
        "it needs the {Plugin} plugin, which is not part of this editor build");
constexpr TextLiteral RetiredImporterReasonText =
    Loc("Import.Failure.RetiredImporter",
        "the {Plugin} plugin no longer has its importer ({Importer})");
constexpr TextLiteral NotStartedReasonText =
    Loc("Import.Failure.PluginNotStarted", "the {Plugin} plugin it needs did not start");
constexpr TextLiteral UnknownImporterReasonText =
    Loc("Import.Failure.UnknownImporter", "its importer ({Importer}) is not available");
constexpr TextLiteral SourceNotPickableReasonText =
    Loc("Import.Failure.SourceNotPickable",
        "its importer ({Importer}) reads a set of files written by a tool, not one chosen file");
constexpr TextLiteral FontNotPrebakedReasonText =
    Loc("Import.Failure.FontNotPrebaked",
        "this font is On Demand; change its Font Type to Prebaked to bake it again");
constexpr TextLiteral WarningsText =
    Loc("Import.Succeeded.Warnings",
        "{Count, plural, one {# warning. See the log.} other {# warnings. See the log.}}");

StringView PluginStateName(PluginTypeState state) noexcept {
    switch (state) {
    case PluginTypeState::Disabled:
        return "turned off by the project";
    case PluginTypeState::NotInBuild:
        return "not part of this editor build";
    case PluginTypeState::Retired:
        return "no longer has the importer";
    case PluginTypeState::Available:
        break;
    }

    return "did not start";
}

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

Text MissingImporterReasonText(const MissingImporter& missing) noexcept {
    const Text plugin = Text::FromValue(missing.plugin.View());
    const Text importer = Text::FromValue(missing.importer.View());
    if (missing.plugin.IsEmpty()) {
        return Text::Format(UnknownImporterReasonText, {{"Importer", importer.Clone()}});
    }

    switch (missing.state) {
    case PluginTypeState::Disabled:
        return Text::Format(DisabledPluginReasonText, {{"Plugin", plugin.Clone()}});
    case PluginTypeState::NotInBuild:
        return Text::Format(NotInBuildReasonText, {{"Plugin", plugin.Clone()}});
    case PluginTypeState::Retired:
        return Text::Format(RetiredImporterReasonText,
                            {{"Plugin", plugin.Clone()}, {"Importer", importer.Clone()}});
    case PluginTypeState::Available:
        break;
    }

    return Text::Format(NotStartedReasonText, {{"Plugin", plugin.Clone()}});
}

void LogMissingImporter(StringView asset, const MissingImporter& missing) noexcept {
    if (missing.plugin.IsEmpty()) {
        Log::Warning(LogEditorFramework,
                     "'{Asset}' cannot be reimported: its importer {Importer} is not available",
                     asset, missing.importer.View());
        return;
    }

    Log::Warning(LogEditorFramework,
                 "'{Asset}' cannot be reimported: its importer {Importer} belongs to the {Plugin} "
                 "plugin ({State})",
                 asset, missing.importer.View(), missing.plugin.View(),
                 PluginStateName(missing.state));
}

Text ImportSourceNotPickableReasonText(StringView importer) noexcept {
    return Text::Format(SourceNotPickableReasonText, {{"Importer", Text::FromValue(importer)}});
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
