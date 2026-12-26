#include "ScriptEvalSettings.h"

#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <ScriptEval/ScriptEvalSubsystem.h>

// `sparks.eval.*` 설정과 콘솔 명령이다(Docs/Design/SparksRelease.ko.md 8.3절).
namespace rocks {

namespace script_eval_detail {

constinit BootCVar<bool> EnabledVar =
    cvar::Boot("sparks.eval.enabled", false)
        .Help("Lets the console and tools run Sparks source in this game. Whether the game can do "
              "it at all is fixed when it is built. Fixed after startup.");

constinit CVar<int64> BudgetVar =
    cvar::Var("sparks.eval.budget_instructions", int64{1000000})
        .Help("Instructions that one sparks.eval may run before it is stopped.")
        .Range(1, NumericLimits<int64>::Max());

namespace {

void AppendLines(StringBuilderBase& text, StringView lines) noexcept {
    text.Append(lines);
    if (!lines.IsEmpty() && lines.Data()[lines.ByteCount() - 1] != '\n') {
        text.Append("\n");
    }
}

Result<void> RunEval(cvar::CommandContext& context, StringView source) noexcept {
    auto* eval = context.Target<ScriptEvalSubsystem>();
    World* const world = eval != nullptr ? eval->ActiveWorld() : nullptr;
    if (world == nullptr) {
        return context.Write("no game with scripts is running\n");
    }

    // `--module Combat.Score`는 겹친 이름을 고를 모듈이다. Sparks 문장은 `--`로 시작하지 않는다.
    constexpr StringView ModuleOption = "--module ";
    ScriptEvalOptions options;
    if (source.StartsWith(ModuleOption, StringComparison::CaseSensitive)) {
        const usize begin = ModuleOption.ByteCount();
        const StringView rest = source.SliceBytes(begin, source.ByteCount() - begin);
        const usize space = rest.Find(" ", StringComparison::CaseSensitive);
        const usize named = space == StringView::NotFound ? rest.ByteCount() : space;
        options.module = rest.SliceBytes(0, named);
        source = rest.SliceBytes(named, rest.ByteCount() - named);
    }

    if (source.IsEmpty()) {
        return context.Write(
            "usage: sparks.eval [--module <module>] <Sparks statements or an expression>\n");
    }

    // 거부는 명령의 오류가 아니라 답이다.
    ScriptEvalOutcome outcome(context.GetAllocator());
    StringBuilder<> reason(context.GetAllocator());
    StringBuilder<> text(context.GetAllocator());
    const Result<void> ran = eval->Run(*world, source, options, outcome, reason);
    if (!ran) {
        text.AppendFormat("refused ({}): {}\n", ErrorCodeName(ran.Error()), reason.View());
        return context.Write(text.View());
    }

    switch (outcome.status) {
    case ScriptEvalStatus::Done:
        AppendLines(text, outcome.value.IsEmpty() ? StringView("done") : outcome.value.View());
        break;
    case ScriptEvalStatus::CompileError:
        AppendLines(text, outcome.diagnostics.View());
        break;
    case ScriptEvalStatus::Denied:
    case ScriptEvalStatus::Faulted:
        text.AppendFormat("{}: {}\n", ScriptEvalStatusName(outcome.status), outcome.reason.View());
        break;
    }

    return text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                            : context.Write(text.View());
}

} // namespace

constinit cvar::ConsoleCommand EvalCommand =
    cvar::Command<&RunEval>("sparks.eval")
        .Help("Run Sparks statements in the current world and print the value of the last "
              "expression: sparks.eval TotalOf(3) * 2. When several modules declare a name, "
              "choose one: sparks.eval --module Combat.Score TotalOf(3)")
        .Cheat();

} // namespace script_eval_detail

Result<void> RegisterScriptEvalSettings(config::ConfigContext& context) noexcept {
    // 콘솔 이름 영역 `sparks`를 더한다(다른 Sparks 모듈이 이미 더했을 수 있다).
    if (auto region = context.RegisterConsoleRegion("sparks");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    using namespace script_eval_detail;
    return context.Register(EnabledVar, BudgetVar, EvalCommand);
}

} // namespace rocks
