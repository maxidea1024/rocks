#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialStatsListing.h"

#include "MaterialDiagnosis.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphCanvas.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialStatsText =
    Loc("MaterialEditor.Stats.Summary",
        "Textures {Textures} · Samplers {Samplers}/{MaxSamplers} · Interpolants {Interpolants} · "
        "Constants {ConstantBytes} bytes · Values {Values}",
        {.note = "One line above the material diagnostics. Samplers shows used/limit."});
constexpr TextLiteral MaterialStatsToolTipText =
    Loc("MaterialEditor.Stats.SummaryToolTip",
        "What this material uses, counted before shaders are compiled. These are not instruction "
        "counts.\n\n"
        "Textures: textures the graph reads\n"
        "Samplers: samplers in use and the limit of the platform. Shared samplers are not "
        "counted.\n"
        "Interpolants: components passed from the vertex to the pixel shader\n"
        "Constants: size of the material constant block\n"
        "Values: values the graph calculates");
constexpr TextLiteral MaterialErrorCountText =
    Loc("MaterialEditor.Stats.Errors", "{Errors, plural, one {# error} other {# errors}}");
constexpr TextLiteral MaterialProblemCountText =
    Loc("MaterialEditor.Stats.ErrorsAndWarnings",
        "{Errors, plural, one {# error} other {# errors}}, {Warnings, plural, one {# warning} "
        "other {# warnings}}");
constexpr TextLiteral MaterialGoToNodeText = Loc("MaterialEditor.Stats.GoToNode", "Go to Node");

} // namespace

MaterialStatsListing::MaterialStatsListing(const SharedPtr<GraphCanvas>& canvas) noexcept
    : canvas_(canvas) {
}

void MaterialStatsListing::Show(const MaterialDiagnosis& diagnosis) noexcept {
    diagnosis_ = &diagnosis;
    problem_ = Text();
    ++version_;
}

void MaterialStatsListing::ShowProblem(Text&& status) noexcept {
    diagnosis_ = nullptr;
    problem_ = Move(status);
    ++version_;
}

usize MaterialStatsListing::Count() const noexcept {
    return diagnosis_ != nullptr ? diagnosis_->Diagnostics().items.Size() : 0;
}

MessageLogMessageView MaterialStatsListing::At(usize index) const noexcept {
    const nodegraph::GraphDiagnostic& diagnostic = diagnosis_->Diagnostics().items[index];
    return {.severity = index < diagnosis_->ErrorCount() ? MessageLogSeverity::Error
                                                         : MessageLogSeverity::Warning,
            .text = diagnostic.message.View(),
            .location = {.name = diagnosis_->NodeTitle(index)}};
}

Result<void> MaterialStatsListing::AppendCopyText(usize index,
                                                  StringBuilderBase& out) const noexcept {
    return out.TryAppendFormat("{}: {}", index < diagnosis_->ErrorCount() ? "Error" : "Warning",
                               diagnosis_->Diagnostics().items[index].message.View());
}

Text MaterialStatsListing::StatusText() const noexcept {
    if (diagnosis_ == nullptr) {
        return problem_.Clone();
    }

    const uint64 errors = diagnosis_->ErrorCount();
    const uint64 warnings = diagnosis_->WarningCount();
    if (errors != 0 && warnings != 0) {
        return Text::Format(MaterialProblemCountText, {{"Errors", errors}, {"Warnings", warnings}});
    }

    if (errors != 0) {
        return Text::Format(MaterialErrorCountText, {{"Errors", errors}});
    }

    const Optional<MaterialStatistics>& counted = diagnosis_->Statistics();
    if (!counted) {
        return Text();
    }

    return Text::Format(MaterialStatsText,
                        {{"Textures", static_cast<uint64>(counted->textures)},
                         {"Samplers", static_cast<uint64>(counted->samplers)},
                         {"MaxSamplers", static_cast<uint64>(counted->maxSamplers)},
                         {"Interpolants", static_cast<uint64>(counted->interpolants)},
                         {"ConstantBytes", static_cast<uint64>(counted->constantBytes)},
                         {"Values", static_cast<uint64>(counted->values)}});
}

Text MaterialStatsListing::StatusToolTip() const noexcept {
    return diagnosis_ != nullptr && diagnosis_->Statistics() ? Text(MaterialStatsToolTipText)
                                                             : Text();
}

bool MaterialStatsListing::CanOpen(usize index) const noexcept {
    return !(diagnosis_->Diagnostics().items[index].node == Guid{}) && canvas_.Lock();
}

void MaterialStatsListing::Open(usize index) noexcept {
    const nodegraph::GraphDiagnostic& diagnostic = diagnosis_->Diagnostics().items[index];
    if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
        const Guid nodes[] = {diagnostic.node};
        // 그래프가 없으면 캔버스가 Warning을 남긴다.
        (void)canvas->ShowNodes(diagnostic.graph, nodes);
    }
}

Text MaterialStatsListing::OpenLabel() const noexcept {
    return Text(MaterialGoToNodeText);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
