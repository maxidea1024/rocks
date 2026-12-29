using Rocks.Build;
using Rocks.Build.Rules;

// Plume script compiler, CPU path (Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md section 6.12, stage PU4): the scalar typed SSA IR
// (builder, type signatures, canonical text) and the PlumeVm backend (live value marking, operand selection, register allocation,
// instruction selection into PlumeVm bytecode). Later sub-stages add the graph front end, call inlining, live constants, optimization,
// system composition and the compiled system format. Headless: the editor, the cooker and the tests call the same functions.
public sealed class PlumeCompiler : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PlumeCompiler";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // PlumeVm for the op semantics table the IR reuses (PUD53), the data set layout and the bytecode builder. PlumeSchema, Plume and
    // NodeGraph are the graph front end inputs (script graphs, the op table and the type registry).
    // Localization for the compile message text (PU4e5 — FormatPlumeCompileMessage returns Text).
    protected override string[] PublicDependencies => ["Core", "Localization", "NodeGraph", "PlumeSchema", "Plume", "PlumeVm"];

    // ContentHashing for the compile key hash (PU4e4 — the shared content hash, no local hashing).
    protected override string[] PrivateDependencies => ["ContentHashing", "TextLayout"];
}
