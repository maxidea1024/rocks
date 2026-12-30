using Rocks.Build;
using Rocks.Build.Rules;

// Sparks compiler library (Docs/Design/SparksLanguage section 18.1): source text management, diagnostics and, in later milestones,
// the lexer, parser, checker and bytecode generator. Engine layer module that depends on Core and, from milestone LC4, SparksVm for the
// bytecode format (no World, RHI or Object dependency), so the CLI, the language server and runtime eval can link it without the rest of
// the engine.
public sealed class SparksCompiler : EngineModuleRules
{
    protected override string ModuleName => "SparksCompiler";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "SparksVm"];

    // ContentHashing: content hashes of the module's own outputs (Docs/Design/ContentHash.ko.md CH6).
    // Localization: the Loc key rule and the format parser checked at compile time (Docs/Design/ScriptRuntime 23.2 b-D2).

    protected override string[] PrivateDependencies => ["ContentHashing", "Localization"];
}
