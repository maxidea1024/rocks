#pragma once

#include <Config/CVar.h>
#include <Config/CVarCommand.h>

namespace rocks::script_eval_detail {

// `sparks.eval.enabled`(부팅)다.
extern BootCVar<bool> EnabledVar;

// `sparks.eval.budget_instructions`다.
extern CVar<int64> BudgetVar;

// `sparks.eval <소스>`다(대상은 ScriptEvalSubsystem).
extern cvar::ConsoleCommand EvalCommand;

} // namespace rocks::script_eval_detail
