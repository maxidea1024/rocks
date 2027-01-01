using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Plume test fixture module (Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md PU4f1c): the shared Plume test environment —
// script graph assembly (registries, stage documents, call, emitter and system graphs), compile helpers, PlumeVm run helpers and the compiler log
// capture, and the hand-assembled systems of the runtime tests. The PlumeCompiler, PlumeCook (the module golden bench), Plume and EnginePlume
// tests share it. Only the EngineTests executable depends on it. The helpers are header inline except the shared allocators (module sources — a
// header static would be duplicated per shared library); they do not use the test macros (TestSupport is not a module) — setup and teardown
// failures stop through platform::Fatal.
public sealed class PlumeTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PlumeTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11).
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    // PlumeCompiler, PlumeVm, PlumeSchema, Plume and NodeGraph for the graphs, compiles and runs; ObjectRuntime, ObjectSerialization and
    // MetaSchema for the registries and node property records; PlumeTools for the graph assembly the stage documents wrap (PlumeGraphBuilder —
    // Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md PUD452).
    protected override string[] PublicDependencies =>
        ["Core", "MetaSchema", "ObjectRuntime", "ObjectSerialization", "NodeGraph", "Plume", "PlumeSchema", "PlumeVm", "PlumeCompiler",
            "PlumeTools"];
}
