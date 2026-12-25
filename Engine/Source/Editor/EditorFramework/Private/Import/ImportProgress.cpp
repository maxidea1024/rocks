#include <EditorFramework/Import/ImportProgress.h>

#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

// 진행 창 제목과 항목 문구다(23.9절 2 — UE AssetTools "Importing"·"Importing \"{0}\"...",
// FReimportManager "Reimporting...").
constexpr TextLiteral ImportProgressTitleText = Loc("Import.Progress.ImportTitle", "Importing");
constexpr TextLiteral ReimportProgressTitleText =
    Loc("Import.Progress.ReimportTitle", "Reimporting...");
constexpr TextLiteral ImportProgressFileText =
    Loc("Import.Progress.ImportFile", "Importing \"{File}\"...");
constexpr TextLiteral ReimportProgressFileText =
    Loc("Import.Progress.ReimportFile", "Reimporting \"{Name}\"...");

} // namespace

ImportProgress::ImportProgress(ImportProgressKind kind, usize total, usize done,
                               bool& warned) noexcept
    : progress_(Text(kind == ImportProgressKind::Reimport ? ReimportProgressTitleText
                                                          : ImportProgressTitleText),
                total, done, warned),
      kind_(kind) {
}

void ImportProgress::EnterItem(StringView name) noexcept {
    if (progress_.IsShown()) {
        progress_.EnterItem(
            kind_ == ImportProgressKind::Reimport
                ? Text::Format(ReimportProgressFileText, {{"Name", Text::FromValue(name)}})
                : Text::Format(ImportProgressFileText, {{"File", Text::FromValue(name)}}));
    }
}

} // namespace rocks::editor
