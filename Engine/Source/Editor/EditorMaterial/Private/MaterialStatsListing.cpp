#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialStatsListing.h"

#include "Code/MaterialCodeTab.h"
#include "GraphTools/MaterialNodeOpener.h"
#include "MaterialDiagnosis.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphCanvas.h>
#include <Localization/Loc.h>
#include <ShaderCore/ShaderType.h>
#include <UiFramework/Menus/MenuBuilder.h>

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
constexpr TextLiteral MaterialGoToInnerNodeText =
    Loc("MaterialEditor.Stats.GoToInnerNode", "Go to Node in Function");
constexpr TextLiteral MaterialOpenFunctionText =
    Loc("MaterialEditor.Stats.OpenFunction", "Open Function");
constexpr TextLiteral MaterialShowInCodeText =
    Loc("MaterialEditor.Stats.ShowInCode", "Show in HLSL Code");

} // namespace

MaterialStatsListing::MaterialStatsListing(const SharedPtr<GraphCanvas>& canvas) noexcept
    : canvas_(canvas) {
}

void MaterialStatsListing::SetCodeTab(const SharedPtr<MaterialCodeTab>& code) noexcept {
    code_ = WeakPtr<MaterialCodeTab>(code);
}

void MaterialStatsListing::SetOpener(const SharedPtr<MaterialNodeOpener>& opener) noexcept {
    opener_ = WeakPtr<MaterialNodeOpener>(opener);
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
    const Span<const MaterialCodeMark> marks =
        HasNode(index) ? Span<const MaterialCodeMark>() : diagnosis_->CodeMarks(index);
    const uint32 line = marks.IsEmpty() ? 0 : marks[0].line;
    return {.severity = index < diagnosis_->ErrorCount() ? MessageLogSeverity::Error
                                                         : MessageLogSeverity::Warning,
            .text = diagnostic.message.View(),
            .location = {.path = line != 0 ? shader::MaterialGeneratedIncludePath : StringView(),
                         .name = diagnosis_->NodeTitle(index),
                         .line = line,
                         .column = marks.IsEmpty() ? 0 : marks[0].column}};
}

Result<void> MaterialStatsListing::AppendCopyText(usize index,
                                                  StringBuilderBase& out) const noexcept {
    const StringView severity = index < diagnosis_->ErrorCount() ? "Error" : "Warning";
    if (!HasNode(index) && !diagnosis_->CodeMarks(index).IsEmpty()) {
        // 목록의 글에는 줄이 없다(MES16). 복사한 글은 위치 칸이 보이는 줄까지 쓴다.
        const MaterialCodeMark& mark = diagnosis_->CodeMarks(index)[0];
        return out.TryAppendFormat("{}: {}({}): {}", severity, shader::MaterialGeneratedIncludePath,
                                   mark.line, mark.message.View());
    }

    return out.TryAppendFormat("{}: {}", severity,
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

bool MaterialStatsListing::HasNode(usize index) const noexcept {
    return !(diagnosis_->Diagnostics().items[index].node == Guid{});
}

bool MaterialStatsListing::CanOpenInner(usize index) const noexcept {
    return !diagnosis_->InnerSite(index).IsEmpty() && opener_.Lock();
}

bool MaterialStatsListing::CanOpen(usize index) const noexcept {
    return HasNode(index) ? static_cast<bool>(canvas_.Lock())
                          : diagnosis_->SourceLine(index) != 0 && code_.Lock();
}

void MaterialStatsListing::Open(usize index) noexcept {
    if (!HasNode(index)) {
        if (const SharedPtr<MaterialCodeTab> code = code_.Lock()) {
            code->ShowLine(diagnosis_->SourceLine(index), diagnosis_->CodeRevision());
        }

        return;
    }

    const nodegraph::GraphDiagnostic& diagnostic = diagnosis_->Diagnostics().items[index];
    if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
        const Guid nodes[] = {diagnostic.node};
        // 그래프가 없으면 캔버스가 Warning을 남긴다.
        (void)canvas->ShowNodes(diagnostic.graph, nodes);
    }
}

void MaterialStatsListing::OpenDoubleClicked(usize index) noexcept {
    const SharedPtr<MaterialNodeOpener> opener = opener_.Lock();
    const material::MaterialInnerSite inner = diagnosis_->InnerSite(index);
    if (inner.IsEmpty() || !opener) {
        Open(index);
        return;
    }

    // 함수를 열지 못한 까닭은 opener가 알린다. 그때도 부른 노드는 보인다.
    if (!opener->OpenFunctionNode(AssetId{inner.asset}, inner.node)) {
        Open(index);
    }
}

Text MaterialStatsListing::OpenLabel(usize index) const noexcept {
    return Text(!HasNode(index) && diagnosis_->SourceLine(index) != 0 ? MaterialShowInCodeText
                                                                      : MaterialGoToNodeText);
}

void MaterialStatsListing::AddRowMenuEntries(ui::MenuBuilder& menu,
                                             Span<const usize> selected) noexcept {
    if (diagnosis_ == nullptr) {
        return;
    }

    // 여는 항목은 부른 노드로 간다. 함수 안의 자리는 따로 준다.
    for (const usize index : selected) {
        if (!CanOpenInner(index)) {
            continue;
        }

        const material::MaterialInnerSite inner = diagnosis_->InnerSite(index);
        menu.AddEntry(
            Text(inner.node == Guid{} ? MaterialOpenFunctionText : MaterialGoToInnerNodeText),
            {.execute = Delegate<void()>::CreateLambda([opener = opener_, inner]() noexcept {
                 if (const SharedPtr<MaterialNodeOpener> kept = opener.Lock()) {
                     (void)kept->OpenFunctionNode(AssetId{inner.asset}, inner.node);
                 }
             })});
        break;
    }

    if (!code_.Lock()) {
        return;
    }

    for (const usize index : selected) {
        // 노드가 없는 오류는 여는 항목이 이미 코드로 간다.
        const uint32 line = diagnosis_->SourceLine(index);
        if (line == 0 || !HasNode(index)) {
            continue;
        }

        // 메뉴를 펼친 사이 코드가 바뀌면 줄이 맞지 않는다.
        const uint64 revision = diagnosis_->CodeRevision();
        menu.AddEntry(
            Text(MaterialShowInCodeText),
            {.execute = Delegate<void()>::CreateLambda([code = code_, line, revision]() noexcept {
                 if (const SharedPtr<MaterialCodeTab> tab = code.Lock()) {
                     tab->ShowLine(line, revision);
                 }
             })});
        return;
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
