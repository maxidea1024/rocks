using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Engine module test executable target. Foundation tests up to the Object family; Core tests only the lower modules without Object.
// The ReflectionTestFixtures module owns the reflection fixtures and their identity spec (the test executable depends on that module).
public sealed class FoundationTarget : TargetRules
{
    public override string Name => "Foundation";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // Reads and writes editor data: test fixtures and asset tools keep EditorOnly fields (Docs/Design/BuildTargets section 3.4 BS2c — the
    // ROCKS_WITH_EDITOR_DATA=1 test combination).
    public override bool WithEditorData => true;

    public override IReadOnlyList<string> Modules => ["FoundationTests", .. LaunchTestPrograms.Names];

    public override bool CheckPublicHeaders => true;

    public override string TestExecutable => "FoundationTests";
}

// Engine layer (World, Engine, assets) test target. Also runs all Foundation tests. Tests that need a hardware GPU do not go
// into this target (Sandbox --self-test). Tests on the D3D12 WARP software device may (Docs/Design/Ignis section 15 IGD52 — the
// Ignis material evaluator WARP comparison); they skip where the device cannot be made.
public sealed class EngineTestsTarget : TargetRules
{
    public override string Name => "EngineTests";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // Reads and writes editor data: test fixtures and asset tools keep EditorOnly fields (Docs/Design/BuildTargets section 3.4 BS2c — the
    // ROCKS_WITH_EDITOR_DATA=1 test combination).
    public override bool WithEditorData => true;

    public override IReadOnlyList<string> Modules => ["EngineTests", .. LaunchTestPrograms.Names];

    // Engine plugins whose module tests EngineTests runs (FoundationTests.Build.cs PluginTestModules, Docs/Design/BuildTargets section 3.9 BD40).
    public override IReadOnlyList<PluginReference> Plugins => [new("UnrealExchange", true), new("GltfImporter", true), new("UsdImporter", true), new("UiInventorySample", true), new("UiConversationSample", true), new("RenderTrace", true), new("Foliage", true), new("PlantGraph", true), new("HlodBuilder", true), new("PlumeMousePositionSample", true), new("ScreenCanvas", true), new("TextureGraph", true)];

    public override bool CheckPublicHeaders => true;

    public override string TestExecutable => "EngineTests";

    // The shader worker channel tests start ShaderCompileWorker next to the test executable (Docs/Design/ShaderSystem section 11.1 SC14). The
    // lighting bake tests start IgnisWorker (Docs/Design/Ignis section 14.10.12).
    public override IReadOnlyList<string> CompanionTargets => ["ShaderCompileWorker", "IgnisWorker"];
}

// Editor module test target (Docs/Design/RocksStrata section 6.4, ST1b): a CompileWithEditor program, so Editor group modules link into it and
// ROCKS_WITH_EDITOR is 1. It runs the Editor group module tests (EditorBackend transactions) without a window or device, plus the Core layer
// tests the shared runner needs.
public sealed class EditorTestsTarget : TargetRules
{
    public override string Name => "EditorTests";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // Links Editor modules (UE bCompileAgainstEditor): editor code and editor data are both on.
    public override bool CompileWithEditor => true;

    // The shell modules are roots too so that the public header check covers them (the check walks the target modules — Docs/Design/RocksStrata
    // section 16.2); RocksStrata itself is Modular and cannot check public headers.
    public override IReadOnlyList<string> Modules => ["EditorTests", "EditorShellApi", "EditorFramework"];

    // Editor plugins whose module tests EditorTests runs (FoundationTests.Build.cs EditorPluginTestModules).
    public override IReadOnlyList<PluginReference> Plugins => [new("EditorAgent", true), new("Foliage", true), new("HlodBuilder", true), new("MeshModeling", true), new("TextureGraph", true)];

    public override bool CheckPublicHeaders => true;

    // The texture graph shader test compiles with the worker (Docs/Design/TextureGraph.ko.md section 10.7). EditorTests links editor code and the
    // worker does not, so the worker is not a companion target: it is built first with its own rules, and the test finds it in the sibling output.
    public override IReadOnlyList<PrerequisiteTarget> PrerequisiteTargets =>
    [
        new("ShaderCompileWorker")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        }
    ];

    public override string TestExecutable => "EditorTests";
}

// SDK target holding only the reflection fixture modules (and their dependencies). Exported when Rocks.Build.IntegrationTests tests SDK descriptor import
// (an external game module derives from and references reflection types of SDK modules without regenerating those modules).
// ObjectSerialization: the game saves and restores array fields of SDK types as a graph (B5c integration test).
// Launch: the game template's entry point (ROCKS_IMPLEMENT_APPLICATION).
public sealed class ReflectionFixturesTarget : TargetRules
{
    public override string Name => "ReflectionFixtures";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["ReflectionTestFixtures", "ObjectSerialization", "Launch"];
}

public sealed class CoreTarget : TargetRules
{
    public override string Name => "Core";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["CoreFoundationTests", .. LaunchTestPrograms.Names];

    public override bool CheckPublicHeaders => true;

