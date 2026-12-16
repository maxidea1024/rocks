#include "ShellSparksMessageLog.h"

#include "ShellSparksRetire.h"

#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SparksCompileOutput.h>
#include <EditorBackend/ProjectBuild/SparksDiagnosticList.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

// 범주 목록 이름과 상태 글이다(32.126절 d3-D4).
constexpr TextLiteral SparksMessageLogNameText =
    Loc("Shell.MessageLog.Sparks", "Sparks", {.note = "Name of the script language message log."});
constexpr TextLiteral SparksMessageLogCompilingText =
    Loc("Shell.MessageLog.SparksCompiling", "Compiling Sparks scripts...");
constexpr TextLiteral SparksMessageLogIncompleteText =
    Loc("Shell.MessageLog.SparksIncomplete", "Some diagnostics are missing; see the Output Log");

} // namespace

Text ShellSparksMessageLog::DisplayName() noexcept {
    return Text(SparksMessageLogNameText);
}

uint64 ShellSparksMessageLog::Version() const noexcept {
    return diagnostics_.Version();
}

usize ShellSparksMessageLog::Count() const noexcept {
    return diagnostics_.Diagnostics().Size();
}

MessageLogMessageView ShellSparksMessageLog::At(usize index) const noexcept {
    const SparksDiagnostic& diagnostic = diagnostics_.Diagnostics()[index];
    return MessageLogMessageView{.severity = MessageLogSeverity::Error,
                                 .code = diagnostic.code.View(),
                                 .text = diagnostic.message.View(),
                                 .location = MessageLogLocation{.path = diagnostic.path.View(),
                                                                .line = diagnostic.span.line,
                                                                .column = diagnostic.span.column}};
}

Result<void> ShellSparksMessageLog::AppendCopyText(usize index,
                                                   StringBuilderBase& out) const noexcept {
    return AppendSparksDiagnosticText(out, diagnostics_.Diagnostics()[index].View());
}

Text ShellSparksMessageLog::StatusText() const noexcept {
    if (diagnostics_.IsCompiling()) {
        return Text(SparksMessageLogCompilingText);
    }

    if (diagnostics_.IsIncomplete()) {
        return Text(SparksMessageLogIncompleteText);
    }

    return Text();
}

void ShellSparksMessageLog::AddRowMenuEntries(ui::MenuBuilder& menu,
                                              Span<const usize> selected) noexcept {
    if (retire_ != nullptr) {
        retire_->AddMenuEntry(menu, selected);
    }
}

} // namespace rocks::editor