    public override string TestExecutable => "CoreFoundationTests";
}

// Modular build of the Foundation tests (Docs/Design/BuildTargets section 3.8 BD31, BS8d5): every non-third-party library module is a
// shared library and the test executable starts through the Modular entry (Docs/Design/ModuleLoader section 3.14). One executable only
// (a Modular target builds one executable: the Launch test programs are the companion targets in TestPrograms, BS8d6, and the embedded entry
// program stays in the Monolithic targets). Tests stay in the FoundationTests host module and the module internals they call are exported.
public sealed class FoundationModularTarget : TargetRules
{
    public override string Name => "FoundationModular";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override Rocks.Build.NativeLinkType LinkType => Rocks.Build.NativeLinkType.Modular;

    public override IReadOnlyList<string> Modules => ["FoundationTests"];

    public override string TestExecutable => "FoundationTests";

    public override IReadOnlyList<string> TestPrograms => LaunchTestPrograms.ModularTargets;
}

// Launch test executables (Programs/LaunchTests). The Core, Foundation and EngineTests targets build them next to the test executable and the
// native harness registers Native.Launch.* for the targets that build them (Docs/Design/BuildTargets section 3.8 BS8d7). EditorTests does not:
// the launch layer has no editor code, so the runs of the other targets cover it.
internal static class LaunchTestPrograms
{
    public static readonly string[] Names = ["LaunchProbe", "LaunchWindowedProbe", "LaunchEmbeddedHost"];

    // Modular companion targets of the Modular test targets (Docs/Design/BuildTargets section 3.8 BS8d6). The embedded entry program has
    // none: the embedded entry does not support Modular (Docs/Design/ModuleLoader section 3.14).
    public static readonly string[] ModularTargets = ["LaunchProbeModular", "LaunchWindowedProbeModular"];
}

// Modular builds of the Launch test programs (Docs/Design/BuildTargets section 3.8 BS8d6): one executable per Modular target, like UE
// Modular programs. The Modular test targets build them through TestPrograms.
public sealed class LaunchProbeModularTarget : TargetRules
{
    public override string Name => "LaunchProbeModular";

    // Development test program (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override Rocks.Build.NativeLinkType LinkType => Rocks.Build.NativeLinkType.Modular;

    public override IReadOnlyList<string> Modules => ["LaunchProbe"];
}

public sealed class LaunchWindowedProbeModularTarget : TargetRules
{
    public override string Name => "LaunchWindowedProbeModular";

    // Development test program (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override Rocks.Build.NativeLinkType LinkType => Rocks.Build.NativeLinkType.Modular;

    public override IReadOnlyList<string> Modules => ["LaunchWindowedProbe"];
}

// Modular build of the engine tests (Docs/Design/BuildTargets section 3.8 BS8e): the engine layer modules link as shared libraries and the
// test executable starts through the Modular entry. The test module is EngineModularTests (the EngineTests sources). The enabled engine plugins
// link into their plugin binaries folders with their own module manifests (Docs/Design/ModuleLoader section 3.15 ML5a).
public sealed class EngineModularTarget : TargetRules
{
    public override string Name => "EngineModular";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // Engine tests use EditorOnly asset fixture fields, so they run only with editor data (Docs/Design/BuildTargets section 3.4 BS2c). The
    // ROCKS_WITH_EDITOR_DATA=0 run of the reflection and serialization tests is FoundationModular.
    public override bool WithEditorData => true;

    public override Rocks.Build.NativeLinkType LinkType => Rocks.Build.NativeLinkType.Modular;

    public override IReadOnlyList<string> Modules => ["EngineModularTests"];

    // Engine plugins whose module tests EngineModularTests runs (the same as EngineTests).
    public override IReadOnlyList<PluginReference> Plugins => [new("UnrealExchange", true), new("GltfImporter", true), new("UsdImporter", true), new("UiInventorySample", true), new("UiConversationSample", true), new("RenderTrace", true), new("Foliage", true), new("PlantGraph", true), new("HlodBuilder", true), new("PlumeMousePositionSample", true), new("ScreenCanvas", true), new("TextureGraph", true)];

    public override string TestExecutable => "EngineModularTests";

    public override IReadOnlyList<string> TestPrograms => LaunchTestPrograms.ModularTargets;

    // The shader tests start ShaderCompileWorker (Docs/Design/ShaderSystem section 11.1 SC14). A Modular target cannot have companion targets, so
    // the worker is built before it with its own rules and output (Docs/Design/BuildTargets section 3.11), and the tests find it in the sibling
    // output (FindShaderCompileWorker). A worker left next to the test executable still comes first; the shader manager rejects a worker
    // built from other sources (WorkerFailed, "rebuild ShaderCompileWorker"), and pruning stale build outputs is a BuildTargets follow-up.
    public override IReadOnlyList<PrerequisiteTarget> PrerequisiteTargets =>
    [
        new("ShaderCompileWorker")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        },

        // The lighting bake tests start IgnisWorker (Docs/Design/Ignis section 14.10.12).
        new("IgnisWorker")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        }
    ];
}
